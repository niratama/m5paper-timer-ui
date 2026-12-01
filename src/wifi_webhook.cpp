#include "wifi_webhook.h"

#include <WiFi.h>
#include <WiFiClient.h>

#if __has_include("secrets.h")
#include "secrets.h"
#else
#warning "include/secrets.h not found. Using include/secrets.h.example placeholder credentials."
#include "secrets.h.example"
#endif

namespace WifiWebhook {

namespace {
uint32_t g_wifiStartMs = 0;
bool g_usedFastParams  = false;

bool hasCustomBssid() {
    for (size_t i = 0; i < 6; ++i) {
        if (WIFI_BSSID[i] != 0) {
            return true;
        }
    }
    return false;
}

void logConnectedApDetails() {
#if APP_DEBUG_SERIAL
    const int32_t ch   = WiFi.channel();
    const uint8_t* bss = WiFi.BSSID();
    DBG_PRINTF("AP Info: IP=%s, GW=%s, Subnet=%s, RSSI=%d dBm",
               WiFi.localIP().toString().c_str(),
               WiFi.gatewayIP().toString().c_str(),
               WiFi.subnetMask().toString().c_str(),
               WiFi.RSSI());
    if (bss != nullptr && ch > 0) {
        Serial.println("--- Copy to include/secrets.h for fastest Wi-Fi ---");
        Serial.printf("constexpr uint8_t WIFI_CHANNEL = %ld;\n", static_cast<long>(ch));
        Serial.printf("constexpr uint8_t WIFI_BSSID[6] = {0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X};\n",
                      bss[0], bss[1], bss[2], bss[3], bss[4], bss[5]);
        Serial.println("---------------------------------------------------");
    }
#endif
}
}  // namespace

void startWifiFastAsync() {
    g_wifiStartMs    = millis();
    g_usedFastParams = false;

    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    WiFi.mode(WIFI_STA);

    if (WIFI_USE_STATIC_IP) {
        WiFi.config(WIFI_LOCAL_IP, WIFI_GATEWAY, WIFI_SUBNET, WIFI_DNS);
    }

    const bool useBssid = hasCustomBssid();
    if (WIFI_CHANNEL > 0 && useBssid) {
        g_usedFastParams = true;
        DBG_PRINTF("Wi-Fi fast connect: ch=%u with BSSID", WIFI_CHANNEL);
        WiFi.begin(WIFI_SSID, WIFI_PASSWORD, WIFI_CHANNEL, WIFI_BSSID);
    } else if (WIFI_CHANNEL > 0) {
        g_usedFastParams = true;
        DBG_PRINTF("Wi-Fi fast connect: ch=%u", WIFI_CHANNEL);
        WiFi.begin(WIFI_SSID, WIFI_PASSWORD, WIFI_CHANNEL);
    } else {
        DBG_PRINTF("Wi-Fi connect: auto channel scan");
        WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    }
}

bool waitForWifiConnected() {
    if (WiFi.status() == WL_CONNECTED) {
        DBG_PRINTF("Wi-Fi already connected (IP: %s)", WiFi.localIP().toString().c_str());
        logConnectedApDetails();
        return true;
    }

    const uint32_t primaryTimeout =
        g_usedFastParams ? WIFI_FAST_TIMEOUT_MS : WIFI_FALLBACK_TIMEOUT_MS;

    while (WiFi.status() != WL_CONNECTED && (millis() - g_wifiStartMs) < primaryTimeout) {
        delay(10);
    }

    if (WiFi.status() == WL_CONNECTED) {
        DBG_PRINTF("Wi-Fi connected in %lu ms (IP: %s)",
                   millis() - g_wifiStartMs,
                   WiFi.localIP().toString().c_str());
        logConnectedApDetails();
        return true;
    }

    // Fallback to normal scan if static channel/BSSID changed on the router
    if (g_usedFastParams) {
        DBG_PRINTF("Wi-Fi fast params timed out; falling back to auto scan...");
        WiFi.disconnect(false, false);
        WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

        const uint32_t fallbackStart = millis();
        while (WiFi.status() != WL_CONNECTED &&
               (millis() - fallbackStart) < WIFI_FALLBACK_TIMEOUT_MS) {
            delay(15);
        }

        if (WiFi.status() == WL_CONNECTED) {
            DBG_PRINTF("Wi-Fi fallback connected (IP: %s)", WiFi.localIP().toString().c_str());
            logConnectedApDetails();
            return true;
        }
    }

    DBG_PRINTF("Wi-Fi connection failed (status=%d)", static_cast<int>(WiFi.status()));
    return false;
}

bool sendTimerWebhook(const TimerPreset& preset) {
    char payload[128];
    const int payloadLen = snprintf(
        payload,
        sizeof(payload),
        "{\"seconds\":%u,\"duration_text\":\"%s\"}",
        preset.seconds,
        preset.duration_text);
    if (payloadLen <= 0 || payloadLen >= static_cast<int>(sizeof(payload))) {
        return false;
    }

    char request[384];
    const int reqLen = snprintf(
        request,
        sizeof(request),
        "POST /api/webhook/%s HTTP/1.1\r\n"
        "Host: %s:%u\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: %d\r\n"
        "Connection: close\r\n"
        "\r\n"
        "%s",
        HA_WEBHOOK_ID,
        HA_HOST,
        HA_PORT,
        payloadLen,
        payload);
    if (reqLen <= 0 || reqLen >= static_cast<int>(sizeof(request))) {
        return false;
    }

    DBG_PRINTF("POST http://%s:%u/api/webhook/%s -> %s", HA_HOST, HA_PORT, HA_WEBHOOK_ID, payload);

    WiFiClient client;
    client.setTimeout(HTTP_READ_TIMEOUT_MS);
    if (!client.connect(HA_HOST, HA_PORT, HTTP_CONNECT_TIMEOUT_MS)) {
        DBG_PRINTF("TCP connect to %s:%u failed", HA_HOST, HA_PORT);
        return false;
    }

    const size_t written = client.write(reinterpret_cast<const uint8_t*>(request), reqLen);
    if (written != static_cast<size_t>(reqLen)) {
        DBG_PRINTF("TCP write incomplete (%u / %d)", static_cast<unsigned>(written), reqLen);
        client.stop();
        return false;
    }

    // Parse first HTTP status line (e.g., "HTTP/1.1 200 OK") and close immediately
    char statusLine[64]      = {0};
    const uint32_t readStart = millis();
    size_t pos               = 0;
    while ((millis() - readStart) < HTTP_READ_TIMEOUT_MS && pos < sizeof(statusLine) - 1) {
        if (client.available()) {
            const int c = client.read();
            if (c < 0 || c == '\n') {
                break;
            }
            if (c != '\r') {
                statusLine[pos++] = static_cast<char>(c);
            }
        } else if (!client.connected()) {
            break;
        } else {
            delay(2);
        }
    }
    client.stop();

    int httpCode = 0;
    if (strncmp(statusLine, "HTTP/", 5) == 0) {
        const char* space = strchr(statusLine, ' ');
        if (space != nullptr) {
            httpCode = atoi(space + 1);
        }
    }

    DBG_PRINTF("Webhook HTTP status: %d (%s)", httpCode, statusLine);
    return (httpCode >= 200 && httpCode < 300);
}

void stopWifi() {
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
}

}  // namespace WifiWebhook
