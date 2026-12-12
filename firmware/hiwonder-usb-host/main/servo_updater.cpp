#include "servo_updater.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "usb/cdc_acm_host.h"
#include "usb/msc_host.h"
#include "usb/msc_host_vfs.h"

namespace {

constexpr uint32_t Uf2MagicStart0 = 0x0A324655;
constexpr uint32_t Uf2MagicStart1 = 0x9E5D5157;
constexpr uint32_t Uf2MagicEnd = 0x0AB16F30;
constexpr size_t Uf2BlockSize = 512;
constexpr size_t MaximumUf2Size = 2 * 1024 * 1024;
constexpr uint32_t Uf2FamilyIdPresent = 0x00002000;
constexpr uint32_t Rp2040FamilyId = 0xE48BFF56;
constexpr uint32_t Rp2040FlashStart = 0x10000000;
constexpr uint32_t Rp2040FlashEnd = 0x10200000;
constexpr uint16_t Rp2040Vid = 0x2E8A;
constexpr uint16_t Rp2040BootselPid = 0x0003;
const char* Tag = "servo_updater";

SemaphoreHandle_t mutex;
QueueHandle_t msc_queue;
std::vector<uint8_t> image;
std::string updater_status = "No UF2 uploaded";
cdc_acm_dev_hdl_t cdc_device;
bool image_validated;
bool upload_in_progress;
bool flash_in_progress;

uint32_t read32(const uint8_t* data)
{
    return static_cast<uint32_t>(data[0]) |
           (static_cast<uint32_t>(data[1]) << 8) |
           (static_cast<uint32_t>(data[2]) << 16) |
           (static_cast<uint32_t>(data[3]) << 24);
}

bool validateUf2(const std::vector<uint8_t>& data, std::string& error)
{
    if (data.empty() || data.size() % Uf2BlockSize != 0) {
        error = "UF2 length is not a nonzero multiple of 512";
        return false;
    }
    uint32_t expected_blocks = static_cast<uint32_t>(data.size() / Uf2BlockSize);
    for (uint32_t index = 0; index < expected_blocks; index++) {
        const uint8_t* block = data.data() + index * Uf2BlockSize;
        if (read32(block) != Uf2MagicStart0 || read32(block + 4) != Uf2MagicStart1 ||
            read32(block + 508) != Uf2MagicEnd) {
            error = "Invalid UF2 magic at block " + std::to_string(index);
            return false;
        }
        uint32_t flags = read32(block + 8);
        uint32_t target_address = read32(block + 12);
        uint32_t payload_size = read32(block + 16);
        uint32_t block_number = read32(block + 20);
        uint32_t total_blocks = read32(block + 24);
        uint32_t family_id = read32(block + 28);
        bool address_valid = target_address >= Rp2040FlashStart && payload_size <= Rp2040FlashEnd - target_address;
        if ((flags & Uf2FamilyIdPresent) == 0 || family_id != Rp2040FamilyId || !address_valid ||
            payload_size == 0 || payload_size > 476 || block_number != index || total_blocks != expected_blocks) {
            error = "Invalid UF2 metadata at block " + std::to_string(index);
            return false;
        }
    }
    return true;
}

void setStatus(const std::string& status, bool finished)
{
    xSemaphoreTake(mutex, portMAX_DELAY);
    updater_status = status;
    if (finished) flash_in_progress = false;
    xSemaphoreGive(mutex);
}

void flashUf2(uint8_t address)
{
    msc_host_device_handle_t device = nullptr;
    msc_host_vfs_handle_t vfs = nullptr;
    esp_err_t error = msc_host_install_device(address, &device);
    if (error != ESP_OK) {
        setStatus(std::string("Could not open BOOTSEL device: ") + esp_err_to_name(error), true);
        return;
    }

    msc_host_device_info_t info{};
    error = msc_host_get_device_info(device, &info);
    if (error == ESP_OK && (info.idVendor != Rp2040Vid || info.idProduct != Rp2040BootselPid)) {
        setStatus("Ignored non-RP2040 mass-storage device", false);
        msc_host_uninstall_device(device);
        return;
    }
    if (error == ESP_OK) {
        esp_vfs_fat_mount_config_t mount{};
        mount.format_if_mount_failed = false;
        mount.max_files = 2;
        mount.allocation_unit_size = 4096;
        error = msc_host_vfs_register(device, "/rp2", &mount, &vfs);
    }
    if (error == ESP_OK) {
        setStatus("RPI-RP2 detected; writing UF2", false);
        FILE* file = std::fopen("/rp2/SPOODER.UF2", "wb");
        if (file == nullptr) {
            error = ESP_FAIL;
        } else {
            size_t expected;
            const uint8_t* bytes;
            xSemaphoreTake(mutex, portMAX_DELAY);
            expected = image.size();
            bytes = image.data();
            xSemaphoreGive(mutex);
            size_t written = std::fwrite(bytes, 1, expected, file);
            if (std::fflush(file) != 0 || std::fclose(file) != 0 || written != expected) {
                error = ESP_FAIL;
            }
        }
    }

    if (error == ESP_OK) {
        setStatus("UF2 written; waiting for Servo 2040 reboot", true);
    } else {
        setStatus(std::string("UF2 write failed: ") + esp_err_to_name(error), true);
    }
    if (vfs != nullptr) msc_host_vfs_unregister(vfs);
    msc_host_uninstall_device(device);
}

void updaterTask(void*)
{
    while (true) {
        uint8_t address;
        if (xQueueReceive(msc_queue, &address, portMAX_DELAY) == pdTRUE) {
            flashUf2(address);
        }
    }
}

void mscEvent(const msc_host_event_t* event, void*)
{
    if (event->event != msc_host_event_t::MSC_DEVICE_CONNECTED) return;
    uint8_t address = event->device.address;
    if (xQueueSend(msc_queue, &address, 0) != pdTRUE) {
        setStatus("Could not queue BOOTSEL device", true);
    }
}

} // namespace

void setServoUpdaterCdcDevice(cdc_acm_dev_hdl_t device)
{
    xSemaphoreTake(mutex, portMAX_DELAY);
    cdc_device = device;
    xSemaphoreGive(mutex);
}

bool storeServoUf2Chunk(const uint8_t* data, size_t length, bool first, bool final, std::string& error)
{
    xSemaphoreTake(mutex, portMAX_DELAY);
    if (flash_in_progress || (!first && !upload_in_progress)) {
        error = flash_in_progress ? "A Servo 2040 update is already in progress" : "No UF2 upload is active";
        xSemaphoreGive(mutex);
        return false;
    }
    if (first) {
        if (upload_in_progress) {
            error = "Another UF2 upload is already in progress";
            xSemaphoreGive(mutex);
            return false;
        }
        image.clear();
        image.reserve(MaximumUf2Size);
        image_validated = false;
        upload_in_progress = true;
        updater_status = "Receiving UF2";
    }
    if (image.size() + length > MaximumUf2Size) {
        error = "UF2 exceeds 2 MiB limit";
        image.clear();
        image_validated = false;
        upload_in_progress = false;
        updater_status = error;
        xSemaphoreGive(mutex);
        return false;
    }
    image.insert(image.end(), data, data + length);
    if (final && !validateUf2(image, error)) {
        image.clear();
        image_validated = false;
        upload_in_progress = false;
        updater_status = error;
        xSemaphoreGive(mutex);
        return false;
    }
    if (final) {
        image_validated = true;
        upload_in_progress = false;
        updater_status = "UF2 validated; ready to flash";
    }
    xSemaphoreGive(mutex);
    return true;
}

void abortServoUf2Upload(const std::string& error)
{
    xSemaphoreTake(mutex, portMAX_DELAY);
    if (upload_in_progress) {
        image.clear();
        image_validated = false;
        upload_in_progress = false;
        updater_status = error;
    }
    xSemaphoreGive(mutex);
}

bool requestServoBootsel(std::string& error)
{
    xSemaphoreTake(mutex, portMAX_DELAY);
    cdc_acm_dev_hdl_t device = cdc_device;
    if (device == nullptr) {
        error = "Servo 2040 CDC is not connected";
        xSemaphoreGive(mutex);
        return false;
    }
    if (image.empty() || !image_validated) {
        error = "No validated UF2 is staged";
        xSemaphoreGive(mutex);
        return false;
    }
    if (flash_in_progress) {
        error = "A Servo 2040 update is already in progress";
        xSemaphoreGive(mutex);
        return false;
    }
    flash_in_progress = true;
    updater_status = "Requesting Servo 2040 BOOTSEL";
    xSemaphoreGive(mutex);

    esp_err_t result = cdc_acm_host_send_custom_request(device, 0x41, 0x01, 0, 2, 0, nullptr);
    if (result != ESP_OK) {
        error = esp_err_to_name(result);
        setStatus(std::string("BOOTSEL request failed: ") + error, true);
        return false;
    }
    return true;
}

void startServoUpdater()
{
    mutex = xSemaphoreCreateMutex();
    msc_queue = xQueueCreate(2, sizeof(uint8_t));
    ESP_ERROR_CHECK(mutex == nullptr || msc_queue == nullptr ? ESP_ERR_NO_MEM : ESP_OK);
    const msc_host_driver_config_t config = {
        .create_backround_task = true,
        .task_priority = 6,
        .stack_size = 6144,
        .core_id = tskNO_AFFINITY,
        .callback = mscEvent,
        .callback_arg = nullptr,
    };
    ESP_ERROR_CHECK(msc_host_install(&config));
    BaseType_t created = xTaskCreate(updaterTask, "servo_updater", 6144, nullptr, 7, nullptr);
    ESP_ERROR_CHECK(created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_LOGI(Tag, "Servo UF2 updater ready");
}

std::string servoUpdaterStatus()
{
    xSemaphoreTake(mutex, portMAX_DELAY);
    std::string status = updater_status;
    xSemaphoreGive(mutex);
    return status;
}
