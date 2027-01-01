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
#include "wifi_setup.h"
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
String password, notice, pairedName;
WifiSetup wifi(prefs);
uint32_t revision = 1;
uint32_t lastSignal = 0, lastFlash = 0;
bool heard = false;
uint32_t flashColor = 0;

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
    else if (!wifi.onlineMode() && !wifi.waiting()) color = led.Color(0, 5, 16);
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
    if (receiver.expire(millis())) notice = "Pairing timed out. Try again.";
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
            notice = ok ? "Button paired" : "Could not save the pairing.";
            if (ok) pairedName = phone.name;
            flash(ok);
            break;
        }
        case Action::Conflict:
            notice = "This button is already paired. Press a different one.";
            break;
        case Action::Ring:
            ring(id);
            break;
        default:
            if (receiver.learning() >= 0) notice = "Unsupported signal. Use a 24-bit protocol 1 button.";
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
    const bool provisioning = wifi.setupPage(server.client().localIP());
    DynamicJsonDocument doc(6144);
    if (provisioning) wifi.describe(doc);
    const uint32_t now = millis();
    doc["setup"] = provisioning;
    doc["online"] = WiFi.isConnected();
    doc["ssid"] = provisioning ? WiFi.softAPSSID() : WiFi.SSID();
    doc["ip"] = (provisioning ? WiFi.softAPIP() : WiFi.localIP()).toString();
    doc["rssi"] = WiFi.isConnected() ? WiFi.RSSI() : 0;
    doc["uptime"] = esp_timer_get_time() / 1000000;
    doc["rf"] = heard ? int((now - lastSignal) / 1000) : -1;
    doc["learning"] = receiver.learning();
    doc["seconds"] = (receiver.remaining(now) + 999) / 1000;
    doc["notice"] = notice;
    if (!provisioning && notice == "Button paired") doc["pairedName"] = pairedName;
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
    if (server.header("X-Finder") != "1") return message(403, "Use the dashboard for this action.");
    const String op = server.arg("op");
    if (wifi.setupPage(server.client().localIP())) {
        if (op != "wifi" && op != "scan") return message(409, "Only Wi-Fi setup is available.");
        String problem = wifi.request(op, server.arg("ssid"), server.arg("pass"));
        if (problem.length()) return message(400, problem);
        return message(202, op == "wifi" ? "Connecting to Wi-Fi…" : "Scanning for networks…");
    }
    if (server.arg("revision") != String(revision)) return message(409, "Settings changed. Refresh and try again.");
    if (op == "cancel") {
        receiver.cancel();
        notice = "";
        return message(200, "Pairing canceled.");
    }
    if (receiver.learning() >= 0) return message(409, "Finish pairing first.");
    if (op == "add") {
        int id = directory.freeSlot();
        if (id < 0) return message(409, "Phone limit reached.");
        String name = server.arg("name"), key = server.arg("key");
        name.trim();
        key.trim();
        if (!name.length() || name.length() > 48 || !validKey(key.c_str()))
            return message(400, "Enter a phone name and Bark key without the URL.");
        for (const auto &p : directory.phones)
            if (p.name[0] && (name == p.name || key == p.key)) return message(409, "This name or key is already in use.");
        Phone phone = {};
        name.toCharArray(phone.name, sizeof(phone.name));
        key.toCharArray(phone.key, sizeof(phone.key));
        if (!save(id, phone)) return message(500, "Could not save changes.");
        notice = "";
        return message(200, "Phone added.");
    }
    String value = server.arg("id");
    int id = value.toInt();
    if (value != String(id) || id < 0 || id >= capacity || !directory.phones[id].name[0])
        return message(404, "Phone not found.");
    if (activity[id].pending) return message(409, "Wait for the current notification to finish.");
    if (op == "test") {
        if (!ring(id)) return message(409, "Check your network or try again later.");
        return message(200, "Sending to Bark…");
    }
    if (op == "pair") {
        radio.resetAvailable();
        if (!receiver.begin(directory, id, millis())) return message(409, "Unpair the current button first.");
        notice = "";
        return message(200, "Press the button you want to pair.");
    }
    if (op != "delete" && op != "unbind") return message(400, "Unknown action.");
    Phone updated = directory.phones[id];
    updated.code = 0;
    if (op == "delete") updated = {};
    if (!save(id, updated)) return message(500, "Could not save changes.");
    if (op == "delete") activity[id] = {};
    notice = "";
    return message(200, op == "delete" ? "Phone deleted." : "Button unpaired.");
}
void startServices() {
    requests = xQueueCreate(capacity, sizeof(Job));
    results = xQueueCreate(capacity, sizeof(Result));
    if (!requests || !results || xTaskCreate(worker, "bark", 12288, nullptr, 1, nullptr) != pdPASS)
        abort();
    pinMode(rfPin, INPUT);
    radio.enableReceive(digitalPinToInterrupt(rfPin));
}

}  // namespace

void setup() {
    Serial.setRxBufferSize(1024);
    Serial.begin(115200);
    pinMode(buttonPin, INPUT);
    led.begin();
    led.clear();
    led.show();
    if (!prefs.begin("finder", false)) abort();
    WiFi.persistent(false);
    WiFi.setHostname("phone-finder");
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
    wifi.begin(digitalRead(buttonPin) == LOW);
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
    wifi.tick();
    wifi.serialInput();
    const uint32_t now = millis();
    if (wifi.onlineMode()) {
        if (!requests) startServices();
        if (WiFi.isConnected() != connected) {
            connected = WiFi.isConnected();
            if (connected) {
                MDNS.begin("phone-finder");
                Serial.printf("http://phone-finder.local/ or http://%s/\n", WiFi.localIP().toString().c_str());
            } else MDNS.end();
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
    delay(2);
}
