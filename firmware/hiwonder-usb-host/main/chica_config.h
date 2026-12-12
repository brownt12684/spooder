#pragma once

#include <string>

#include "chica/apk_model.h"
#include "chica/pulse_conversion.h"

struct ParsedChicaConfig {
    apk_model::RobotConfig robot;
    ChicaServoConfig servo;
};

bool parseChicaConfig(const std::string& text, ParsedChicaConfig& config, std::string& error);
