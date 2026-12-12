#pragma once

#include <string>
#include <vector>

#include "chica_controller.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

struct WifiNetwork {
    std::string ssid;
    int rssi;
    bool secured;
};

void startNetworkControl(ChicaControllerCore* controller, SemaphoreHandle_t controller_mutex);
bool scanStations(std::vector<WifiNetwork>& networks, std::string& error);
bool configureStation(const std::string& ssid, const std::string& password, std::string& error);
std::string stationStatus();
std::string stationAddress();
