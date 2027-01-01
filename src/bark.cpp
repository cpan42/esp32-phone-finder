#include "bark.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>

namespace bark {
struct Reply {
    char buffer[768];
    size_t used;
};
inline esp_err_t collect(esp_http_client_event_t *event) {
    if (event->event_id == HTTP_EVENT_ON_DATA && event->data_len > 0) {
        auto &reply = *static_cast<Reply *>(event->user_data);
        size_t n = event->data_len;
        if (n > sizeof(reply.buffer) - reply.used) n = sizeof(reply.buffer) - reply.used;
        memcpy(reply.buffer + reply.used, event->data, n);
        reply.used += n;
    }
    return ESP_OK;
}
// Keep the original Chinese alert title and body as two URL-encoded UTF-8 segments.
int send(const char *key) {
    char url[256];
    snprintf(url, sizeof(url), "https://api.day.app/%s/", key);
    strcat(url, "%E6%89%BE%E6%89%8B%E6%9C%BA/%E6%88%91%E5%9C%A8%E8%BF%99%E9%87%8C"
                "?level=critical&volume=10&call=1");
    Reply reply = {};
    esp_http_client_config_t cfg = {};
    cfg.url = url;
    cfg.timeout_ms = 5000;
    cfg.disable_auto_redirect = true;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.user_data = &reply;
    cfg.event_handler = collect;
    auto client = esp_http_client_init(&cfg);
    if (!client) return -1;
    const auto err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (err != ESP_OK) return -1;
    if (status != 200) return status > 0 ? status : -1;
    StaticJsonDocument<512> doc;
    if (deserializeJson(doc, reply.buffer, reply.used) || doc["code"] != 200) return -2;
    return 200;
}
}  // namespace bark
