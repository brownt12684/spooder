#include "display_status.h"

#include <cstdio>
#include <cstring>

#include "esp_log.h"
#include "freertos/task.h"
#include "network_control.h"
extern "C" {
#include "iic.h"
#include "ltdc.h"
#include "touch.h"
#include "xl9555.h"
}

namespace {

ChicaControllerCore* control;
SemaphoreHandle_t control_mutex;
const char* Tag = "spooder_display";

struct Button {
    uint16_t x1;
    uint16_t y1;
    uint16_t x2;
    uint16_t y2;
    const char* label;
    uint16_t color;
};

constexpr Button WifiButton{3, 3, 76, 34, "WIFI", DARKBLUE};
constexpr Button ConfigButton{83, 3, 157, 34, "CONFIG", GRAY};
constexpr Button CameraButton{164, 3, 237, 34, "CAMERA", GRAY};
constexpr Button BlockButton{3, 282, 76, 317, "BENCH", GRAY};
constexpr Button TorqueButton{83, 282, 157, 317, "TORQUE", RED};
constexpr Button SafeButton{164, 282, 237, 317, "SAFE", YELLOW};

bool torque_confirmation_pending;
TickType_t torque_confirmation_deadline;
char ui_notice[48] = "READY";
constexpr uint16_t ScreenBackground = 0x4208;

void setTextBackground(uint16_t color)
{
    g_back_color = color;
}

void drawButton(const Button& button, bool active = false)
{
    uint16_t color = active ? CYAN : button.color;
    lcd_fill(button.x1, button.y1, button.x2, button.y2, color);
    uint16_t text_color = color == YELLOW || color == GREEN || color == CYAN || color == GRAY ? BLACK : WHITE;
    setTextBackground(color);
    lcd_show_string(button.x1 + 4, button.y1 + 8, button.x2 - button.x1 - 8, 16, 16,
                    const_cast<char*>(button.label), text_color);
}

void drawFrame()
{
    lcd_clear(ScreenBackground);
    drawButton(WifiButton, true);
    drawButton(ConfigButton);
    drawButton(CameraButton);
    drawButton(BlockButton, true);
    drawButton(TorqueButton);
    drawButton(SafeButton);
    lcd_fill(0, 38, 239, 40, GRAY);
    lcd_fill(0, 278, 239, 280, GRAY);
    setTextBackground(ScreenBackground);
    lcd_show_string(56, 46, 180, 24, 24, const_cast<char*>("CHICA SERVER"), CYAN);
}

void clearRow(uint16_t y, uint16_t height)
{
    lcd_fill(0, y, 239, y + height - 1, ScreenBackground);
}

void updateTextRow(int cache_index, uint16_t x, uint16_t y, uint16_t width,
                   uint16_t height, const char* text, uint16_t color)
{
    static char cached_text[6][96] = {};
    static uint16_t cached_color[6] = {};
    if (std::strcmp(cached_text[cache_index], text) == 0 && cached_color[cache_index] == color) return;
    clearRow(y, height + 2);
    setTextBackground(ScreenBackground);
    lcd_show_string(x, y, width, height, 16, const_cast<char*>(text), color);
    std::snprintf(cached_text[cache_index], sizeof(cached_text[cache_index]), "%s", text);
    cached_color[cache_index] = color;
}

void drawInfo(const ChicaStatus& status)
{
    char line[96];
    std::snprintf(line, sizeof(line), "V: %5.2f", status.voltage);
    updateTextRow(0, 68, 79, 110, 16, line,
                  status.voltage >= 6.0 ? GREEN : (status.voltage > 0.2 ? RED : YELLOW));
    std::snprintf(line, sizeof(line), "I: %5.2f", status.current);
    updateTextRow(1, 68, 99, 110, 16, line, status.current < 8.0 ? GREEN : RED);
    std::snprintf(line, sizeof(line), "USB: %s", status.servo_connected ? "READY" : "WAIT");
    updateTextRow(2, 68, 119, 130, 16, line, status.servo_connected ? GREEN : RED);
    std::string address = stationAddress();
    std::snprintf(line, sizeof(line), "IP %s", address.empty() ? "192.168.4.1" : address.c_str());
    updateTextRow(3, 52, 139, 180, 16, line, address.empty() ? WHITE : GREEN);

    std::snprintf(line, sizeof(line), "%s | TQ %s | %s",
                  status.bench_mode ? "BENCH" : (status.fault ? "FAULT" : "ARMED"),
                  status.relay ? "ON" : "OFF",
                  status.walking ? "WALK" : "IDLE");
    updateTextRow(4, 38, 214, 198, 16, line,
                  status.fault ? RED : (status.relay ? YELLOW : GREEN));
    updateTextRow(5, 7, 242, 226, 16, ui_notice, YELLOW);

    static int last_torque_state = -1;
    int torque_state = status.relay || torque_confirmation_pending ? 1 : 0;
    if (torque_state != last_torque_state) {
        drawButton(TorqueButton, torque_state != 0);
        last_torque_state = torque_state;
    }
}

void drawTouchBlocks(const ChicaStatus& status)
{
    constexpr int DisplayOrder[6] = {0, 3, 1, 4, 2, 5};
    constexpr uint16_t Y[3] = {90, 142, 194};
    static int previous_contact[6] = {-1, -1, -1, -1, -1, -1};
    for (int position = 0; position < 6; position++) {
        int leg = DisplayOrder[position];
        bool contact = status.touches[leg] > 0.5;
        if (previous_contact[leg] == static_cast<int>(contact)) continue;
        previous_contact[leg] = contact;
        bool right = (position % 2) != 0;
        uint16_t center_x = right ? 220 : 20;
        uint16_t center_y = Y[position / 2];
        lcd_fill_circle(center_x, center_y, 13, contact ? RED : BLACK);
        lcd_draw_circle(center_x, center_y, 14, contact ? YELLOW : GRAY);
    }
}

void drawStatus()
{
    ChicaStatus status;
    xSemaphoreTake(control_mutex, portMAX_DELAY);
    status = control->status();
    xSemaphoreGive(control_mutex);
    drawInfo(status);
    drawTouchBlocks(status);
}

bool inside(uint16_t x, uint16_t y, const Button& button)
{
    return x >= button.x1 && x <= button.x2 && y >= button.y1 && y <= button.y2;
}

void safeOff()
{
    xSemaphoreTake(control_mutex, portMAX_DELAY);
    control->requestWalkStop();
    control->setRelay(false);
    xSemaphoreGive(control_mutex);
    torque_confirmation_pending = false;
    std::snprintf(ui_notice, sizeof(ui_notice), "MOTION STOPPED - TORQUE OFF");
}

void handleTorque()
{
    ChicaStatus status;
    xSemaphoreTake(control_mutex, portMAX_DELAY);
    status = control->status();
    xSemaphoreGive(control_mutex);
    if (status.relay) {
        safeOff();
        return;
    }
    TickType_t now = xTaskGetTickCount();
    if (!torque_confirmation_pending || now > torque_confirmation_deadline) {
        torque_confirmation_pending = true;
        torque_confirmation_deadline = now + pdMS_TO_TICKS(3000);
        std::snprintf(ui_notice, sizeof(ui_notice), "TAP TORQUE AGAIN TO ENABLE");
        return;
    }
    xSemaphoreTake(control_mutex, portMAX_DELAY);
    bool accepted = control->applyCommand("torque");
    xSemaphoreGive(control_mutex);
    torque_confirmation_pending = false;
    std::snprintf(ui_notice, sizeof(ui_notice), "%s", accepted ? "TORQUE REQUEST SENT" : "TORQUE REJECTED");
}

void handleTouch()
{
    static bool was_pressed = false;
    bool pressed = tp_dev.scan != nullptr && tp_dev.scan() != 0;
    if (pressed && !was_pressed) {
        // Speaker-forward portrait mounting: display is clockwise from the touch sensor's native frame.
        // X remains horizontal; Y is inverted so the physical top row maps to the visual top row.
        uint16_t raw_x = tp_dev.x[0];
        uint16_t raw_y = tp_dev.y[0];
        if (raw_x >= lcddev.width) raw_x = lcddev.width - 1;
        if (raw_y >= lcddev.height) raw_y = lcddev.height - 1;
        uint16_t x = (lcddev.width - 1) - raw_x;
        uint16_t y = (lcddev.height - 1) - raw_y;
        if (inside(x, y, TorqueButton)) handleTorque();
        else if (inside(x, y, SafeButton)) safeOff();
        else if (inside(x, y, WifiButton)) {
            std::string address = stationAddress();
            std::snprintf(ui_notice, sizeof(ui_notice), "IP %s", address.empty() ? "192.168.4.1" : address.c_str());
        }
        else if (inside(x, y, ConfigButton)) std::snprintf(ui_notice, sizeof(ui_notice), "PIXEL CALIBRATION LOADED");
        else if (inside(x, y, CameraButton)) std::snprintf(ui_notice, sizeof(ui_notice), "CAMERA NOT ENABLED");
        else if (inside(x, y, BlockButton)) {
            xSemaphoreTake(control_mutex, portMAX_DELAY);
            bool accepted = control->applyCommand("bench");
            ChicaStatus status = control->status();
            xSemaphoreGive(control_mutex);
            std::snprintf(ui_notice, sizeof(ui_notice), "%s",
                          accepted ? (status.bench_mode ? "BENCH MODE ACTIVE" : "BENCH RELEASED - USE CAUTION")
                                   : "BENCH COMMAND REJECTED");
            drawButton(BlockButton, status.bench_mode);
        }
        drawStatus();
    }
    was_pressed = pressed;
}

void displayTask(void*)
{
    ESP_ERROR_CHECK(myiic_init());
    ESP_ERROR_CHECK(xl9555_init());
    lcd_init();
    esp_err_t touch_result = tp_dev.init();
    ESP_LOGI(Tag, "Portrait Android-style display initialized; touch=%s", esp_err_to_name(touch_result));
    drawFrame();
    drawStatus();
    TickType_t last_draw = xTaskGetTickCount();
    while (true) {
        TickType_t now = xTaskGetTickCount();
        if (torque_confirmation_pending && now > torque_confirmation_deadline) {
            torque_confirmation_pending = false;
            std::snprintf(ui_notice, sizeof(ui_notice), "TORQUE CONFIRMATION EXPIRED");
            drawStatus();
        }
        if (now - last_draw >= pdMS_TO_TICKS(1000)) {
            drawStatus();
            last_draw = now;
        }
        if (touch_result == ESP_OK) handleTouch();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

} // namespace

void startDisplayStatus(ChicaControllerCore* controller, SemaphoreHandle_t controller_mutex)
{
    control = controller;
    control_mutex = controller_mutex;
    BaseType_t created = xTaskCreate(displayTask, "display", 8192, nullptr, 4, nullptr);
    ESP_ERROR_CHECK(created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
