#include <array>
#include <cstdint>

#include "chica_controller.h"
#include "config_store.h"
#include "default_chica_config.h"
#include "display_status.h"
#include "esp_check.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "network_control.h"
#include "nvs_flash.h"
#include "servo2040_protocol.h"
#include "servo_updater.h"
#include "usb/cdc_acm_host.h"
#include "usb/usb_host.h"
#include "web_dashboard.h"

namespace {

constexpr int UsbHostTaskPriority = 20;
constexpr uint16_t Servo2040Vid = 0x2E8A;
constexpr uint16_t Servo2040Pid = 0x000A;
constexpr uint8_t Servo2040Interface = 0;
constexpr uint8_t Servo2040RelayPin = 26;
constexpr uint8_t Servo2040PwmDiagnosticPin = 27;
constexpr uint32_t UsbTimeoutMs = 1000;
constexpr TickType_t ControlPeriod = pdMS_TO_TICKS(10);
constexpr TickType_t TelemetryPeriod = pdMS_TO_TICKS(100);
constexpr TickType_t StatusPeriod = pdMS_TO_TICKS(2000);

const char* Tag = "spooder";
QueueHandle_t app_queue;
SemaphoreHandle_t controller_mutex;
cdc_acm_dev_hdl_t servo_device;
servo2040_response_parser_t response_parser;
ChicaControllerCore controller;
volatile bool usb_host_ready;
volatile bool usb_device_seen;

using AppEventId = enum {
    DeviceFound,
    ResponseReady,
    DeviceGone,
};

struct AppEvent {
    AppEventId id;
};

void postEvent(AppEventId id)
{
    if (app_queue != nullptr) {
        const AppEvent event = {.id = id};
        xQueueSend(app_queue, &event, 0);
    }
}

bool handleRx(const uint8_t* data, size_t length, void*)
{
    servo2040_parse_result_t result = servo2040_parser_push(&response_parser, data, length);
    if (result == SERVO2040_PARSE_COMPLETE) {
        postEvent(ResponseReady);
    } else if (result == SERVO2040_PARSE_INVALID) {
        ESP_LOGE(Tag, "Invalid response from Servo 2040");
    }
    return true;
}

void handleDeviceEvent(const cdc_acm_host_dev_event_data_t* event, void*)
{
    if (event->type == CDC_ACM_HOST_DEVICE_DISCONNECTED) {
        postEvent(DeviceGone);
    } else if (event->type == CDC_ACM_HOST_ERROR) {
        ESP_LOGE(Tag, "Servo 2040 CDC error: %d", event->data.error);
    }
}

void handleNewDevice(usb_device_handle_t usb_device)
{
    const usb_device_desc_t* descriptor;
    if (usb_host_get_device_descriptor(usb_device, &descriptor) != ESP_OK) {
        return;
    }
    usb_device_seen = true;
    ESP_LOGI(Tag, "USB device VID=0x%04X PID=0x%04X", descriptor->idVendor, descriptor->idProduct);
    if (descriptor->idVendor == Servo2040Vid && descriptor->idProduct == Servo2040Pid) {
        postEvent(DeviceFound);
    }
}

void usbHostTask(void* argument)
{
    TaskHandle_t app_task = static_cast<TaskHandle_t>(argument);
    usb_host_config_t host_config{};
    host_config.skip_phy_setup = false;
    host_config.intr_flags = ESP_INTR_FLAG_LOWMED;
    ESP_ERROR_CHECK(usb_host_install(&host_config));
    cdc_acm_host_driver_config_t cdc_config{};
    cdc_config.driver_task_stack_size = 4096;
    cdc_config.driver_task_priority = UsbHostTaskPriority + 1;
    cdc_config.xCoreID = 0;
    cdc_config.new_dev_cb = handleNewDevice;
    ESP_ERROR_CHECK(cdc_acm_host_install(&cdc_config));
    usb_host_ready = true;
    xTaskNotifyGive(app_task);
    while (true) {
        uint32_t event_flags;
        ESP_ERROR_CHECK(usb_host_lib_handle_events(portMAX_DELAY, &event_flags));
    }
}

esp_err_t openServo2040()
{
    if (servo_device != nullptr) {
        return ESP_OK;
    }
    cdc_acm_host_device_config_t config{};
    config.connection_timeout_ms = 1000;
    config.out_buffer_size = 128;
    config.in_buffer_size = 128;
    config.event_cb = handleDeviceEvent;
    config.data_cb = handleRx;
    config.user_arg = nullptr;
    esp_err_t error = cdc_acm_host_open(
        Servo2040Vid, Servo2040Pid, Servo2040Interface, &config, &servo_device);
    if (error == ESP_OK) {
        setServoUpdaterCdcDevice(servo_device);
        ESP_LOGI(Tag, "Servo 2040 CDC interface opened");
        cdc_acm_host_set_control_line_state(servo_device, true, false);
        xSemaphoreTake(controller_mutex, portMAX_DELAY);
        controller.setServoConnected(true);
        xSemaphoreGive(controller_mutex);
    }
    return error;
}

esp_err_t requestTelemetry()
{
    if (servo_device == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t request[3];
    servo2040_build_get_request(0, SERVO2040_READABLE_COUNT, request);
    servo2040_parser_reset(&response_parser);
    return cdc_acm_host_data_tx_blocking(servo_device, request, sizeof(request), UsbTimeoutMs);
}

esp_err_t sendPulseFrame(const std::array<int, 18>& pulses)
{
    if (servo_device == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t frame[SERVO2040_PULSE_FRAME_SIZE];
    if (!servo2040_build_pulse_frame(pulses.data(), frame)) {
        return ESP_ERR_INVALID_ARG;
    }
    return cdc_acm_host_data_tx_blocking(servo_device, frame, sizeof(frame), UsbTimeoutMs);
}

esp_err_t sendRelay(bool enabled)
{
    if (servo_device == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t frame[SERVO2040_DIGITAL_FRAME_SIZE];
    servo2040_build_digital_frame(Servo2040RelayPin, enabled, frame);
    return cdc_acm_host_data_tx_blocking(servo_device, frame, sizeof(frame), UsbTimeoutMs);
}

void decodeTelemetry()
{
    std::array<uint16_t, SERVO2040_READABLE_COUNT> values{};
    size_t count = servo2040_decode_values(&response_parser, values.data(), values.size());
    if (count != values.size()) {
        ESP_LOGE(Tag, "Incomplete telemetry response: %u values", static_cast<unsigned>(count));
        return;
    }
    xSemaphoreTake(controller_mutex, portMAX_DELAY);
    controller.setTelemetry(values);
    xSemaphoreGive(controller_mutex);
}

void controlTask(void*)
{
    int64_t previous = esp_timer_get_time();
    while (true) {
        int64_t now = esp_timer_get_time();
        double elapsed_ms = (now - previous) / 1000.0;
        previous = now;
        std::array<int, 18> pulses{};
        bool relay = false;
        bool have_pulses;
        bool have_relay;
        bool pwm_diagnostic = false;
        bool have_pwm_diagnostic;
        xSemaphoreTake(controller_mutex, portMAX_DELAY);
        controller.updateSafety(static_cast<uint64_t>(now / 1000));
        controller.step(elapsed_ms);
        have_pulses = controller.takePulseFrame(pulses);
        have_relay = controller.takeRelayCommand(relay);
        have_pwm_diagnostic = controller.takePwmDiagnosticCommand(pwm_diagnostic);
        xSemaphoreGive(controller_mutex);
        if (have_pulses) {
            esp_err_t error = sendPulseFrame(pulses);
            if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
                ESP_LOGE(Tag, "Pulse write failed: %s", esp_err_to_name(error));
            }
            if (have_relay && relay) {
                vTaskDelay(pdMS_TO_TICKS(40));
            }
        }
        if (have_pwm_diagnostic && servo_device != nullptr) {
            uint8_t frame[SERVO2040_DIGITAL_FRAME_SIZE];
            servo2040_build_digital_frame(Servo2040PwmDiagnosticPin, pwm_diagnostic, frame);
            esp_err_t error = cdc_acm_host_data_tx_blocking(servo_device, frame, sizeof(frame), UsbTimeoutMs);
            if (error != ESP_OK) ESP_LOGE(Tag, "PWM diagnostic write failed: %s", esp_err_to_name(error));
        }
        if (have_relay) {
            esp_err_t error = sendRelay(relay);
            if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
                ESP_LOGE(Tag, "Relay write failed: %s", esp_err_to_name(error));
            }
        }
        vTaskDelay(ControlPeriod);
    }
}

void telemetryTask(void*)
{
    while (true) {
        if (servo_device != nullptr) {
            esp_err_t error = requestTelemetry();
            if (error != ESP_OK) {
                ESP_LOGW(Tag, "Telemetry request failed: %s", esp_err_to_name(error));
            }
        }
        vTaskDelay(TelemetryPeriod);
    }
}

void statusTask(void*)
{
    while (true) {
        xSemaphoreTake(controller_mutex, portMAX_DELAY);
        std::string line = controller.statusLine();
        xSemaphoreGive(controller_mutex);
        ESP_LOGI(Tag, "HOST=%s USB=%s %s",
                 usb_host_ready ? "ready" : "starting",
                 usb_device_seen ? "seen" : "none",
                 line.c_str());
        vTaskDelay(StatusPeriod);
    }
}

} // namespace

extern "C" void app_main(void)
{
    esp_reset_reason_t reset_reason = esp_reset_reason();
    controller.setResetReason(static_cast<uint32_t>(reset_reason));
    ESP_LOGW(Tag, "RESET_REASON=%d (brownout=%d watchdog=%d panic=%d software=%d)",
             static_cast<int>(reset_reason),
             reset_reason == ESP_RST_BROWNOUT,
             reset_reason == ESP_RST_TASK_WDT || reset_reason == ESP_RST_INT_WDT || reset_reason == ESP_RST_WDT,
             reset_reason == ESP_RST_PANIC,
             reset_reason == ESP_RST_SW);
    servo2040_parser_reset(&response_parser);
    esp_err_t nvs_result = nvs_flash_init();
    if (nvs_result == ESP_ERR_NVS_NO_FREE_PAGES || nvs_result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    } else {
        ESP_ERROR_CHECK(nvs_result);
    }
    std::string stored_config;
    std::string error;
    if (loadStoredChicaConfig(stored_config)) {
        if (!controller.applyConfiguration(stored_config, error)) {
            ESP_LOGE(Tag, "Stored calibration rejected: %s", error.c_str());
        } else {
            ESP_LOGI(Tag, "Stored Pixel calibration loaded");
        }
    } else {
        stored_config = DefaultChicaConfig;
        if (!controller.applyConfiguration(stored_config, error)) {
            ESP_LOGE(Tag, "Embedded Pixel calibration rejected: %s", error.c_str());
        } else if (!saveStoredChicaConfig(stored_config)) {
            ESP_LOGE(Tag, "Could not persist embedded Pixel calibration");
        } else {
            ESP_LOGI(Tag, "Embedded Pixel calibration loaded and persisted");
        }
    }
    app_queue = xQueueCreate(8, sizeof(AppEvent));
    controller_mutex = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(app_queue == nullptr || controller_mutex == nullptr ? ESP_ERR_NO_MEM : ESP_OK);

    BaseType_t created = xTaskCreate(
        usbHostTask, "usb_host", 4096, xTaskGetCurrentTaskHandle(), UsbHostTaskPriority, nullptr);
    ESP_ERROR_CHECK(created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    created = xTaskCreate(controlTask, "control", 6144, nullptr, 12, nullptr);
    ESP_ERROR_CHECK(created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    created = xTaskCreate(telemetryTask, "telemetry", 4096, nullptr, 10, nullptr);
    ESP_ERROR_CHECK(created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    created = xTaskCreate(statusTask, "status", 4096, nullptr, 5, nullptr);
    ESP_ERROR_CHECK(created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    startDisplayStatus(&controller, controller_mutex);
    startNetworkControl(&controller, controller_mutex);
    startServoUpdater();
    startWebDashboard(&controller, controller_mutex);

    ESP_LOGI(Tag, "Waiting for Servo 2040; torque defaults OFF");
    while (true) {
        AppEvent event;
        if (xQueueReceive(app_queue, &event, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        switch (event.id) {
        case DeviceFound:
            if (openServo2040() == ESP_OK) {
                sendRelay(false);
                requestTelemetry();
            }
            break;
        case ResponseReady:
            decodeTelemetry();
            break;
        case DeviceGone:
            usb_device_seen = false;
            setServoUpdaterCdcDevice(nullptr);
            if (servo_device != nullptr) {
                cdc_acm_host_close(servo_device);
                servo_device = nullptr;
            }
            xSemaphoreTake(controller_mutex, portMAX_DELAY);
            controller.setServoConnected(false);
            xSemaphoreGive(controller_mutex);
            servo2040_parser_reset(&response_parser);
            break;
        }
    }
}
