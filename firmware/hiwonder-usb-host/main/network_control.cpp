#include "network_control.h"

#include <cerrno>
#include <cstring>
#include <string>

#include "config_store.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

namespace {

constexpr char AccessPointName[] = "Spooder";
constexpr char AccessPointPassword[] = "spooder-safe";
constexpr int ControlPort = 18711;
constexpr size_t MaximumCommandLength = 127;
const char* Tag = "spooder_net";

ChicaControllerCore* control;
SemaphoreHandle_t control_mutex;
SemaphoreHandle_t station_mutex;
esp_netif_t* station_netif;
std::string station_status = "Not configured";
std::string station_address;

std::string statusWithPrefix(const char* prefix)
{
    xSemaphoreTake(control_mutex, portMAX_DELAY);
    std::string line = prefix + control->statusLine();
    xSemaphoreGive(control_mutex);
    line.push_back('\n');
    return line;
}

bool sendAll(int socket, const std::string& text)
{
    size_t sent = 0;
    while (sent < text.size()) {
        int result = send(socket, text.data() + sent, text.size() - sent, 0);
        if (result <= 0) return false;
        sent += static_cast<size_t>(result);
    }
    return true;
}

void forceSafeDisconnect()
{
    xSemaphoreTake(control_mutex, portMAX_DELAY);
    control->requestWalkStop();
    control->setRelay(false);
    xSemaphoreGive(control_mutex);
}

void handleClient(int client)
{
    timeval timeout{1, 0};
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    if (!sendAll(client, statusWithPrefix("ready:"))) return;

    std::string command;
    char buffer[64];
    while (true) {
        int count = recv(client, buffer, sizeof(buffer), 0);
        if (count == 0) break;
        if (count < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
            break;
        }
        for (int index = 0; index < count; index++) {
            char byte = buffer[index];
            if (byte == '\r') continue;
            if (byte != '\n') {
                if (command.size() >= MaximumCommandLength) {
                    sendAll(client, "error:command-too-long\n");
                    forceSafeDisconnect();
                    return;
                }
                command.push_back(byte);
                continue;
            }
            if (command == "bye") {
                forceSafeDisconnect();
                return;
            }
            if (command.rfind("config:", 0) == 0) {
                std::string config_text = command.substr(7);
                for (size_t pos = 0; (pos = config_text.find("\\n", pos)) != std::string::npos; ) {
                    config_text.replace(pos, 2, "\n");
                    pos++;
                }
                std::string error;
                xSemaphoreTake(control_mutex, portMAX_DELAY);
                bool accepted = control->applyConfiguration(config_text, error);
                xSemaphoreGive(control_mutex);
                if (accepted) accepted = saveStoredChicaConfig(config_text);
                if (!sendAll(client, accepted ? statusWithPrefix("ready:") : "error:invalid-config:" + error + "\n")) {
                    forceSafeDisconnect();
                    return;
                }
                command.clear();
                continue;
            }
            xSemaphoreTake(control_mutex, portMAX_DELAY);
            bool accepted = control->applyCommand(command);
            xSemaphoreGive(control_mutex);
            if (!sendAll(client, accepted ? statusWithPrefix("ready:") : "error:unsupported-command\n")) {
                forceSafeDisconnect();
                return;
            }
            command.clear();
        }
    }
    forceSafeDisconnect();
}

void serverTask(void*)
{
    while (true) {
        int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
        if (listener < 0) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        int reuse = 1;
        setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(ControlPort);
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
            listen(listener, 1) != 0) {
            close(listener);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        ESP_LOGI(Tag, "Chica TCP control listening on 192.168.4.1:%d", ControlPort);
        sockaddr_in source{};
        socklen_t source_length = sizeof(source);
        int client = accept(listener, reinterpret_cast<sockaddr*>(&source), &source_length);
        if (client >= 0) {
            handleClient(client);
            shutdown(client, SHUT_RDWR);
            close(client);
        }
        close(listener);
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

void networkEvent(void*, esp_event_base_t base, int32_t id, void* data)
{
    xSemaphoreTake(station_mutex, portMAX_DELAY);
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        station_status = "Disconnected; reconnecting";
        station_address.clear();
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto* event = static_cast<const ip_event_got_ip_t*>(data);
        char address[16];
        esp_ip4addr_ntoa(&event->ip_info.ip, address, sizeof(address));
        station_address = address;
        station_status = std::string("Connected at http://") + address + "/";
        ESP_LOGI(Tag, "Station connected at %s", address);
    }
    xSemaphoreGive(station_mutex);
}

void startAccessPoint()
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap();
    station_netif = esp_netif_create_default_wifi_sta();
    ESP_ERROR_CHECK(station_netif == nullptr ? ESP_ERR_NO_MEM : ESP_OK);
    station_mutex = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(station_mutex == nullptr ? ESP_ERR_NO_MEM : ESP_OK);
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, networkEvent, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, networkEvent, nullptr));
    wifi_init_config_t wifi_init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_init));

    wifi_config_t config{};
    std::memcpy(config.ap.ssid, AccessPointName, sizeof(AccessPointName));
    std::memcpy(config.ap.password, AccessPointPassword, sizeof(AccessPointPassword));
    config.ap.ssid_len = sizeof(AccessPointName) - 1;
    config.ap.channel = 6;
    config.ap.max_connection = 2;
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    config.ap.pmf_cfg.required = true;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &config));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(Tag, "Wi-Fi AP '%s' ready at 192.168.4.1", AccessPointName);

    std::string ssid;
    std::string password;
    if (loadStoredWifi(ssid, password)) {
        std::string error;
        if (!configureStation(ssid, password, error)) {
            ESP_LOGE(Tag, "Stored Wi-Fi connection failed: %s", error.c_str());
        } else {
            ESP_LOGI(Tag, "Connecting to stored Wi-Fi network '%s'", ssid.c_str());
        }
    }
}

} // namespace

void startNetworkControl(ChicaControllerCore* controller, SemaphoreHandle_t controller_mutex)
{
    control = controller;
    control_mutex = controller_mutex;
    startAccessPoint();
    BaseType_t created = xTaskCreate(serverTask, "chica_tcp", 6144, nullptr, 7, nullptr);
    ESP_ERROR_CHECK(created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}

bool scanStations(std::vector<WifiNetwork>& networks, std::string& error)
{
    wifi_scan_config_t scan{};
    scan.show_hidden = false;
    esp_err_t result = esp_wifi_scan_start(&scan, true);
    if (result != ESP_OK) {
        error = esp_err_to_name(result);
        return false;
    }
    uint16_t count = 0;
    result = esp_wifi_scan_get_ap_num(&count);
    if (result != ESP_OK) {
        error = esp_err_to_name(result);
        return false;
    }
    if (count > 32) count = 32;
    std::vector<wifi_ap_record_t> records(count);
    result = count == 0 ? ESP_OK : esp_wifi_scan_get_ap_records(&count, records.data());
    if (result != ESP_OK) {
        error = esp_err_to_name(result);
        return false;
    }
    networks.clear();
    for (uint16_t index = 0; index < count; index++) {
        std::string ssid(reinterpret_cast<const char*>(records[index].ssid));
        if (ssid.empty()) continue;
        bool duplicate = false;
        for (const WifiNetwork& network : networks) {
            if (network.ssid == ssid) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) networks.push_back({ssid, records[index].rssi, records[index].authmode != WIFI_AUTH_OPEN});
    }
    return true;
}

bool configureStation(const std::string& ssid, const std::string& password, std::string& error)
{
    if (ssid.empty() || ssid.size() > 32 || password.size() > 63 || (!password.empty() && password.size() < 8)) {
        error = "SSID or password length is invalid";
        return false;
    }
    wifi_config_t config{};
    std::memcpy(config.sta.ssid, ssid.data(), ssid.size());
    std::memcpy(config.sta.password, password.data(), password.size());
    config.sta.threshold.authmode = password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    config.sta.pmf_cfg.capable = true;
    esp_err_t result = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (result == ESP_OK && !saveStoredWifi(ssid, password)) {
        error = "Could not save Wi-Fi credentials";
        return false;
    }
    if (result == ESP_OK) result = esp_wifi_connect();
    if (result != ESP_OK) {
        error = esp_err_to_name(result);
        return false;
    }
    xSemaphoreTake(station_mutex, portMAX_DELAY);
    station_status = std::string("Connecting to ") + ssid;
    xSemaphoreGive(station_mutex);
    return true;
}

std::string stationStatus()
{
    xSemaphoreTake(station_mutex, portMAX_DELAY);
    std::string status = station_status;
    xSemaphoreGive(station_mutex);
    return status;
}

std::string stationAddress()
{
    xSemaphoreTake(station_mutex, portMAX_DELAY);
    std::string address = station_address;
    xSemaphoreGive(station_mutex);
    return address;
}
