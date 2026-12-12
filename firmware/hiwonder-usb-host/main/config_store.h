#pragma once

#include <string>

bool loadStoredChicaConfig(std::string& config_text);
bool saveStoredChicaConfig(const std::string& config_text);
bool loadStoredWifi(std::string& ssid, std::string& password);
bool saveStoredWifi(const std::string& ssid, const std::string& password);
