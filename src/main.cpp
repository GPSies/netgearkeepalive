#include <Arduino.h>
#include <ESP32Ping.h>
#include <FastLED.h>
#include <WiFi.h>
#include <esp_wifi.h>

#include "secrets.h"

namespace {

constexpr uint8_t LED_PIN = 27;
constexpr uint8_t LED_COUNT = 1;
constexpr uint8_t LED_BRIGHTNESS = 24;

constexpr uint32_t CHECK_INTERVAL_MS = 60000;
constexpr uint32_t WIFI_RETRY_INTERVAL_MS = 10000;
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 20000;
constexpr uint8_t FAILURES_BEFORE_ALARM = 3;

const IPAddress PRIMARY_PING_TARGET(1, 1, 1, 1);
const IPAddress SECONDARY_PING_TARGET(8, 8, 8, 8);
const char* DNS_TEST_HOST = "example.com";

CRGB leds[LED_COUNT];

enum class Status {
  Starting,
  Connecting,
  Healthy,
  PendingFailure,
  WifiDown,
  RouterDown,
  InternetDown,
  DnsDown,
};

struct CheckResult {
  Status status;
  bool gatewayReachable;
  bool primaryPing;
  bool secondaryPing;
  bool tcpFallback;
  bool dnsWorks;
};

Status displayedStatus = Status::Starting;
Status lastFailure = Status::Healthy;
uint8_t consecutiveFailures = 0;
uint32_t lastCheckAt = 0;
uint32_t lastWifiAttemptAt = 0;
uint32_t connectionStartedAt = 0;
bool firstCheckPending = true;

void printUptime();

const char* authModeName(wifi_auth_mode_t mode) {
  switch (mode) {
    case WIFI_AUTH_OPEN:
      return "offen";
    case WIFI_AUTH_WEP:
      return "WEP";
    case WIFI_AUTH_WPA_PSK:
      return "WPA";
    case WIFI_AUTH_WPA2_PSK:
      return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:
      return "WPA/WPA2";
    case WIFI_AUTH_WPA2_ENTERPRISE:
      return "WPA2 Enterprise";
    case WIFI_AUTH_WPA3_PSK:
      return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:
      return "WPA2/WPA3";
    default:
      return "unbekannt";
  }
}

void findConfiguredWifi() {
  printUptime();
  Serial.printf("Suche das konfigurierte WLAN \"%s\" im 2,4-GHz-Band ...\n",
                WIFI_SSID);

  const int networkCount = WiFi.scanNetworks(false, true);
  bool found = false;

  for (int index = 0; index < networkCount; index++) {
    if (WiFi.SSID(index) == WIFI_SSID) {
      found = true;
      printUptime();
      Serial.printf("WLAN gefunden: Kanal=%d, Signal=%ddBm, Sicherheit=%s\n",
                    WiFi.channel(index), WiFi.RSSI(index),
                    authModeName(WiFi.encryptionType(index)));
      break;
    }
  }

  if (!found) {
    printUptime();
    Serial.println(
        "WLAN nicht gefunden. Der Atom Lite unterstuetzt nur 2,4 GHz.");
  }

  WiFi.scanDelete();
}

void setLed(const CRGB& color) {
  leds[0] = color;
  FastLED.show();
}

void showStatus(Status status) {
  displayedStatus = status;

  switch (status) {
    case Status::Starting:
      setLed(CRGB::Blue);
      break;
    case Status::Connecting:
      setLed(CRGB(0, 0, 90));
      break;
    case Status::Healthy:
      setLed(CRGB(0, 90, 0));
      break;
    case Status::PendingFailure:
      setLed(CRGB(100, 35, 0));
      break;
    case Status::WifiDown:
    case Status::RouterDown:
      setLed(CRGB(110, 0, 0));
      break;
    case Status::InternetDown:
      setLed(CRGB(100, 70, 0));
      break;
    case Status::DnsDown:
      setLed(CRGB(80, 0, 100));
      break;
  }
}

const char* statusName(Status status) {
  switch (status) {
    case Status::Starting:
      return "START";
    case Status::Connecting:
      return "VERBINDE";
    case Status::Healthy:
      return "OK";
    case Status::PendingFailure:
      return "NOCH UNBESTAETIGT";
    case Status::WifiDown:
      return "WLAN GETRENNT";
    case Status::RouterDown:
      return "ROUTER NICHT ERREICHBAR";
    case Status::InternetDown:
      return "INTERNET NICHT ERREICHBAR";
    case Status::DnsDown:
      return "DNS GESTOERT";
  }
  return "UNBEKANNT";
}

void printUptime() {
  const uint32_t totalSeconds = millis() / 1000;
  const uint32_t days = totalSeconds / 86400;
  const uint8_t hours = (totalSeconds % 86400) / 3600;
  const uint8_t minutes = (totalSeconds % 3600) / 60;
  const uint8_t seconds = totalSeconds % 60;

  Serial.printf("[%lud %02u:%02u:%02u] ", static_cast<unsigned long>(days),
                hours, minutes, seconds);
}

void beginWifiConnection() {
  printUptime();
  Serial.printf("Verbinde mit WLAN \"%s\" ...\n", WIFI_SSID);

  showStatus(Status::Connecting);
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  // Einige Router haben Probleme mit WPA2/WPA3-Transition-Mode. Ohne PMF
  // signalisiert der ESP32 ausdrücklich WPA2-Kompatibilität statt WPA3.
  wifi_config_t wifiConfig;
  if (esp_wifi_get_config(WIFI_IF_STA, &wifiConfig) == ESP_OK) {
    wifiConfig.sta.pmf_cfg.capable = false;
    wifiConfig.sta.pmf_cfg.required = false;
    if (esp_wifi_set_config(WIFI_IF_STA, &wifiConfig) == ESP_OK) {
      esp_wifi_disconnect();
      esp_wifi_connect();
      Serial.println("WPA2-Kompatibilitaetsmodus aktiv.");
    }
  }

  connectionStartedAt = millis();
  lastWifiAttemptAt = millis();
}

bool tcpInternetFallback() {
  WiFiClient client;
  client.setTimeout(3);
  const bool connected = client.connect(PRIMARY_PING_TARGET, 443, 3000);
  client.stop();
  return connected;
}

CheckResult runConnectivityCheck() {
  CheckResult result = {
      .status = Status::Healthy,
      .gatewayReachable = false,
      .primaryPing = false,
      .secondaryPing = false,
      .tcpFallback = false,
      .dnsWorks = false,
  };

  if (WiFi.status() != WL_CONNECTED) {
    result.status = Status::WifiDown;
    return result;
  }

  const IPAddress gateway = WiFi.gatewayIP();
  result.gatewayReachable = gateway != IPAddress(0, 0, 0, 0) &&
                            Ping.ping(gateway, 1);
  result.primaryPing = Ping.ping(PRIMARY_PING_TARGET, 1);

  if (!result.primaryPing) {
    result.secondaryPing = Ping.ping(SECONDARY_PING_TARGET, 1);
  }

  if (!result.primaryPing && !result.secondaryPing) {
    result.tcpFallback = tcpInternetFallback();
  }

  IPAddress resolvedAddress;
  result.dnsWorks = WiFi.hostByName(DNS_TEST_HOST, resolvedAddress) == 1;

  const bool internetReachable =
      result.primaryPing || result.secondaryPing || result.tcpFallback;

  if (!internetReachable) {
    result.status =
        result.gatewayReachable ? Status::InternetDown : Status::RouterDown;
  } else if (!result.dnsWorks) {
    result.status = Status::DnsDown;
  }

  return result;
}

void printCheckResult(const CheckResult& result) {
  printUptime();
  Serial.printf(
      "Status=%s | WLAN=%ddBm | Gateway=%s | 1.1.1.1=%s | 8.8.8.8=%s | "
      "TCP=%s | DNS=%s\n",
      statusName(result.status), WiFi.RSSI(),
      result.gatewayReachable ? "OK" : "FEHLER",
      result.primaryPing ? "OK" : "FEHLER",
      result.secondaryPing ? "OK" : "nicht benoetigt/FEHLER",
      result.tcpFallback ? "OK" : "nicht benoetigt/FEHLER",
      result.dnsWorks ? "OK" : "FEHLER");
}

void applyCheckResult(const CheckResult& result) {
  printCheckResult(result);

  if (result.status == Status::Healthy) {
    consecutiveFailures = 0;
    lastFailure = Status::Healthy;

    // Kurzer weißer Impuls bestätigt einen erfolgreichen Keepalive.
    setLed(CRGB(100, 100, 100));
    delay(80);
    showStatus(Status::Healthy);
    return;
  }

  if (result.status == Status::WifiDown) {
    consecutiveFailures = FAILURES_BEFORE_ALARM;
    lastFailure = Status::WifiDown;
    showStatus(Status::WifiDown);
    return;
  }

  if (result.status == lastFailure) {
    consecutiveFailures++;
  } else {
    lastFailure = result.status;
    consecutiveFailures = 1;
  }

  if (consecutiveFailures >= FAILURES_BEFORE_ALARM) {
    showStatus(result.status);
    printUptime();
    Serial.printf("ALARM nach %u aufeinanderfolgenden Fehlern: %s\n",
                  consecutiveFailures, statusName(result.status));
  } else {
    showStatus(Status::PendingFailure);
    printUptime();
    Serial.printf("Fehler %u/%u, noch kein Alarm.\n", consecutiveFailures,
                  FAILURES_BEFORE_ALARM);
  }
}

void updateConnectingLed() {
  if (displayedStatus != Status::Connecting) {
    return;
  }

  const uint8_t wave = beatsin8(45, 8, 100);
  setLed(CRGB(0, 0, wave));
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(400);

  FastLED.addLeds<SK6812, LED_PIN, GRB>(leds, LED_COUNT);
  FastLED.setBrightness(LED_BRIGHTNESS);
  showStatus(Status::Starting);

  WiFi.mode(WIFI_STA);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);
  WiFi.setMinSecurity(WIFI_AUTH_WPA2_PSK);
  WiFi.onEvent(
      [](WiFiEvent_t, WiFiEventInfo_t info) {
        printUptime();
        Serial.printf("Router hat die WLAN-Verbindung getrennt (Grund %u).\n",
                      info.wifi_sta_disconnected.reason);
      },
      ARDUINO_EVENT_WIFI_STA_DISCONNECTED);

  Serial.println();
  Serial.println("M7 Keepalive und Verbindungsdiagnose startet.");
  Serial.println("Pruefintervall: 60 Sekunden, Alarm nach 3 Fehlern.");
  findConfiguredWifi();
  beginWifiConnection();
}

void loop() {
  const uint32_t now = millis();

  if (WiFi.status() != WL_CONNECTED) {
    updateConnectingLed();

    if (now - connectionStartedAt >= WIFI_CONNECT_TIMEOUT_MS &&
        displayedStatus == Status::Connecting) {
      showStatus(Status::WifiDown);
      lastWifiAttemptAt = now;
      printUptime();
      Serial.printf("WLAN-Verbindung fehlgeschlagen (Statuscode %d).\n",
                    WiFi.status());
    }

    if (displayedStatus == Status::WifiDown &&
        now - lastWifiAttemptAt >= WIFI_RETRY_INTERVAL_MS) {
      beginWifiConnection();
    }

    delay(20);
    return;
  }

  if (displayedStatus == Status::Connecting ||
      displayedStatus == Status::WifiDown) {
    printUptime();
    Serial.printf("WLAN verbunden: IP=%s, Gateway=%s, Signal=%ddBm\n",
                  WiFi.localIP().toString().c_str(),
                  WiFi.gatewayIP().toString().c_str(), WiFi.RSSI());
    firstCheckPending = true;
  }

  if (firstCheckPending || now - lastCheckAt >= CHECK_INTERVAL_MS) {
    firstCheckPending = false;
    lastCheckAt = now;
    applyCheckResult(runConnectivityCheck());
  }

  delay(20);
}
