#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <RCSwitch.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_timer.h>
#include "bark.h"
#include "finder.h"
#include "ui.generated.h"

namespace {
using namespace finder;
constexpr int rfPin = 32, buttonPin = 39, ledPin = 27;
Preferences prefs;
WebServer server(80);
Adafruit_NeoPixel led(1, ledPin, NEO_GRB + NEO_KHZ800);
RCSwitch radio;
Directory directory = {};
Receiver receiver;
String password, apName, notice;
bool provisioning = false;
uint32_t restartAt = 0, revision = 1;
uint32_t lastSignal = 0, lastFlash = 0;
bool heard = false;
uint32_t flashColor = 0;

struct Network {
    char ssid[33];
    char pass[64];
};
struct Job {
    int id;
    char key[81];
};
struct Result {
    int id;
    int code;
};
struct Activity {
    bool pending;
    int result;
    uint32_t when;
};
Activity activity[capacity] = {};
QueueHandle_t requests, results;

void flash(bool ok) {
    lastFlash = millis();
    flashColor = ok ? led.Color(0, 24, 7) : led.Color(32, 0, 0);
}
void updateLed(uint32_t now) {
    uint32_t color = 0;
    if (now - lastFlash < 900 && flashColor) color = flashColor;
    else if (receiver.learning() >= 0) color = (now / 180 % 2) ? led.Color(0, 7, 30) : 0;
    else if (provisioning) color = led.Color(0, 5, 16);
    else if (!WiFi.isConnected()) color = (now / 500 % 2) ? led.Color(20, 5, 0) : 0;
    else color = led.Color(0, 2, 1);
    if (led.getPixelColor(0) != color) {
        led.setPixelColor(0, color);
        led.show();
    }
}

// Only the Arduino loop edits the directory. The TLS worker receives a copy.
void worker(void *) {
    Job job;
    for (;;) {
        if (xQueueReceive(requests, &job, portMAX_DELAY) != pdTRUE) continue;
        Result r{job.id, WiFi.isConnected() ? bark::send(job.key) : -3};
        xQueueSend(results, &r, portMAX_DELAY);
    }
}
bool ring(int id) {
    auto &a = activity[id];
    if (a.pending || (a.result && millis() - a.when < quietMs)) return false;
    Job job{id, {}};
    strlcpy(job.key, directory.phones[id].key, sizeof(job.key));
    if (!WiFi.isConnected() || xQueueSend(requests, &job, 0) != pdTRUE) {
        a = {false, WiFi.isConnected() ? -4 : -3, millis()};
        flash(false);
        return false;
    }
    a.pending = true;
    return true;
}
bool save(int id, Phone phone) {
    Directory next = directory;
    next.phones[id] = phone;
    if (prefs.putBytes("phones", &next, sizeof(next)) != sizeof(next)) return false;
    directory = next;
    ++revision;
    return true;
}
void checkRadio() {
    if (receiver.expire(millis())) notice = "配对超时，请重试";
    if (!radio.available()) return;
    uint32_t code = radio.getReceivedValue();
    unsigned bits = radio.getReceivedBitlength(), proto = radio.getReceivedProtocol();
    radio.resetAvailable();
    const uint32_t now = millis();
    if (!heard || now - lastSignal > 500) Serial.printf("RF: %u bits, protocol %u\n", bits, proto);
    lastSignal = now;
    heard = true;
    Decision event = receiver.receive(directory, code, bits, proto, now);
    int id = event.index;
    switch (event.action) {
        case Action::Bind: {
            auto phone = directory.phones[id];
            phone.code = code;
            bool ok = save(id, phone);
            notice = ok ? String(phone.name) + " 已配对" : "配对保存失败";
            flash(ok);
            break;
        }
        case Action::Conflict:
            notice = "该按钮已绑定，请按另一个按钮";
            break;
        case Action::Ring:
            ring(id);
            break;
        default:
            if (receiver.learning() >= 0) notice = "信号格式不符，需要 24 位协议 1";
            break;
    }
}

bool authorized() {
    server.sendHeader("Cache-Control", "no-store");
    server.sendHeader("X-Frame-Options", "DENY");
    server.sendHeader("Referrer-Policy", "no-referrer");
    if (server.authenticate("admin", password.c_str())) return true;
    server.requestAuthentication();
    return false;
}
void message(int status, const String &text) {
    server.send(status, "text/plain; charset=utf-8", text);
}
void state() {
    if (!authorized()) return;
    DynamicJsonDocument doc(4096);
    const uint32_t now = millis();
    doc["setup"] = provisioning;
    doc["online"] = WiFi.isConnected();
    doc["ssid"] = provisioning ? apName : WiFi.SSID();
    doc["ip"] = (provisioning ? WiFi.softAPIP() : WiFi.localIP()).toString();
    doc["rssi"] = WiFi.isConnected() ? WiFi.RSSI() : 0;
    doc["uptime"] = esp_timer_get_time() / 1000000;
    doc["rf"] = heard ? int((now - lastSignal) / 1000) : -1;
    doc["learning"] = receiver.learning();
    doc["seconds"] = (receiver.remaining(now) + 999) / 1000;
    doc["notice"] = notice;
    doc["revision"] = revision;
    doc["limit"] = capacity;
    auto phones = doc.createNestedArray("phones");
    for (int i = 0; i < capacity && !provisioning; ++i) {
        const auto &p = directory.phones[i];
        if (!p.name[0]) continue;
        auto item = phones.createNestedObject();
        item["id"] = i;
        item["name"] = p.name;
        item["paired"] = p.code != 0;
        item["pending"] = activity[i].pending;
        item["result"] = activity[i].result;
        item["age"] = (now - activity[i].when) / 1000;
    }
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}
void change() {
    if (!authorized()) return;
    if (server.header("X-Finder") != "1") return message(403, "请通过管理页操作");
    const String op = server.arg("op");
    if (provisioning) {
        if (op != "wifi" || restartAt) return message(409, "仅支持配网");
        String ssid = server.arg("ssid"), pass = server.arg("pass");
        if (!ssid.length() || ssid.length() > 32 || pass.length() > 63 ||
            (pass.length() > 0 && pass.length() < 8)) return message(400, "请检查网络名称和密码长度");
        Network wifi = {};
        ssid.toCharArray(wifi.ssid, sizeof(wifi.ssid));
        pass.toCharArray(wifi.pass, sizeof(wifi.pass));
        if (prefs.putBytes("wifi", &wifi, sizeof(wifi)) != sizeof(wifi))
            return message(500, "保存失败");
        restartAt = millis() + 1500;
        return message(200, "网络已保存");
    }
    if (server.arg("revision") != String(revision)) return message(409, "配置已更新，请刷新后重试");
    if (op == "cancel") {
        receiver.cancel();
        notice = "";
        return message(200, "已取消配对");
    }
    if (receiver.learning() >= 0) return message(409, "请先结束配对");
    if (op == "add") {
        int id = directory.freeSlot();
        if (id < 0) return message(409, "手机数量已达上限");
        String name = server.arg("name"), key = server.arg("key");
        name.trim();
        key.trim();
        if (!name.length() || name.length() > 48 || !validKey(key.c_str()))
            return message(400, "请填写手机名称和 Bark Key，不含网址");
        for (const auto &p : directory.phones)
            if (p.name[0] && (name == p.name || key == p.key)) return message(409, "名称或 Key 已存在");
        Phone phone = {};
        name.toCharArray(phone.name, sizeof(phone.name));
        key.toCharArray(phone.key, sizeof(phone.key));
        if (!save(id, phone)) return message(500, "保存失败");
        notice = "";
        return message(200, "已添加手机");
    }
    String value = server.arg("id");
    int id = value.toInt();
    if (value != String(id) || id < 0 || id >= capacity || !directory.phones[id].name[0])
        return message(404, "手机不存在");
    if (activity[id].pending) return message(409, "请等待推送完成");
    if (op == "test") {
        if (!ring(id)) return message(409, "请检查网络，或稍后重试");
        return message(200, "正在请求 Bark");
    }
    if (op == "pair") {
        radio.resetAvailable();
        if (!receiver.begin(directory, id, millis())) return message(409, "请先解绑");
        notice = "";
        return message(200, "请按下要配对的按钮");
    }
    if (op != "delete" && op != "unbind") return message(400, "未知操作");
    Phone updated = directory.phones[id];
    updated.code = 0;
    if (op == "delete") updated = {};
    if (!save(id, updated)) return message(500, "保存失败");
    if (op == "delete") activity[id] = {};
    notice = "";
    return message(200, op == "delete" ? "已删除手机" : "已解除绑定");
}
void startAP() {
    provisioning = true;
    WiFi.mode(WIFI_AP);
    apName = "Finder-" + String(uint32_t(ESP.getEfuseMac() >> 32), HEX);
    if (!WiFi.softAP(apName.c_str(), password.c_str())) {
        Serial.println("AP failed");
        return;
    }
    Serial.printf("Join %s and open http://192.168.4.1/\n", apName.c_str());
}
}  // namespace

void setup() {
    Serial.begin(115200);
    pinMode(buttonPin, INPUT);
    led.begin();
    led.clear();
    led.show();
    if (!prefs.begin("finder", false)) abort();
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);  // Enable the radio before generating the initial password.
    password = prefs.getString("admin", "");
    if (password.length() == 0) {
        char secret[17];
        snprintf(secret, sizeof(secret), "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
        password = secret;
        if (!prefs.putString("admin", password)) abort();
    }
    Serial.printf("\nAdmin: admin   Device password: %s\n", password.c_str());
    if (prefs.getBytesLength("phones") == sizeof(directory))
        prefs.getBytes("phones", &directory, sizeof(directory));
    Network wifi = {};
    if (digitalRead(buttonPin) == LOW || prefs.getBytesLength("wifi") != sizeof(wifi) ||
        prefs.getBytes("wifi", &wifi, sizeof(wifi)) != sizeof(wifi)) {
        startAP();
    } else {
        WiFi.setHostname("phone-finder");
        WiFi.setAutoReconnect(true);
        WiFi.begin(wifi.ssid, wifi.pass);
        requests = xQueueCreate(capacity, sizeof(Job));
        results = xQueueCreate(capacity, sizeof(Result));
        if (!requests || !results || xTaskCreate(worker, "bark", 12288, nullptr, 1, nullptr) != pdPASS)
            abort();
        pinMode(rfPin, INPUT);
        radio.enableReceive(digitalPinToInterrupt(rfPin));
    }
    const char *headers[] = {"X-Finder"};
    server.collectHeaders(headers, 1);
    server.on("/", HTTP_GET, []() {
        if (authorized()) server.send_P(200, "text/html; charset=utf-8", UI);
    });
    server.on("/api/state", HTTP_GET, state);
    server.on("/api/change", HTTP_POST, change);
    server.begin();
}
void loop() {
    static bool connected = false;
    static uint32_t retry = 0;
    const uint32_t now = millis();
    if (!provisioning) {
        if (WiFi.isConnected() != connected) {
            connected = WiFi.isConnected();
            if (connected) {
                MDNS.begin("phone-finder");
                Serial.printf("http://phone-finder.local/ or http://%s/\n", WiFi.localIP().toString().c_str());
            } else MDNS.end();
        }
        if (!connected && now - retry > 15000) {
            WiFi.reconnect();
            retry = now;
        }
        Result r;
        while (xQueueReceive(results, &r, 0) == pdTRUE) {
            activity[r.id] = {false, r.code, now};
            flash(r.code == 200);
        }
        checkRadio();
    }
    updateLed(millis());
    server.handleClient();
    if (restartAt && int32_t(millis() - restartAt) >= 0) ESP.restart();
    delay(2);
}
