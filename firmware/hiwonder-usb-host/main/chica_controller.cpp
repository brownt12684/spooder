#include "chica_controller.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "esp_timer.h"
#include "chica/pulse_conversion.h"
#include "chica_config.h"

namespace {

constexpr double StopVectorThreshold = 0.2;
constexpr int MinimumPulseUs = 750;
constexpr int MaximumPulseUs = 2250;

apk_model::WalkCommand blend(const apk_model::WalkCommand& from,
                             const apk_model::WalkCommand& to,
                             double amount)
{
    return {
        from.forward + ((to.forward - from.forward) * amount),
        from.left + ((to.left - from.left) * amount),
        from.turn + ((to.turn - from.turn) * amount),
    };
}

apk_model::WalkCommand scale(const apk_model::WalkCommand& value, double amount)
{
    return {value.forward * amount, value.left * amount, value.turn * amount};
}

} // namespace

ChicaControllerCore::ChicaControllerCore()
{
    reset();
}

void ChicaControllerCore::reset()
{
    config_ = apk_model::makeDefaultConfig();
    apk_model::initializeWalkState(config_, walk_state_);
    target_walk_ = {};
    filtered_walk_ = {};
    status_ = {};
    status_.pulses.fill(1500);
    status_.bench_mode = true;
    status_.message = "Bench mode active; servo power disabled";
    animation_ = 0;
    gait_id_ = 5;
    walk_step_count_ = 0;
    stop_requested_ = false;
    pulse_pending_ = false;
    relay_pending_ = true;
    relay_value_ = false;
}

void ChicaControllerCore::setServoConnected(bool connected)
{
    status_.servo_connected = connected;
    if (!connected) {
        status_.relay = false;
        status_.walking = false;
        status_.fault = true;
        target_walk_ = {};
        filtered_walk_ = {};
        relay_pending_ = true;
        relay_value_ = false;
        status_.message = "Servo 2040 disconnected";
    } else {
        status_.fault = false;
        status_.message = "Servo 2040 connected; torque remains disabled";
    }
}

void ChicaControllerCore::setTelemetry(const std::array<uint16_t, 26>& values)
{
    status_.snapshot_received = true;
    status_.telemetry_valid = true;
    last_telemetry_ms_ = static_cast<uint64_t>(esp_timer_get_time() / 1000);
    status_.telemetry_age_ms = 0;
    // Pixel config order: L1=P23, L2=P21, L3=P19, R1=P22, R2=P20, R3=P18.
    static constexpr std::array<int, 6> TouchChannelByLeg = {23, 21, 19, 22, 20, 18};
    for (int leg = 0; leg < 6; ++leg) {
        uint16_t raw = values[TouchChannelByLeg[leg]];
        status_.touch_raw[leg] = raw;
        status_.touches[leg] = raw / 1024.0;
    }
    status_.current = (static_cast<double>(values[24]) - 512.0) * 0.0814;
    status_.voltage = values[25] / 310.3;

}

bool ChicaControllerCore::applyConfiguration(const std::string& config_text, std::string& error)
{
    if (status_.relay || status_.walking) {
        error = "Torque and motion must be off before applying configuration";
        return false;
    }
    ParsedChicaConfig parsed;
    if (!parseChicaConfig(config_text, parsed, error)) {
        status_.fault = true;
        status_.message = error;
        return false;
    }
    config_ = parsed.robot;
    chica_apk_set_servo_config(parsed.servo);
    apk_model::initializeWalkState(config_, walk_state_);
    std::array<bool, 6> active = {true, true, true, true, true, true};
    std::array<std::array<double, 3>, 6> angles{};
    if (!apk_model::inverseKinematics(config_, walk_state_.body, {}, active, angles)) {
        error = "Configured sitting pose is unreachable";
        status_.fault = true;
        status_.message = error;
        return false;
    }
    apk_model::WalkStepResult sitting{};
    sitting.angles_deg = angles;
    updatePulses(sitting);
    status_.fault = false;
    status_.message = "Pixel calibration loaded; sitting pose staged";
    return true;
}

void ChicaControllerCore::setResetReason(uint32_t reason)
{
    status_.reset_reason = reason;
}

void ChicaControllerCore::updateSafety(uint64_t now_ms)
{
    status_.telemetry_age_ms = last_telemetry_ms_ == 0 ? UINT64_MAX : now_ms - last_telemetry_ms_;
    if (status_.servo_connected && status_.telemetry_age_ms > 1000) {
        status_.telemetry_valid = false;
        if (status_.relay) {
            setRelay(false);
            status_.walking = false;
            status_.fault = true;
            status_.message = "Telemetry stale; torque disabled";
        }
    }
}

void ChicaControllerCore::setWalkCommand(double turn, double forward, int animation)
{
    if (status_.firmware_maintenance) {
        status_.message = "Walk rejected: firmware update in progress";
        return;
    }
    target_walk_.forward = std::clamp(forward, -1.0, 1.0);
    target_walk_.left = 0.0;
    target_walk_.turn = std::clamp(turn, -1.0, 1.0);
    animation_ = std::clamp(animation, 0, 7);
    if (!status_.walking) {
        filtered_walk_ = blend({}, target_walk_, 0.05);
        apk_model::initializeWalkState(config_, walk_state_);
        walk_step_count_ = 0;
    }
    stop_requested_ = false;
    status_.walking = true;
    status_.message = "Walk target accepted; torque must be enabled separately";
}

void ChicaControllerCore::requestWalkStop()
{
    target_walk_ = {};
    stop_requested_ = true;
    status_.message = "Stopping gait safely";
}

void ChicaControllerCore::setStanding(bool standing)
{
    status_.standing = standing;
}

void ChicaControllerCore::setRelay(bool enabled)
{
    if (enabled && status_.firmware_maintenance) {
        status_.message = "Torque rejected: firmware update in progress";
        return;
    }
    if (enabled && status_.bench_mode) {
        status_.message = "Torque rejected: bench mode is active";
        return;
    }
    if (enabled && (!status_.servo_connected || status_.fault || !status_.telemetry_valid)) {
        status_.message = "Torque rejected: Servo 2040 telemetry is not healthy";
        return;
    }
    if (enabled) {
        pulse_pending_ = true;
    }
    status_.relay = enabled;
    relay_pending_ = true;
    relay_value_ = enabled;
    status_.message = enabled ? "Torque enable requested with sitting pose" : "Torque disabled";
}

bool ChicaControllerCore::applyCommand(const std::string& command)
{
    if (command == "bench") {
        if (status_.firmware_maintenance) {
            status_.message = "Bench control rejected: firmware update in progress";
            return false;
        }
        status_.bench_mode = !status_.bench_mode;
        if (status_.bench_mode) setRelay(false);
        status_.message = status_.bench_mode ? "Bench mode active" : "Bench mode released";
        return true;
    }
    if (command == "pwmtest") {
        if (!status_.bench_mode || !status_.servo_connected || !status_.telemetry_valid) {
            status_.message = "PWM test rejected: bench mode and healthy telemetry required";
            return false;
        }
        pwm_diagnostic_value_ = !pwm_diagnostic_value_;
        status_.pwm_diagnostic = pwm_diagnostic_value_;
        pwm_diagnostic_pending_ = true;
        if (pwm_diagnostic_value_) pulse_pending_ = true;
        status_.message = pwm_diagnostic_value_ ? "PWM-only diagnostic enabled; relay remains off"
                                                : "PWM-only diagnostic disabled";
        return true;
    }
    if (command == "torque") {
        setRelay(!status_.relay);
        return true;
    }
    if (command == "walkclear" || command == "clear") {
        requestWalkStop();
        return true;
    }
    if (command.rfind("walk", 0) == 0) {
        size_t colon = command.find(':');
        if (colon == std::string::npos) {
            return false;
        }
        double turn;
        double forward;
        int animation;
        if (std::sscanf(command.c_str() + colon + 1, "%lf,%lf,%d", &turn, &forward, &animation) != 3) {
            return false;
        }
        if (command.rfind("walk3:", 0) == 0) gait_id_ = 5;
        else if (command.rfind("walk2:", 0) == 0) gait_id_ = 6;
        else if (command.rfind("walk1:", 0) == 0) gait_id_ = 7;
        else if (command.rfind("walk15:", 0) == 0) gait_id_ = 8;
        else if (command.rfind("walk25:", 0) == 0) gait_id_ = 9;
        else if (command.rfind("walkwave:", 0) == 0) gait_id_ = 10;
        setWalkCommand(turn, forward, animation);
        return true;
    }
    return command == "ack";
}

bool ChicaControllerCore::beginFirmwareMaintenance(std::string& error)
{
    if (!status_.bench_mode) {
        error = "Bench mode must be active";
        return false;
    }
    if (status_.relay) {
        error = "Torque must be off";
        return false;
    }
    if (status_.walking) {
        error = "Motion must be stopped";
        return false;
    }
    if (status_.pwm_diagnostic) {
        error = "PWM diagnostic must be off";
        return false;
    }
    status_.firmware_maintenance = true;
    status_.message = "Servo 2040 firmware update in progress";
    return true;
}

void ChicaControllerCore::endFirmwareMaintenance()
{
    status_.firmware_maintenance = false;
    status_.message = "Servo 2040 firmware update finished; torque remains disabled";
}

bool ChicaControllerCore::step(double elapsed_ms)
{
    if (!status_.walking) {
        return false;
    }

    bool allow_new_anchors = !stop_requested_ || walkMagnitude() > StopVectorThreshold;
    double dt = walk_step_count_ == 0 ? 0.0 : std::max(0.0, elapsed_ms);
    std::array<bool, 6> active = {true, true, true, true, true, true};
    apk_model::WalkStepResult result = apk_model::walkStep(
        config_, walk_state_, filtered_walk_, gait_id_, animation_, dt,
        allow_new_anchors, active);
    walk_step_count_++;

    if (result.ik_ok) {
        updatePulses(result);
    } else {
        status_.fault = true;
        status_.message = "IK rejected frame; holding last safe pulses";
        setRelay(false);
        return false;
    }

    if (!stop_requested_) {
        filtered_walk_ = blend(filtered_walk_, target_walk_, 0.05);
    } else if (allow_new_anchors) {
        filtered_walk_ = scale(filtered_walk_, 0.9);
    } else {
        bool anchors_active = false;
        for (bool active_anchor : walk_state_.anchor_active) {
            anchors_active = anchors_active || active_anchor;
        }
        if (!anchors_active) {
            status_.walking = false;
            filtered_walk_ = {};
            walk_step_count_ = 0;
            status_.message = "Gait stopped";
        }
    }
    return pulse_pending_;
}

const ChicaStatus& ChicaControllerCore::status() const
{
    return status_;
}

bool ChicaControllerCore::takePulseFrame(std::array<int, 18>& pulses)
{
    if (!pulse_pending_) {
        return false;
    }
    pulses = status_.pulses;
    pulse_pending_ = false;
    return true;
}

bool ChicaControllerCore::takeRelayCommand(bool& enabled)
{
    if (!relay_pending_) {
        return false;
    }
    enabled = relay_value_;
    relay_pending_ = false;
    return true;
}

bool ChicaControllerCore::takePwmDiagnosticCommand(bool& enabled)
{
    if (!pwm_diagnostic_pending_) return false;
    enabled = pwm_diagnostic_value_;
    pwm_diagnostic_pending_ = false;
    return true;
}

std::string ChicaControllerCore::statusLine() const
{
    char line[256];
    std::snprintf(line, sizeof(line),
                  "V=%.2f|I=%.2f|SERVO=%d|TORQUE=%d|WALK=%d|BENCH=%d|TELEM=%d|AGE=%llu|RESET=%u|FAULT=%d|MSG=%s",
                  status_.voltage, status_.current,
                  status_.servo_connected ? 1 : 0,
                  status_.relay ? 1 : 0,
                  status_.walking ? 1 : 0,
                  status_.bench_mode ? 1 : 0,
                  status_.telemetry_valid ? 1 : 0,
                  static_cast<unsigned long long>(status_.telemetry_age_ms),
                  static_cast<unsigned int>(status_.reset_reason),
                  status_.fault ? 1 : 0,
                  status_.message.c_str());
    return line;
}

void ChicaControllerCore::updatePulses(const apk_model::WalkStepResult& step)
{
    const ChicaServoConfig& servo = chica_apk_servo_config();
    std::array<int, 18> candidate = status_.pulses;
    for (int leg = 0; leg < 6; ++leg) {
        for (int joint = 0; joint < 3; ++joint) {
            int pin = servo.pin[leg][joint];
            if (pin < 0 || pin >= 18) {
                status_.fault = true;
                status_.message = "Invalid servo channel in configuration";
                setRelay(false);
                return;
            }
            int pulse = chica_apk_angle_to_pulse(step.angles_deg[leg][joint], leg, joint);
            candidate[pin] = std::clamp(pulse, MinimumPulseUs, MaximumPulseUs);
        }
    }
    status_.pulses = candidate;
    pulse_pending_ = true;
}

double ChicaControllerCore::walkMagnitude() const
{
    return std::sqrt(filtered_walk_.forward * filtered_walk_.forward
                   + filtered_walk_.left * filtered_walk_.left
                   + filtered_walk_.turn * filtered_walk_.turn);
}
