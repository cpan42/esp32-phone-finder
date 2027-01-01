#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <WiFi.h>
#include <atomic>
#include <new>
#include <esp_wifi.h>

// Both the USB wizard and the setup page use the same scan and connection attempt.
class WifiSetup {
    struct Network {
        char ssid[33];
        char pass[64];
    };
    struct AccessPoint {
        String ssid;
        int rssi;
        bool open;
    };
    enum Phase { Boot, Scanning, Ready, Joining, Connected, Failed };
    Phase phase = Boot;
    Network candidate = {};
    AccessPoint networks[24];
    int count = 0;
    uint32_t started = 0, apGraceStarted = 0;
    bool hotspot = false, recover = false;
    String apName, error;
    std::atomic<uint8_t> reason{0};
    Preferences &prefs;

    std::atomic<bool> scanDone{false};
    esp_err_t scanResult = ESP_OK;
    unsigned scanAttempts = 0;

    // A blocking IDF scan in a separate task keeps USB/HTTP responsive and
    // preserves the driver's error code. Only the task touches the list until
    // the loop observes scanDone.
    esp_err_t readNetworks() {
        esp_err_t result = esp_wifi_scan_start(nullptr, true);
        if (result != ESP_OK) return result;
        uint16_t n = 24;
        wifi_ap_record_t *records = new (std::nothrow) wifi_ap_record_t[n];
        if (!records) {
            esp_wifi_clear_ap_list();
            return ESP_ERR_NO_MEM;
        }
        result = esp_wifi_scan_get_ap_records(&n, records);
        if (result != ESP_OK) esp_wifi_clear_ap_list();
        for (int i = 0; result == ESP_OK && i < n; ++i) {
            String name(reinterpret_cast<const char *>(records[i].ssid));
            if (!name.length()) continue;
            bool duplicate = false;
            for (int j = 0; j < count; ++j)
                if (networks[j].ssid == name) duplicate = true;
            if (!duplicate)
                networks[count++] = {name, records[i].rssi, records[i].authmode == WIFI_AUTH_OPEN};
        }
        delete[] records;
        return result;
    }

    void scan() {
        error = "";
        count = 0;
        phase = Scanning;
        scanAttempts = 0;
        scanDone = false;
        auto task = [](void *context) {
            auto &self = *static_cast<WifiSetup *>(context);
            do {
                // A previous saved-network connection may still be shutting down.
                vTaskDelay(pdMS_TO_TICKS(self.scanAttempts ? 1200 : 500));
                ++self.scanAttempts;
                self.scanResult = self.readNetworks();
                if (self.scanResult == ESP_ERR_WIFI_STATE) esp_wifi_disconnect();
            } while (self.scanResult != ESP_OK && self.scanAttempts < 3);
            self.scanDone = true;
            vTaskDelete(nullptr);
        };
        if (xTaskCreate(task, "wifi-scan", 4096, this, 1, nullptr) != pdPASS) {
            phase = Ready;
            error = "没有足够内存启动扫描，请手动输入网络名称。";
        }
    }

    void portal(bool automatic) {
        WiFi.setAutoReconnect(false);
        WiFi.disconnect();
        WiFi.mode(WIFI_AP_STA);
        hotspot = WiFi.softAP(apName.c_str(), prefs.getString("admin").c_str());
        if (hotspot) Serial.printf("Join %s and open http://192.168.4.1/\n", apName.c_str());
        else Serial.println("AP failed. Use USB setup.");
        recover = automatic;
        started = millis();
        scan();
    }

    bool hasIP() const {
        return WiFi.isConnected() && uint32_t(WiFi.localIP()) != 0;
    }

    void success() {
        phase = Connected;
        apGraceStarted = started = millis();
        candidate = {};
        error = "";
        WiFi.setAutoReconnect(true);
        Serial.printf("Wi-Fi connected: http://%s/\n", WiFi.localIP().toString().c_str());
    }

    void fail(const char *message) {
        Serial.printf("Wi-Fi setup failed (reason %u)\n", unsigned(reason.load()));
        WiFi.disconnect();
        candidate = {};
        phase = Failed;
        error = message;
        started = millis();
    }

    void join() {
        phase = Joining;
        started = millis();
        error = "";
        reason = 0;
        WiFi.begin(candidate.ssid, candidate.pass);
    }

public:
    explicit WifiSetup(Preferences &storage) : prefs(storage) {}
    bool onlineMode() const { return phase == Connected; }
    bool waiting() const { return phase == Boot || phase == Joining; }
    bool setupPage(IPAddress local) const {
        return !onlineMode() || (hotspot && local == WiFi.softAPIP());
    }
    void begin(bool force) {
        apName = "Finder-" + String(uint32_t(ESP.getEfuseMac() >> 32), HEX);
        WiFi.onEvent([this](WiFiEvent_t, WiFiEventInfo_t info) {
            reason = info.wifi_sta_disconnected.reason;
        }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
        if (force || prefs.getBytesLength("wifi") != sizeof(Network) ||
            prefs.getBytes("wifi", &candidate, sizeof(candidate)) != sizeof(candidate)) {
            portal(false);
            return;
        }
        WiFi.setAutoReconnect(true);
        started = millis();
        WiFi.begin(candidate.ssid, candidate.pass);
    }

    void tick() {
        const uint32_t elapsed = millis() - started;
        if (phase == Boot) {
            if (hasIP()) success();
            else if (elapsed >= 25000) {
                Serial.printf("Saved Wi-Fi unavailable (reason %u). Starting setup.\n", unsigned(reason.load()));
                portal(true);
            }
        } else if (phase == Scanning) {
            if (!scanDone.load()) return;
            phase = Ready;
            if (scanResult != ESP_OK) {
                error = String("扫描失败（") + esp_err_to_name(scanResult) +
                        "），请手动输入网络名称。";
            }
        } else if (phase == Joining) {
            if (hasIP() && WiFi.SSID() == candidate.ssid) {
                if (prefs.putBytes("wifi", &candidate, sizeof(candidate)) != sizeof(candidate))
                    return fail("无法保存网络，请重新尝试。");
                success();
            } else if (elapsed >= 20000) {
                switch (reason.load()) {
                    case WIFI_REASON_NO_AP_FOUND:
                        return fail("没有找到这个网络。请确认路由器开启了 2.4 GHz，并将主机靠近路由器。");
                    case WIFI_REASON_AUTH_FAIL:
                    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
                    case WIFI_REASON_HANDSHAKE_TIMEOUT:
                        return fail("Wi-Fi 认证未通过，请核对密码和路由器加密设置。");
                    default:
                        return fail("未能获取局域网 IP。请检查信号、密码和路由器的 DHCP 设置。");
                }
            }
        } else if (phase == Connected) {
            if (hotspot && millis() - apGraceStarted >= 60000) {
                WiFi.enableAP(false);
                hotspot = false;
            }
            if (!hasIP() && elapsed >= 15000) {
                WiFi.reconnect();
                started = millis();
            }
        } else if (recover && elapsed >= 60000 && !WiFi.softAPgetStationNum()) {
            // Keep recovering unattended after a router outage.
            if (prefs.getBytes("wifi", &candidate, sizeof(candidate)) == sizeof(candidate)) join();
        }
    }

    // An empty response means the command was accepted. Never serialize passwords.
    String request(const String &op, const String &ssid = "", const String &pass = "") {
        if (op == "setup") {
            if ((phase == Boot || phase == Connected) && !hasIP()) portal(false);
            recover = false;
            return "";
        }
        if (phase == Connected || phase == Boot) return "主机不在配网模式";
        if (phase == Joining || phase == Scanning) return "请等待当前操作完成";
        recover = false;
        if (op == "scan") {
            scan();
            return "";
        }
        if (op != "wifi") return "未知操作";
        if (!ssid.length() || ssid.length() > 32 || pass.length() > 63 ||
            (pass.length() && pass.length() < 8)) return "请检查网络名称和密码长度";
        candidate = {};
        ssid.toCharArray(candidate.ssid, sizeof(candidate.ssid));
        pass.toCharArray(candidate.pass, sizeof(candidate.pass));
        join();
        return "";
    }

    void describe(JsonDocument &doc) const {
        const bool ok = onlineMode() && hasIP();
        doc["phase"] = ok ? "connected" : phase == Scanning ? "scanning" :
                       waiting() || onlineMode() ? "joining" : phase == Failed ? "failed" : "ready";
        doc["error"] = error;
        doc["ap"] = apName;
        if (ok) {
            doc["address"] = WiFi.localIP().toString();
            doc["target"] = WiFi.SSID();
        } else if (waiting()) {
            doc["target"] = candidate.ssid;
        } else if (phase != Scanning) {
            doc["scanAttempts"] = scanAttempts;
            auto list = doc.createNestedArray("networks");
            for (int i = 0; i < count; ++i) {
                auto entry = list.createNestedObject();
                entry["ssid"] = networks[i].ssid;
                entry["rssi"] = networks[i].rssi;
                entry["open"] = networks[i].open;
            }
        }
    }

    void serialInput() {
        static char line[768];
        static size_t size = 0;
        while (Serial.available()) {
            char c = Serial.read();
            if (c != '\n') {
                if (size < sizeof(line) - 1) line[size++] = c;
                continue;
            }
            line[size] = 0;
            size = 0;
            if (strncmp(line, "FINDER ", 7)) continue;
            StaticJsonDocument<768> input;
            if (deserializeJson(input, line + 7)) continue;
            String op = input["op"] | "";
            String problem;
            if (op != "status") problem = request(op, input["ssid"] | "", input["pass"] | "");
            memset(line, 0, sizeof(line));
            DynamicJsonDocument reply(5120);
            describe(reply);
            if (problem.length()) reply["problem"] = problem;
            Serial.print("FINDER ");
            String out;
            serializeJson(reply, out);
            Serial.println(out);
        }
    }
};
