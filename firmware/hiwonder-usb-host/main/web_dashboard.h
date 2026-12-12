#pragma once

#include "chica_controller.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

void startWebDashboard(ChicaControllerCore* controller, SemaphoreHandle_t controller_mutex);
