#include "config_store.h"

#include <vector>

#include "nvs.h"
#include "nvs_flash.h"

namespace {
constexpr char Namespace[] = "spooder";
constexpr char ConfigKey[] = "chica_config";
constexpr char WifiSsidKey[] = "wifi_ssid";
constexpr char WifiPasswordKey[] = "wifi_password";
}

bool loadStoredChicaConfig(std::string& config_text)
{
    nvs_handle_t handle;
    if (nvs_open(Namespace, NVS_READONLY, &handle) != ESP_OK) return false;
    size_t size = 0;
    esp_err_t error = nvs_get_blob(handle, ConfigKey, nullptr, &size);
    if (error != ESP_OK || size == 0 || size > 16384) {
        nvs_close(handle);
        return false;
    }
    std::vector<char> data(size);
    error = nvs_get_blob(handle, ConfigKey, data.data(), &size);
    nvs_close(handle);
    if (error != ESP_OK) return false;
    config_text.assign(data.begin(), data.end());
    return true;
}

bool saveStoredChicaConfig(const std::string& config_text)
{
    if (config_text.empty() || config_text.size() > 16384) return false;
    nvs_handle_t handle;
    if (nvs_open(Namespace, NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t error = nvs_set_blob(handle, ConfigKey, config_text.data(), config_text.size());
    if (error == ESP_OK) error = nvs_commit(handle);
    nvs_close(handle);
    return error == ESP_OK;
}

bool loadStoredWifi(std::string& ssid, std::string& password)
{
    nvs_handle_t handle;
    if (nvs_open(Namespace, NVS_READONLY, &handle) != ESP_OK) return false;
    size_t ssid_size = 0;
    size_t password_size = 0;
    esp_err_t error = nvs_get_str(handle, WifiSsidKey, nullptr, &ssid_size);
    if (error == ESP_OK) error = nvs_get_str(handle, WifiPasswordKey, nullptr, &password_size);
    if (error != ESP_OK || ssid_size < 2 || ssid_size > 33 || password_size == 0 || password_size > 64) {
        nvs_close(handle);
        return false;
    }
    std::vector<char> ssid_data(ssid_size);
    std::vector<char> password_data(password_size);
    error = nvs_get_str(handle, WifiSsidKey, ssid_data.data(), &ssid_size);
    if (error == ESP_OK) error = nvs_get_str(handle, WifiPasswordKey, password_data.data(), &password_size);
    nvs_close(handle);
    if (error != ESP_OK) return false;
    ssid.assign(ssid_data.data());
    password.assign(password_data.data());
    return true;
}

bool saveStoredWifi(const std::string& ssid, const std::string& password)
{
    if (ssid.empty() || ssid.size() > 32 || password.size() > 63) return false;
    nvs_handle_t handle;
    if (nvs_open(Namespace, NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t error = nvs_set_str(handle, WifiSsidKey, ssid.c_str());
    if (error == ESP_OK) error = nvs_set_str(handle, WifiPasswordKey, password.c_str());
    if (error == ESP_OK) error = nvs_commit(handle);
    nvs_close(handle);
    return error == ESP_OK;
}
