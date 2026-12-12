#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "usb/cdc_acm_host.h"

void setServoUpdaterCdcDevice(cdc_acm_dev_hdl_t device);
bool storeServoUf2Chunk(const uint8_t* data, size_t length, bool first, bool final, std::string& error);
void abortServoUf2Upload(const std::string& error);
bool requestServoBootsel(std::string& error);
void startServoUpdater();
std::string servoUpdaterStatus();
