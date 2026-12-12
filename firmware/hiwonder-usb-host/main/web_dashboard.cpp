#include "web_dashboard.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "esp_http_server.h"
#include "esp_log.h"
#include "network_control.h"
#include "servo_updater.h"

namespace {

ChicaControllerCore* control;
SemaphoreHandle_t control_mutex;
const char* Tag = "spooder_web";

const char DashboardHtml[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Spooder Status</title><style>
:root{color-scheme:dark;font-family:system-ui,sans-serif}body{margin:0;background:#111827;color:#e5e7eb}.wrap{max-width:960px;margin:auto;padding:16px}h1{margin:0;color:#22d3ee}.sub{color:#9ca3af}.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(180px,1fr));gap:12px;margin-top:16px}.card{background:#1f2937;border:1px solid #374151;border-radius:12px;padding:14px}.label{font-size:.8rem;color:#9ca3af;text-transform:uppercase}.value{font-size:1.7rem;font-weight:700}.ok{color:#4ade80}.bad{color:#f87171}.warn{color:#facc15}.legs{display:grid;grid-template-columns:repeat(2,1fr);gap:10px}.leg{border-radius:10px;padding:12px;background:#111827;border:2px solid #374151}.leg.hit{background:#7f1d1d;border-color:#ef4444}.raw{font-family:ui-monospace,monospace;color:#93c5fd}button{font-size:1rem;padding:12px;border:0;border-radius:10px;font-weight:700}#safe{background:#facc15;color:#111827;width:100%}.foot{margin-top:16px;color:#9ca3af;font-size:.85rem}</style></head>
<body><main class="wrap"><h1>Spooder</h1><div class="sub">Live Hiwonder / Servo 2040 status</div>
<section class="grid"><div class="card"><div class="label">Servo 2040</div><div id="servo" class="value">...</div></div><div class="card"><div class="label">Torque</div><div id="torque" class="value">...</div></div><div class="card"><div class="label">Motion</div><div id="motion" class="value">...</div></div><div class="card"><div class="label">Fault</div><div id="fault" class="value">...</div></div><div class="card"><div class="label">Voltage</div><div id="voltage" class="value">...</div></div><div class="card"><div class="label">Current</div><div id="current" class="value">...</div></div></section>
<h2>Foot endstops</h2><section id="legs" class="legs"></section><section class="card" style="margin-top:16px"><div class="label">Controller message</div><div id="message">...</div></section><button id="safe">SAFE OFF</button><button id="pwm" style="width:100%;margin-top:8px;background:#2563eb;color:white">PWM-ONLY DIAGNOSTIC</button><section class="card" style="margin-top:16px"><div class="label">Join Wi-Fi access point</div><select id="networks"><option value="">Scan for networks</option></select><button id="scan" style="background:#374151;color:white">SCAN</button><input id="staSsid" maxlength="32" placeholder="SSID"><input id="staPassword" type="password" maxlength="63" placeholder="Password"><button id="join" style="background:#2563eb;color:white">CONNECT</button><div id="station">Not configured</div></section><section class="card" style="margin-top:16px"><div class="label">Servo 2040 firmware update</div><input id="uf2" type="file" accept=".uf2"><label style="display:block;margin:10px 0"><input id="poweroff" type="checkbox"> I confirm external servo power is disconnected</label><button id="flash" style="background:#dc2626;color:white">UPLOAD & FLASH</button><div id="update">No UF2 uploaded</div></section><div class="foot">Raw threshold: contact when raw &gt; 512. Updates every 250 ms. Firmware updates require bench mode, torque off, motion stopped, and external servo power disconnected.</div></main>
<script>const names=['L1','L2','L3','R1','R2','R3'];const legs=document.getElementById('legs');names.forEach((n,i)=>legs.insertAdjacentHTML('beforeend',`<div class="leg" id="leg${i}"><b>${n}</b><div id="state${i}">...</div><div class="raw" id="raw${i}">raw ...</div></div>`));
function val(id,text,cls){const e=document.getElementById(id);e.textContent=text;e.className='value '+cls}async function refresh(){try{const r=await fetch('/api/status',{cache:'no-store'});const s=await r.json();val('servo',s.servo?'CONNECTED':'WAITING',s.servo?'ok':'bad');val('torque',s.torque?'ON':'OFF',s.torque?'warn':'ok');val('motion',s.walking?'WALKING':'STOPPED',s.walking?'warn':'ok');val('fault',s.fault?'YES':'NO',s.fault?'bad':'ok');val('voltage',s.voltage.toFixed(2)+' V',s.voltage>=6?'ok':'warn');val('current',s.current.toFixed(2)+' A',s.current<8?'ok':'bad');s.legs.forEach((l,i)=>{document.getElementById('leg'+i).className='leg '+(l.contact?'hit':'');document.getElementById('state'+i).textContent=l.contact?'CONTACT':'OPEN';document.getElementById('raw'+i).textContent='raw '+l.raw+' / '+l.normalized.toFixed(3)});document.getElementById('message').textContent=s.message}catch(e){val('servo','OFFLINE','bad')}}async function updateStatus(){try{const r=await fetch('/api/servo-update-status',{cache:'no-store'});const s=await r.json();document.getElementById('update').textContent=s.message}catch(e){document.getElementById('update').textContent='Updater status unavailable'}}async function stationStatus(){try{const r=await fetch('/api/wifi-status',{cache:'no-store'});document.getElementById('station').textContent=await r.text()}catch(e){document.getElementById('station').textContent='Status unavailable'}}setInterval(refresh,250);setInterval(updateStatus,500);setInterval(stationStatus,1000);refresh();updateStatus();stationStatus();document.getElementById('scan').onclick=async()=>{const e=document.getElementById('networks');e.innerHTML='<option value="">Scanning...</option>';try{const r=await fetch('/api/wifi-scan',{method:'POST'});const a=await r.json();e.innerHTML='<option value="">Select network</option>';a.forEach(n=>{const o=document.createElement('option');o.value=n.ssid;o.textContent=n.ssid+' ('+n.rssi+' dBm)'+(n.secured?' 🔒':'');e.appendChild(o)})}catch(x){e.innerHTML='<option value="">Scan failed</option>'}};document.getElementById('networks').onchange=e=>{document.getElementById('staSsid').value=e.target.value};document.getElementById('join').onclick=async()=>{const s=document.getElementById('staSsid').value;const p=document.getElementById('staPassword').value;const r=await fetch('/api/wifi-connect',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'ssid='+encodeURIComponent(s)+'&password='+encodeURIComponent(p)});document.getElementById('station').textContent=await r.text()};document.getElementById('safe').onclick=async()=>{await fetch('/api/safe-off',{method:'POST'});refresh()};document.getElementById('pwm').onclick=async()=>{await fetch('/api/pwm-test',{method:'POST'});refresh()};document.getElementById('flash').onclick=async()=>{const f=document.getElementById('uf2').files[0];if(!f){alert('Choose a UF2 file');return}if(!document.getElementById('poweroff').checked){alert('Disconnect external servo power and confirm it first');return}document.getElementById('update').textContent='Uploading...';const r=await fetch('/api/servo-uf2',{method:'POST',headers:{'Content-Type':'application/octet-stream'},body:f});document.getElementById('update').textContent=await r.text();if(r.ok){const b=await fetch('/api/servo-flash',{method:'POST',headers:{'X-Servo-Power-Off':'confirmed'}});document.getElementById('update').textContent=await b.text()}};</script></body></html>)HTML";

esp_err_t rootHandler(httpd_req_t* request)
{
    httpd_resp_set_type(request, "text/html");
    return httpd_resp_send(request, DashboardHtml, HTTPD_RESP_USE_STRLEN);
}

esp_err_t statusHandler(httpd_req_t* request)
{
    ChicaStatus status;
    xSemaphoreTake(control_mutex, portMAX_DELAY);
    status = control->status();
    xSemaphoreGive(control_mutex);
    char json[1024];
    int written = std::snprintf(json, sizeof(json),
        "{\"servo\":%s,\"torque\":%s,\"walking\":%s,\"fault\":%s,\"voltage\":%.4f,\"current\":%.4f,\"message\":\"%s\",\"legs\":[",
        status.servo_connected ? "true" : "false", status.relay ? "true" : "false",
        status.walking ? "true" : "false", status.fault ? "true" : "false",
        status.voltage, status.current, status.message.c_str());
    for (int leg = 0; leg < 6 && written > 0 && written < static_cast<int>(sizeof(json)); leg++) {
        written += std::snprintf(json + written, sizeof(json) - written,
            "%s{\"raw\":%u,\"normalized\":%.4f,\"contact\":%s}", leg ? "," : "",
            status.touch_raw[leg], status.touches[leg], status.touches[leg] > 0.5 ? "true" : "false");
    }
    if (written > 0 && written < static_cast<int>(sizeof(json) - 3)) {
        std::snprintf(json + written, sizeof(json) - written, "]}");
    }
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, json);
}

esp_err_t safeOffHandler(httpd_req_t* request)
{
    xSemaphoreTake(control_mutex, portMAX_DELAY);
    control->requestWalkStop();
    control->setRelay(false);
    xSemaphoreGive(control_mutex);
    return httpd_resp_sendstr(request, "ok");
}

esp_err_t pwmTestHandler(httpd_req_t* request)
{
    xSemaphoreTake(control_mutex, portMAX_DELAY);
    bool accepted = control->applyCommand("pwmtest");
    xSemaphoreGive(control_mutex);
    return httpd_resp_sendstr(request, accepted ? "ok" : "rejected");
}

esp_err_t uf2UploadHandler(httpd_req_t* request)
{
    if (request->content_len <= 0 || request->content_len > 2 * 1024 * 1024) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid UF2 size");
    }
    uint8_t buffer[1024];
    size_t remaining = request->content_len;
    bool first = true;
    std::string error;
    while (remaining > 0) {
        size_t wanted = remaining < sizeof(buffer) ? remaining : sizeof(buffer);
        int received = httpd_req_recv(request, reinterpret_cast<char*>(buffer), wanted);
        if (received == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (received <= 0) {
            abortServoUf2Upload("UF2 upload interrupted");
            return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Upload interrupted");
        }
        remaining -= received;
        if (!storeServoUf2Chunk(buffer, received, first, remaining == 0, error)) {
            return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, error.c_str());
        }
        first = false;
    }
    return httpd_resp_sendstr(request, "UF2 validated");
}

esp_err_t servoFlashHandler(httpd_req_t* request)
{
    char confirmation[16]{};
    if (httpd_req_get_hdr_value_str(request, "X-Servo-Power-Off", confirmation, sizeof(confirmation)) != ESP_OK ||
        std::strcmp(confirmation, "confirmed") != 0) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "External servo power must be disconnected and confirmed");
    }
    std::string error;
    xSemaphoreTake(control_mutex, portMAX_DELAY);
    bool safe = control->beginFirmwareMaintenance(error);
    xSemaphoreGive(control_mutex);
    if (!safe) {
        httpd_resp_set_status(request, "409 Conflict");
        return httpd_resp_sendstr(request, error.c_str());
    }
    if (!requestServoBootsel(error)) {
        xSemaphoreTake(control_mutex, portMAX_DELAY);
        control->endFirmwareMaintenance();
        xSemaphoreGive(control_mutex);
        httpd_resp_set_status(request, "503 Service Unavailable");
        return httpd_resp_sendstr(request, error.c_str());
    }
    return httpd_resp_sendstr(request, "BOOTSEL requested; flashing will continue automatically");
}

int hexValue(char character)
{
    if (character >= '0' && character <= '9') return character - '0';
    if (character >= 'a' && character <= 'f') return character - 'a' + 10;
    if (character >= 'A' && character <= 'F') return character - 'A' + 10;
    return -1;
}

bool decodeFormValue(const std::string& form, const std::string& name, std::string& value)
{
    std::string prefix = name + "=";
    size_t start = form.find(prefix);
    if (start == std::string::npos) return false;
    start += prefix.size();
    size_t end = form.find('&', start);
    std::string encoded = form.substr(start, end == std::string::npos ? end : end - start);
    value.clear();
    for (size_t index = 0; index < encoded.size(); index++) {
        if (encoded[index] == '+') {
            value.push_back(' ');
        } else if (encoded[index] == '%' && index + 2 < encoded.size()) {
            int high = hexValue(encoded[index + 1]);
            int low = hexValue(encoded[index + 2]);
            if (high < 0 || low < 0) return false;
            value.push_back(static_cast<char>((high << 4) | low));
            index += 2;
        } else {
            value.push_back(encoded[index]);
        }
    }
    return true;
}

esp_err_t wifiScanHandler(httpd_req_t* request)
{
    std::vector<WifiNetwork> networks;
    std::string error;
    if (!scanStations(networks, error)) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, error.c_str());
    }
    std::string json = "[";
    for (size_t index = 0; index < networks.size(); index++) {
        if (index != 0) json.push_back(',');
        json += "{\"ssid\":\"";
        for (char character : networks[index].ssid) {
            if (character == '\\' || character == '\"') json.push_back('\\');
            if (static_cast<unsigned char>(character) >= 0x20) json.push_back(character);
        }
        json += "\",\"rssi\":" + std::to_string(networks[index].rssi) +
                ",\"secured\":" + (networks[index].secured ? "true" : "false") + "}";
    }
    json.push_back(']');
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, json.c_str(), json.size());
}

esp_err_t wifiConnectHandler(httpd_req_t* request)
{
    if (request->content_len <= 0 || request->content_len > 256) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid Wi-Fi configuration");
    }
    std::string form(request->content_len, '\0');
    int received = httpd_req_recv(request, form.data(), form.size());
    if (received != static_cast<int>(form.size())) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Incomplete Wi-Fi configuration");
    }
    std::string ssid;
    std::string password;
    std::string error;
    if (!decodeFormValue(form, "ssid", ssid) || !decodeFormValue(form, "password", password) ||
        !configureStation(ssid, password, error)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, error.empty() ? "Invalid Wi-Fi configuration" : error.c_str());
    }
    return httpd_resp_sendstr(request, "Connecting; Spooder access point remains available");
}

esp_err_t wifiStatusHandler(httpd_req_t* request)
{
    std::string status = stationStatus();
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, status.c_str(), status.size());
}

esp_err_t servoUpdateStatusHandler(httpd_req_t* request)
{
    std::string status = servoUpdaterStatus();
    std::string json = "{\"message\":\"";
    for (char character : status) {
        if (character == '\\' || character == '\"') json.push_back('\\');
        if (static_cast<unsigned char>(character) >= 0x20) json.push_back(character);
    }
    json += "\"}";
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, json.c_str(), json.size());
}

} // namespace

void startWebDashboard(ChicaControllerCore* controller, SemaphoreHandle_t controller_mutex)
{
    control = controller;
    control_mutex = controller_mutex;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 80;
    config.max_uri_handlers = 10;
    httpd_handle_t server = nullptr;
    ESP_ERROR_CHECK(httpd_start(&server, &config));
    const httpd_uri_t root{.uri = "/", .method = HTTP_GET, .handler = rootHandler, .user_ctx = nullptr};
    const httpd_uri_t status{.uri = "/api/status", .method = HTTP_GET, .handler = statusHandler, .user_ctx = nullptr};
    const httpd_uri_t safe{.uri = "/api/safe-off", .method = HTTP_POST, .handler = safeOffHandler, .user_ctx = nullptr};
    const httpd_uri_t pwm{.uri = "/api/pwm-test", .method = HTTP_POST, .handler = pwmTestHandler, .user_ctx = nullptr};
    const httpd_uri_t uf2{.uri = "/api/servo-uf2", .method = HTTP_POST, .handler = uf2UploadHandler, .user_ctx = nullptr};
    const httpd_uri_t flash{.uri = "/api/servo-flash", .method = HTTP_POST, .handler = servoFlashHandler, .user_ctx = nullptr};
    const httpd_uri_t update_status{.uri = "/api/servo-update-status", .method = HTTP_GET, .handler = servoUpdateStatusHandler, .user_ctx = nullptr};
    const httpd_uri_t wifi_scan{.uri = "/api/wifi-scan", .method = HTTP_POST, .handler = wifiScanHandler, .user_ctx = nullptr};
    const httpd_uri_t wifi_connect{.uri = "/api/wifi-connect", .method = HTTP_POST, .handler = wifiConnectHandler, .user_ctx = nullptr};
    const httpd_uri_t wifi_status{.uri = "/api/wifi-status", .method = HTTP_GET, .handler = wifiStatusHandler, .user_ctx = nullptr};
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &root));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &status));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &safe));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &pwm));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &uf2));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &flash));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &update_status));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &wifi_scan));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &wifi_connect));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &wifi_status));
    ESP_LOGI(Tag, "Dashboard ready at http://192.168.4.1/");
}
