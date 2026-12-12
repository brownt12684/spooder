#include "chica_config.h"

#include <array>
#include <cerrno>
#include <cstdlib>
#include <sstream>
#include <vector>

namespace {

const std::array<std::string, 6> LegNames = {"L1", "L2", "L3", "R1", "R2", "R3"};

bool parseInteger(const std::string& text, int& value)
{
    char* end;
    errno = 0;
    long parsed = std::strtol(text.c_str(), &end, 10);
    if (errno != 0 || end == text.c_str() || *end != '\0') return false;
    value = static_cast<int>(parsed);
    return true;
}

bool parseDouble(const std::string& text, double& value)
{
    char* end;
    errno = 0;
    value = std::strtod(text.c_str(), &end);
    return errno == 0 && end != text.c_str() && *end == '\0';
}

bool servoNameIndex(const std::string& name, int& leg, int& joint)
{
    if (name.size() != 3 || (name[0] != 'L' && name[0] != 'R') ||
        name[1] < '1' || name[1] > '3' || name[2] < '1' || name[2] > '3') return false;
    leg = (name[0] == 'L' ? 0 : 3) + (name[1] - '1');
    joint = name[2] - '1';
    return true;
}

} // namespace

bool parseChicaConfig(const std::string& text, ParsedChicaConfig& output, std::string& error)
{
    output.robot = apk_model::makeDefaultConfig();
    output.servo = chica_apk_servo_config();
    std::array<bool, 18> servo_seen{};
    std::array<bool, 18> channel_seen{};

    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        size_t comment = line.find('#');
        if (comment != std::string::npos) line.erase(comment);
        std::istringstream fields(line);
        std::vector<std::string> tokens;
        std::string token;
        while (fields >> token) tokens.push_back(token);
        if (tokens.empty()) continue;

        int leg;
        int joint;
        if (servoNameIndex(tokens[0], leg, joint)) {
            if (tokens.size() != 4 || tokens[1].size() < 2 || tokens[1][0] != 'P') {
                error = "Invalid servo line: " + tokens[0];
                return false;
            }
            int channel;
            int minus45;
            int plus45;
            if (!parseInteger(tokens[1].substr(1), channel) || !parseInteger(tokens[2], minus45) ||
                !parseInteger(tokens[3], plus45) || channel < 0 || channel >= 18 ||
                minus45 < 500 || minus45 > 2500 || plus45 < 500 || plus45 > 2500 ||
                minus45 == plus45) {
                error = "Unsafe servo calibration: " + tokens[0];
                return false;
            }
            int servo_index = leg * 3 + joint;
            if (servo_seen[servo_index] || channel_seen[channel]) {
                error = "Duplicate servo or channel: " + tokens[0];
                return false;
            }
            servo_seen[servo_index] = true;
            channel_seen[channel] = true;
            output.servo.pin[leg][joint] = channel;
            output.servo.calibration[leg][joint][0] = minus45;
            output.servo.calibration[leg][joint][1] = plus45;
            continue;
        }

        if (tokens.size() < 2) continue;
        double value;
        if (!parseDouble(tokens[1], value)) continue;
        if (tokens[0] == "COXA_LEN") output.robot.coxa_len = value;
        else if (tokens[0] == "FEMUR_LEN") output.robot.femur_len = value;
        else if (tokens[0] == "TIBIA_LEN") output.robot.tibia_len = value;
        else if (tokens[0] == "L1_TO_R1") output.robot.l1_to_r1 = value;
        else if (tokens[0] == "L1_TO_L3") output.robot.l1_to_l3 = value;
        else if (tokens[0] == "L2_TO_R2") output.robot.l2_to_r2 = value;
        else if (tokens[0] == "LEG_CONNECTION_Z") output.robot.leg_connection_z = value;
        else if (tokens[0] == "LEG_SITTING_Z") output.robot.leg_sitting_z = value;
        else if (tokens[0] == "COXA_ATTACH_ANGLE") {
            output.servo.coxaAttach[0] = value;
            output.servo.coxaAttach[1] = 0.0;
            output.servo.coxaAttach[2] = -value;
            output.servo.coxaAttach[3] = value;
            output.servo.coxaAttach[4] = 0.0;
            output.servo.coxaAttach[5] = -value;
        } else if (tokens[0] == "FEMUR_ATTACH_ANGLE") output.servo.femurAttach = value;
        else if (tokens[0] == "TIBIA_ATTACH_ANGLE") output.servo.tibiaAttach = value;
        else if (tokens[0] == "MODE_STANDARD" && tokens.size() >= 9) {
            parseDouble(tokens[1], output.robot.leg_radius);
            parseDouble(tokens[2], output.robot.corner_leg_angle_deg);
            parseDouble(tokens[3], output.robot.elongation);
            parseDouble(tokens[5], output.robot.swing_lift);
            parseDouble(tokens[8], output.robot.walk_anim_factor);
        }
    }

    for (size_t index = 0; index < servo_seen.size(); index++) {
        if (!servo_seen[index]) {
            error = "Missing servo calibration for " + LegNames[index / 3] + std::to_string((index % 3) + 1);
            return false;
        }
    }
    if (output.robot.coxa_len <= 0 || output.robot.femur_len <= 0 || output.robot.tibia_len <= 0) {
        error = "Invalid leg geometry";
        return false;
    }

    double half_front_width = output.robot.l1_to_r1 / 2.0;
    double half_length = output.robot.l1_to_l3 / 2.0;
    double half_middle_width = output.robot.l2_to_r2 / 2.0;
    double mount_z = output.robot.leg_connection_z;
    output.robot.mounts[0] = {-half_front_width, half_length, mount_z};
    output.robot.mounts[1] = {-half_middle_width, 0.0, mount_z};
    output.robot.mounts[2] = {-half_front_width, -half_length, mount_z};
    output.robot.mounts[3] = {half_front_width, half_length, mount_z};
    output.robot.mounts[4] = {half_middle_width, 0.0, mount_z};
    output.robot.mounts[5] = {half_front_width, -half_length, mount_z};
    output.robot.neutral_feet = apk_model::makeNeutralFeet(
        output.robot.leg_radius, output.robot.leg_sitting_z,
        output.robot.corner_leg_angle_deg, output.robot.elongation,
        std::vector<int>(apk_model::ApkLegOrder.begin(), apk_model::ApkLegOrder.end()));
    output.robot.femur_scale = ((output.robot.femur_len + 80.0) / 2.0) / 80.0;
    return true;
}
