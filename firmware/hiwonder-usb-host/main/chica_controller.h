#pragma once

#include <array>
#include <cstdint>
#include <string>

#include "chica/apk_model.h"

struct ChicaStatus {
    bool relay = false;
    bool standing = false;
    bool walking = false;
    bool servo_connected = false;
    bool snapshot_received = false;
    bool telemetry_valid = false;
    bool bench_mode = true;
    bool firmware_maintenance = false;
    bool pwm_diagnostic = false;
    bool fault = false;
    double voltage = 0.0;
    double current = 0.0;
    std::array<double, 6> touches = {};
    std::array<uint16_t, 6> touch_raw = {};
    std::array<int, 18> pulses = {};
    uint64_t telemetry_age_ms = 0;
    uint32_t reset_reason = 0;
    std::string message;
};

class ChicaControllerCore {
public:
    ChicaControllerCore();

    void reset();
    void setServoConnected(bool connected);
    void setTelemetry(const std::array<uint16_t, 26>& values);
    void setResetReason(uint32_t reason);
    void updateSafety(uint64_t now_ms);
    bool applyConfiguration(const std::string& config_text, std::string& error);
    void setWalkCommand(double turn, double forward, int animation);
    void requestWalkStop();
    void setStanding(bool standing);
    void setRelay(bool enabled);
    bool applyCommand(const std::string& command);
    bool beginFirmwareMaintenance(std::string& error);
    void endFirmwareMaintenance();
    bool step(double elapsed_ms);

    const ChicaStatus& status() const;
    bool takePulseFrame(std::array<int, 18>& pulses);
    bool takeRelayCommand(bool& enabled);
    bool takePwmDiagnosticCommand(bool& enabled);
    std::string statusLine() const;

private:
    void updatePulses(const apk_model::WalkStepResult& step);
    double walkMagnitude() const;

    apk_model::RobotConfig config_;
    apk_model::WalkState walk_state_;
    apk_model::WalkCommand target_walk_;
    apk_model::WalkCommand filtered_walk_;
    ChicaStatus status_;
    int animation_ = 0;
    int gait_id_ = 5;
    int walk_step_count_ = 0;
    bool stop_requested_ = false;
    bool pulse_pending_ = false;
    bool relay_pending_ = false;
    bool relay_value_ = false;
    bool pwm_diagnostic_pending_ = false;
    bool pwm_diagnostic_value_ = false;
    uint64_t last_telemetry_ms_ = 0;
};
