#include "wifi_out.h"

#include "config.h"
#include "log.h"

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace {

struct WifiMsg {
    char text[96];
};

QueueHandle_t g_queue = nullptr;
SemaphoreHandle_t g_status_mu = nullptr;
std::atomic<uint32_t> g_drops{0};
char g_status[48] = "down";
WiFiUDP g_udp;
WiFiServer g_server(NMEA_TCP_PORT);
WiFiClient g_clients[3];

constexpr size_t kApPassMin = 8;

bool sta_configured() { return WIFI_STA_SSID[0] != '\0'; }

bool ap_configured() {
    return WIFI_AP_SSID[0] != '\0' && std::strlen(WIFI_AP_PASS) >= kApPassMin;
}

void set_status(const char* text) {
    if (g_status_mu != nullptr && xSemaphoreTake(g_status_mu, pdMS_TO_TICKS(20)) == pdTRUE) {
        std::strncpy(g_status, text, sizeof(g_status) - 1);
        g_status[sizeof(g_status) - 1] = '\0';
        xSemaphoreGive(g_status_mu);
        return;
    }
    std::strncpy(g_status, text, sizeof(g_status) - 1);
    g_status[sizeof(g_status) - 1] = '\0';
}

void format_ip(char* buf, size_t cap, const char* mode, IPAddress ip) {
    snprintf(buf, cap, "%s %u.%u.%u.%u", mode, ip[0], ip[1], ip[2], ip[3]);
}

void drop_queued() {
    WifiMsg msg;
    while (g_queue != nullptr && xQueueReceive(g_queue, &msg, 0) == pdTRUE) {
        g_drops.fetch_add(1, std::memory_order_relaxed);
    }
}

void accept_clients() {
    WiFiClient incoming = g_server.accept();
    if (!incoming) {
        return;
    }
    for (int i = 0; i < 3; i++) {
        if (!g_clients[i] || !g_clients[i].connected()) {
            g_clients[i] = incoming;
            return;
        }
    }
    incoming.stop();
}

void udp_send(const char* text) {
    IPAddress dest = (WiFi.getMode() == WIFI_AP) ? WiFi.softAPBroadcastIP() : WiFi.broadcastIP();
    g_udp.beginPacket(dest, NMEA_UDP_PORT);
    g_udp.write((const uint8_t*)text, std::strlen(text));
    g_udp.endPacket();
}

void tcp_send(const char* text) {
    for (int i = 0; i < 3; i++) {
        if (g_clients[i] && g_clients[i].connected()) {
            g_clients[i].print(text);
        } else if (g_clients[i]) {
            g_clients[i].stop();
        }
    }
}

void serve(bool sta_mode) {
    uint32_t started = millis();
    for (;;) {
        WifiMsg msg;
        if (xQueueReceive(g_queue, &msg, pdMS_TO_TICKS(50)) == pdTRUE) {
            udp_send(msg.text);
            tcp_send(msg.text);
        }
        accept_clients();
        if (sta_mode && WiFi.status() != WL_CONNECTED) {
            return;
        }
        if (!sta_mode && sta_configured() && (uint32_t)(millis() - started) > WIFI_AP_RETRY_MS) {
            return;
        }
    }
}

bool connect_sta() {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.begin(WIFI_STA_SSID, WIFI_STA_PASS);
    uint32_t started = millis();
    while (WiFi.status() != WL_CONNECTED && (uint32_t)(millis() - started) < WIFI_STA_TIMEOUT_MS) {
        drop_queued();
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    if (WiFi.status() != WL_CONNECTED) {
        WiFi.disconnect(true);
        logf("[wifi] STA failed");
        return false;
    }
    g_udp.begin(NMEA_UDP_PORT);
    g_server.begin();
    char status[48];
    format_ip(status, sizeof(status), "sta", WiFi.localIP());
    set_status(status);
    logf("[wifi] STA %s udp/tcp %d", status, NMEA_UDP_PORT);
    return true;
}

void start_ap() {
    WiFi.mode(WIFI_AP);
    WiFi.setSleep(false);
    bool up = WiFi.softAP(WIFI_AP_SSID, WIFI_AP_PASS);
    g_udp.begin(NMEA_UDP_PORT);
    g_server.begin();
    char status[48];
    format_ip(status, sizeof(status), "ap", WiFi.softAPIP());
    set_status(up ? status : "ap failed");
    logf("[wifi] AP %s udp/tcp %d", up ? status : "failed", NMEA_UDP_PORT);
}

void wifi_task(void* arg) {
    (void)arg;
    if (WIFI_AP_SSID[0] != '\0' && !ap_configured()) {
        logf("[wifi] AP disabled");
    }
    if (!sta_configured() && !ap_configured()) {
        set_status("idle");
        logf("[wifi] idle");
        vTaskDelay(portMAX_DELAY);
        return;
    }
    for (;;) {
        if (sta_configured() && connect_sta()) {
            serve(true);
            logf("[wifi] STA dropped");
        } else if (ap_configured()) {
            start_ap();
            serve(false);
        } else {
            set_status("down");
            logf("[wifi] STA failed");
            vTaskDelay(pdMS_TO_TICKS(WIFI_AP_RETRY_MS));
            continue;
        }
        for (int i = 0; i < 3; i++) {
            if (g_clients[i]) {
                g_clients[i].stop();
            }
        }
        g_udp.stop();
        WiFi.softAPdisconnect(true);
        WiFi.disconnect(true);
        set_status("down");
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

}  // namespace

void wifi_out_start() {
#if !NMEA_WIFI_ENABLE
    set_status("disabled");
    return;
#else
    if (g_queue != nullptr) {
        return;
    }
    g_status_mu = xSemaphoreCreateMutex();
    g_queue = xQueueCreate(16, sizeof(WifiMsg));
    xTaskCreatePinnedToCore(wifi_task, "wifi", 8192, nullptr, 2, nullptr, 0);
#endif
}

bool wifi_out_send(const char* sentence) {
#if !NMEA_WIFI_ENABLE
    (void)sentence;
    return false;
#else
    if (g_queue == nullptr || sentence == nullptr || sentence[0] == '\0') {
        return false;
    }
    WifiMsg msg;
    size_t n = std::strlen(sentence);
    bool has_nl = n > 0 && sentence[n - 1] == '\n';
    if (has_nl) {
        if (n >= sizeof(msg.text)) {
            g_drops.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        std::memcpy(msg.text, sentence, n + 1);
    } else {
        if (n + 2 >= sizeof(msg.text)) {
            g_drops.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        std::memcpy(msg.text, sentence, n);
        msg.text[n] = '\r';
        msg.text[n + 1] = '\n';
        msg.text[n + 2] = '\0';
    }
    if (xQueueSend(g_queue, &msg, 0) != pdTRUE) {
        g_drops.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    return true;
#endif
}

uint32_t wifi_out_drops() { return g_drops.load(std::memory_order_relaxed); }

void wifi_out_status(char* buf, unsigned cap) {
    if (buf == nullptr || cap == 0) {
        return;
    }
    buf[0] = '\0';
    if (g_status_mu != nullptr && xSemaphoreTake(g_status_mu, pdMS_TO_TICKS(20)) == pdTRUE) {
        std::strncpy(buf, g_status, cap - 1);
        buf[cap - 1] = '\0';
        xSemaphoreGive(g_status_mu);
        return;
    }
    std::strncpy(buf, g_status, cap - 1);
    buf[cap - 1] = '\0';
}
