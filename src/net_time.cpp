#include "net_time.h"

#ifdef ARDUINO

#include <Arduino.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <WiFi.h>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "storage.h"
#include "tz_utils.h"

static constexpr uint8_t MAX_SCANNED_NETS = 12;

struct ScannedNet {
  char   ssid[33];
  int8_t rssi;
  bool   open;
};

static SemaphoreHandle_t sStateMutex  = nullptr;
static QueueHandle_t     sNetQueue    = nullptr;
static QueueHandle_t     sCtrlQueue   = nullptr;
static NetworkState*     sSharedState = nullptr;

static DNSServer   sDnsServer;
static WebServer   sWebServer(80);
static ScannedNet  sScanned[MAX_SCANNED_NETS];
static uint8_t     sScannedCount = 0;

static NetworkState  sLocalNet{};
static SprayerConfig sNetCfg{};

static bool     sSetupActive        = false;
static uint32_t sSetupLastActivity  = 0;
static bool     sSaveRequested      = false;
static bool     sRescanRequested    = false;

static bool     sNtpConfigured      = false;
static bool     sTzDetectedThisBoot = false;
static bool     sTzRetryScheduled   = false;
static uint32_t sTzLastAttemptMs    = 0;
static uint32_t sLastStaAttemptMs   = 0;
static bool     sWasConnected       = false;

static const char kPortalHead[] PROGMEM = R"HTML(<!DOCTYPE html><html lang="id"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Pengaturan AutoSprayer</title>
<style>
body{font-family:sans-serif;background:#f3f6f4;color:#1b2a1f;margin:0;padding:16px}
.card{max-width:420px;margin:0 auto;background:#fff;border-radius:10px;padding:18px;box-shadow:0 2px 10px rgba(0,0,0,.08)}
h2{margin:0 0 12px;color:#1f6f43;font-size:1.25rem}
label{display:block;font-weight:600;margin:12px 0 4px;font-size:.92rem}
input,select{width:100%;box-sizing:border-box;padding:10px;border:1px solid #cbd5ce;border-radius:6px;font-size:1rem}
.nets{max-height:170px;overflow-y:auto;border:1px solid #e2e8e4;border-radius:6px;margin-bottom:8px}
.net{display:flex;justify-content:space-between;width:100%;text-align:left;background:#fff;border:0;border-bottom:1px solid #edf2ef;padding:9px 10px;cursor:pointer;font-size:.95rem}
.net:hover{background:#eef7f1}
.btn{width:100%;padding:11px;border:0;border-radius:6px;font-size:1rem;font-weight:600;cursor:pointer;margin-top:12px}
.pri{background:#1f6f43;color:#fff}.sec{background:#e5ece7;color:#1b2a1f;margin-top:8px}
.note{font-size:.82rem;color:#556;margin-top:10px}
</style></head><body><div class="card"><h2>Pengaturan Wi-Fi AutoSprayer</h2>
)HTML";

static const char kPortalSavedHtml[] PROGMEM = R"HTML(<!DOCTYPE html><html lang="id"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Tersimpan</title>
<style>body{font-family:sans-serif;background:#f3f6f4;color:#1b2a1f;padding:24px;text-align:center}
.card{max-width:400px;margin:0 auto;background:#fff;border-radius:10px;padding:22px;box-shadow:0 2px 10px rgba(0,0,0,.08)}
h2{color:#1f6f43}</style></head><body><div class="card">
<h2>Pengaturan Tersimpan!</h2>
<p>ESP32 sedang menyambungkan ke Wi-Fi.<br>Silakan periksa layar LCD perangkat.</p>
</div></body></html>)HTML";

static const char kPortalRescanHtml[] PROGMEM = R"HTML(<!DOCTYPE html><html lang="id"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta http-equiv="refresh" content="5;url=/">
<title>Memindai Wi-Fi</title>
<style>body{font-family:sans-serif;background:#f3f6f4;color:#1b2a1f;padding:24px;text-align:center}
.card{max-width:400px;margin:0 auto;background:#fff;border-radius:10px;padding:22px;box-shadow:0 2px 10px rgba(0,0,0,.08)}
h2{color:#1f6f43}</style></head><body><div class="card">
<h2>Memindai Ulang Wi-Fi...</h2>
<p>Harap tunggu 5 detik, lalu hubungkan kembali ke <b>AutoSprayer</b> jika terputus.</p>
</div></body></html>)HTML";

static bool hasElapsedMs(uint32_t nowMs, uint32_t startMs, uint32_t durationMs) {
  return static_cast<int32_t>(nowMs - startMs) >= static_cast<int32_t>(durationMs);
}

static void publishNetState() {
  if (sStateMutex == nullptr || sSharedState == nullptr) return;
  if (xSemaphoreTake(sStateMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
    *sSharedState = sLocalNet;
    xSemaphoreGive(sStateMutex);
  }
}

static void notifyControlSetupEnded(bool connected) {
  if (sCtrlQueue == nullptr) return;
  ControlCommand cmd{};
  cmd.type    = ControlCmdType::NOTIFY_SETUP_ENDED;
  cmd.boolArg = connected;
  xQueueSend(sCtrlQueue, &cmd, pdMS_TO_TICKS(20));
}

static void appendHtmlEscaped(String& out, const char* src) {
  for (const char* p = src; *p != '\0'; ++p) {
    switch (*p) {
      case '&':  out += F("&amp;"); break;
      case '<':  out += F("&lt;"); break;
      case '>':  out += F("&gt;"); break;
      case '"':  out += F("&quot;"); break;
      case '\'': out += F("&#39;"); break;
      default:   out += *p; break;
    }
  }
}

static void scanNetworksSta() {
  Serial.println("[NET] Scanning nearby Wi-Fi networks...");
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false);
  delay(100);

  int n = WiFi.scanNetworks(false, false);
  sScannedCount = 0;

  if (n > 0) {
    for (int i = 0; i < n && sScannedCount < MAX_SCANNED_NETS; ++i) {
      String ssid = WiFi.SSID(i);
      if (ssid.length() == 0) continue;

      // Deduplicate by SSID (keep strongest RSSI)
      bool dup = false;
      for (uint8_t j = 0; j < sScannedCount; ++j) {
        if (ssid.equals(sScanned[j].ssid)) {
          if (WiFi.RSSI(i) > sScanned[j].rssi) {
            sScanned[j].rssi = static_cast<int8_t>(WiFi.RSSI(i));
          }
          dup = true;
          break;
        }
      }
      if (dup) continue;

      snprintf(sScanned[sScannedCount].ssid, sizeof(sScanned[sScannedCount].ssid), "%s", ssid.c_str());
      sScanned[sScannedCount].rssi = static_cast<int8_t>(WiFi.RSSI(i));
      sScanned[sScannedCount].open = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
      ++sScannedCount;
    }
  }
  WiFi.scanDelete();
  Serial.print("[NET] Found unique networks: ");
  Serial.println(sScannedCount);
}

static void applyNtpWithCurrentTz() {
  char posixTz[24];
  buildPosixTzFromOffsetSec(sNetCfg.tzOffsetSec, posixTz, sizeof(posixTz));
  formatTzShortLabel(sNetCfg.tzOffsetSec, sLocalNet.tzLabel, sizeof(sLocalNet.tzLabel));
  sLocalNet.tzOffsetSec = sNetCfg.tzOffsetSec;

  configTzTime(posixTz, "pool.ntp.org", "time.google.com", "id.pool.ntp.org");
  sNtpConfigured = true;
  Serial.print("[NET] NTP configured with POSIX TZ: ");
  Serial.println(posixTz);
  publishNetState();
}

static void detectTimezoneViaIpApi() {
  sTzLastAttemptMs = millis();
  HTTPClient http;
  http.setConnectTimeout(3000);
  http.setTimeout(3000);
  if (!http.begin("http://ip-api.com/line/?fields=status,offset,timezone")) {
    Serial.println("[NET] TZ lookup HTTP begin failed; keeping WIB fallback");
    sTzRetryScheduled = true;
    return;
  }

  int code = http.GET();
  if (code == 200) {
    int contentLen = http.getSize();
    if (contentLen <= 256) {
      WiFiClient* stream = http.getStreamPtr();
      char buf[128];
      size_t n = (stream != nullptr) ? stream->readBytes(buf, sizeof(buf) - 1) : 0;
      buf[n] = '\0';

      int32_t offsetSec = DEFAULT_TZ_OFFSET_SEC;
      char tzName[40]   = "";
      if (parseIpApiLineResponse(buf, &offsetSec, tzName, sizeof(tzName))) {
        sTzDetectedThisBoot = true;
        sTzRetryScheduled   = false;
        Serial.print("[NET] Auto TZ detected: ");
        Serial.print(tzName);
        Serial.print(" (offset ");
        Serial.print(offsetSec);
        Serial.println("s)");
        if (offsetSec != sNetCfg.tzOffsetSec) {
          sNetCfg.tzOffsetSec = offsetSec;
          storageUpdateNetworkConfig(sNetCfg);
        }
        applyNtpWithCurrentTz();
        http.end();
        return;
      }
    }
  }
  http.end();
  Serial.print("[NET] Auto TZ lookup failed (HTTP ");
  Serial.print(code);
  Serial.println("); using WIB fallback");
  sTzRetryScheduled = true;
}

static void handlePortalRoot() {
  sSetupLastActivity = millis();
  String html;
  html.reserve(3072);
  html += FPSTR(kPortalHead);

  html += F("<div class=\"nets\">");
  if (sScannedCount == 0) {
    html += F("<div class=\"net\"><span>Tidak ada jaringan ditemukan</span></div>");
  } else {
    for (uint8_t i = 0; i < sScannedCount; ++i) {
      html += F("<button type=\"button\" class=\"net\" onclick=\"document.getElementById('s').value=this.dataset.s\" data-s=\"");
      appendHtmlEscaped(html, sScanned[i].ssid);
      html += F("\"><span>");
      appendHtmlEscaped(html, sScanned[i].ssid);
      html += F("</span><span>");
      html += String(sScanned[i].rssi);
      html += F(" dBm</span></button>");
    }
  }
  html += F("</div>");

  html += F("<form method=\"POST\" action=\"/save\">");
  html += F("<label for=\"s\">Nama Wi-Fi (SSID)</label><input id=\"s\" name=\"ssid\" maxlength=\"32\" required value=\"");
  appendHtmlEscaped(html, sNetCfg.wifiSsid);
  html += F("\">");

  html += F("<label for=\"p\">Kata Sandi Wi-Fi</label><input id=\"p\" name=\"pass\" type=\"password\" maxlength=\"64\" placeholder=\"Kosongkan jika tanpa sandi\">");

  html += F("<label for=\"tz\">Zona Waktu</label><select id=\"tz\" name=\"tz\">");
  html += F("<option value=\"auto\"");
  if (sNetCfg.tzMode == TzMode::AUTO) html += F(" selected");
  html += F(">Otomatis (Default WIB UTC+7)</option>");

  static const int8_t kHours[] = {-12,-11,-10,-9,-8,-7,-6,-5,-4,-3,-2,-1,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14};
  for (size_t i = 0; i < sizeof(kHours); ++i) {
    int32_t offSec = static_cast<int32_t>(kHours[i]) * 3600L;
    html += F("<option value=\"");
    html += String(offSec);
    html += F("\"");
    if (sNetCfg.tzMode == TzMode::MANUAL && sNetCfg.tzOffsetSec == offSec) {
      html += F(" selected");
    }
    html += F(">");
    if (kHours[i] == 7)       html += F("WIB (UTC+7)");
    else if (kHours[i] == 8)  html += F("WITA (UTC+8)");
    else if (kHours[i] == 9)  html += F("WIT (UTC+9)");
    else if (kHours[i] >= 0)  html += String("UTC+") + String(kHours[i]);
    else                      html += String("UTC") + String(kHours[i]);
    html += F("</option>");
  }
  html += F("</select>");

  html += F("<button class=\"btn pri\" type=\"submit\">Simpan &amp; Hubungkan</button></form>");
  html += F("<form method=\"GET\" action=\"/rescan\"><button class=\"btn sec\" type=\"submit\">Scan Ulang Wi-Fi</button></form>");
  html += F("<p class=\"note\">Tekan Tombol 3 (Bawah) pada perangkat untuk keluar tanpa menyimpan.</p>");
  html += F("</div></body></html>");

  sWebServer.send(200, "text/html; charset=utf-8", html);
}

static void handlePortalSave() {
  sSetupLastActivity = millis();
  String ssid = sWebServer.arg("ssid");
  String pass = sWebServer.arg("pass");
  String tz   = sWebServer.arg("tz");
  ssid.trim();

  if (ssid.length() == 0) {
    sWebServer.sendHeader("Location", "/");
    sWebServer.send(302, "text/plain", "SSID required");
    return;
  }

  snprintf(sNetCfg.wifiSsid, sizeof(sNetCfg.wifiSsid), "%s", ssid.c_str());
  snprintf(sNetCfg.wifiPass, sizeof(sNetCfg.wifiPass), "%s", pass.c_str());
  sNetCfg.wifiSetupSkipped = false;

  if (tz.equals("auto") || tz.length() == 0) {
    sNetCfg.tzMode      = TzMode::AUTO;
    sNetCfg.tzOffsetSec = DEFAULT_TZ_OFFSET_SEC;
    sTzDetectedThisBoot = false;
  } else {
    sNetCfg.tzMode      = TzMode::MANUAL;
    sNetCfg.tzOffsetSec = tz.toInt();
  }

  storageUpdateNetworkConfig(sNetCfg);
  sNtpConfigured = false;
  formatTzShortLabel(sNetCfg.tzOffsetSec, sLocalNet.tzLabel, sizeof(sLocalNet.tzLabel));
  sLocalNet.tzOffsetSec = sNetCfg.tzOffsetSec;
  publishNetState();

  sWebServer.send_P(200, PSTR("text/html; charset=utf-8"), kPortalSavedHtml);
  sSaveRequested = true;
}

static void handlePortalRescan() {
  sSetupLastActivity = millis();
  sRescanRequested   = true;
  sWebServer.send_P(200, PSTR("text/html; charset=utf-8"), kPortalRescanHtml);
}

static void handlePortalNotFound() {
  sSetupLastActivity = millis();
  sWebServer.sendHeader("Location", "http://192.168.4.1/", true);
  sWebServer.send(302, "text/plain", "Redirect to captive portal");
}

static void startApAndServers() {
  IPAddress apIp(192, 168, 4, 1);
  IPAddress apMask(255, 255, 255, 0);

  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(apIp, apIp, apMask);
  WiFi.softAP(AP_SSID);
  delay(100);

  sDnsServer.start(53, "*", WiFi.softAPIP());
  static bool sRoutesRegistered = false;
  if (!sRoutesRegistered) {
    sWebServer.on("/", HTTP_GET, handlePortalRoot);
    sWebServer.on("/save", HTTP_POST, handlePortalSave);
    sWebServer.on("/rescan", HTTP_GET, handlePortalRescan);
    sWebServer.onNotFound(handlePortalNotFound);
    sRoutesRegistered = true;
  }
  sWebServer.begin();
}

static void enterSetupMode() {
  Serial.println("[NET] Entering Wi-Fi Setup Mode");
  storageLoadConfig(sNetCfg);
  sSaveRequested   = false;
  sRescanRequested = false;

  sLocalNet.setupModeActive   = true;
  sLocalNet.wifiConnected     = false;
  sLocalNet.wifiConnecting    = false;
  sLocalNet.lastConnectFailed = false;
  publishNetState();

  scanNetworksSta();
  startApAndServers();

  sSetupActive       = true;
  sSetupLastActivity = millis();
  Serial.println("[NET] Captive portal active on AP 'AutoSprayer' (192.168.4.1)");
}

static void stopApAndServers() {
  sWebServer.stop();
  sDnsServer.stop();
  WiFi.softAPdisconnect(true);
  sSetupActive              = false;
  sLocalNet.setupModeActive = false;
  publishNetState();
}

static bool connectStaBlocking(uint32_t timeoutMs) {
  if (sNetCfg.wifiSsid[0] == '\0') {
    sLocalNet.wifiConnected  = false;
    sLocalNet.wifiConnecting = false;
    publishNetState();
    return false;
  }

  Serial.print("[NET] Connecting STA to: ");
  Serial.println(sNetCfg.wifiSsid);

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(sNetCfg.wifiSsid, sNetCfg.wifiPass);

  sLocalNet.wifiConnecting = true;
  sLocalNet.wifiConnected  = false;
  snprintf(sLocalNet.ssid, sizeof(sLocalNet.ssid), "%s", sNetCfg.wifiSsid);
  publishNetState();

  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start < timeoutMs)) {
    if (sNetQueue != nullptr && uxQueueMessagesWaiting(sNetQueue) > 0) {
      Serial.println("[NET] STA connect interrupted by queued command");
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }

  bool ok = (WiFi.status() == WL_CONNECTED);
  sLocalNet.wifiConnecting    = false;
  sLocalNet.wifiConnected     = ok;
  sLocalNet.lastConnectFailed = !ok;
  sLastStaAttemptMs           = millis();

  if (ok) {
    String ip = WiFi.localIP().toString();
    snprintf(sLocalNet.ipStr, sizeof(sLocalNet.ipStr), "%s", ip.c_str());
    Serial.print("[NET] Connected! IP: ");
    Serial.println(sLocalNet.ipStr);
    sWasConnected = true;
    applyNtpWithCurrentTz();
    if (sNetCfg.tzMode == TzMode::AUTO && !sTzDetectedThisBoot) {
      detectTimezoneViaIpApi();
    }
  } else {
    sLocalNet.ipStr[0] = '\0';
    Serial.println("[NET] Wi-Fi connection timed out");
  }
  publishNetState();
  return ok;
}

static void exitSetupMode(bool fromSave, bool userSkipped) {
  if (fromSave) {
    // Allow TCP confirmation page to flush cleanly to phone before dropping AP
    uint32_t flushStart = millis();
    while (millis() - flushStart < 1000) {
      sDnsServer.processNextRequest();
      sWebServer.handleClient();
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }

  stopApAndServers();

  if (userSkipped && sNetCfg.wifiSsid[0] == '\0') {
    sNetCfg.wifiSetupSkipped = true;
    storageUpdateNetworkConfig(sNetCfg);
    Serial.println("[NET] Setup skipped by user; persisted offline skip flag");
    notifyControlSetupEnded(false);
    return;
  }

  if (sNetCfg.wifiSsid[0] != '\0') {
    bool connected = connectStaBlocking(WIFI_CONNECT_TIMEOUT_MS);
    notifyControlSetupEnded(connected);
  } else {
    notifyControlSetupEnded(false);
  }
}

void netTimeInit(SemaphoreHandle_t stateMutex,
                 QueueHandle_t netCmdQueue,
                 QueueHandle_t ctrlCmdQueue,
                 NetworkState* sharedNetState) {
  sStateMutex  = stateMutex;
  sNetQueue    = netCmdQueue;
  sCtrlQueue   = ctrlCmdQueue;
  sSharedState = sharedNetState;

  memset(&sLocalNet, 0, sizeof(sLocalNet));
  storageLoadConfig(sNetCfg);
  formatTzShortLabel(sNetCfg.tzOffsetSec, sLocalNet.tzLabel, sizeof(sLocalNet.tzLabel));
  sLocalNet.tzOffsetSec = sNetCfg.tzOffsetSec;
  snprintf(sLocalNet.ssid, sizeof(sLocalNet.ssid), "%s", sNetCfg.wifiSsid);
  publishNetState();
}

void netTimeTask(void* pvParameters) {
  (void)pvParameters;
  storageLoadConfig(sNetCfg);

  if (sNetCfg.wifiSsid[0] == '\0' && !sNetCfg.wifiSetupSkipped) {
    enterSetupMode();
  } else if (sNetCfg.wifiSsid[0] != '\0') {
    connectStaBlocking(WIFI_CONNECT_TIMEOUT_MS);
  }

  for (;;) {
    // 1. Process commands from ControlTask
    NetCommand cmd{};
    while (sNetQueue != nullptr && xQueueReceive(sNetQueue, &cmd, 0) == pdTRUE) {
      if (cmd.type == NetCmdType::ENTER_SETUP && !sSetupActive) {
        enterSetupMode();
      } else if (cmd.type == NetCmdType::EXIT_SETUP && sSetupActive) {
        exitSetupMode(false, true);
      } else if (cmd.type == NetCmdType::RECONNECT_STA && !sSetupActive) {
        storageLoadConfig(sNetCfg);
        connectStaBlocking(WIFI_CONNECT_TIMEOUT_MS);
      }
    }

    // 2. Setup Mode loop
    if (sSetupActive) {
      sDnsServer.processNextRequest();
      sWebServer.handleClient();

      if (sRescanRequested) {
        sRescanRequested = false;
        uint32_t flushStart = millis();
        while (millis() - flushStart < 400) {
          sDnsServer.processNextRequest();
          sWebServer.handleClient();
          vTaskDelay(pdMS_TO_TICKS(10));
        }
        sWebServer.stop();
        sDnsServer.stop();
        WiFi.softAPdisconnect(true);
        scanNetworksSta();
        startApAndServers();
      } else if (sSaveRequested) {
        sSaveRequested = false;
        exitSetupMode(true, false);
      } else if (hasElapsedMs(millis(), sSetupLastActivity, SETUP_TIMEOUT_MS)) {
        Serial.println("[NET] Setup Mode idle timeout (5 min)");
        exitSetupMode(false, false);
      }

      vTaskDelay(pdMS_TO_TICKS(NETWORK_TICK_MS));
      continue;
    }

    // 3. Normal STA background maintenance
    bool connectedNow = (WiFi.status() == WL_CONNECTED);
    if (connectedNow) {
      if (!sWasConnected) {
        sWasConnected             = true;
        sLocalNet.wifiConnected   = true;
        sLocalNet.wifiConnecting  = false;
        String ip                 = WiFi.localIP().toString();
        snprintf(sLocalNet.ipStr, sizeof(sLocalNet.ipStr), "%s", ip.c_str());
        Serial.print("[NET] Wi-Fi reconnected, IP: ");
        Serial.println(sLocalNet.ipStr);
        if (!sNtpConfigured) {
          applyNtpWithCurrentTz();
        }
        if (sNetCfg.tzMode == TzMode::AUTO && !sTzDetectedThisBoot) {
          detectTimezoneViaIpApi();
        }
      }

      // Single retry for auto-TZ after 10 minutes if initial attempt failed
      if (sNetCfg.tzMode == TzMode::AUTO && !sTzDetectedThisBoot && sTzRetryScheduled &&
          hasElapsedMs(millis(), sTzLastAttemptMs, TZ_RETRY_INTERVAL_MS)) {
        sTzRetryScheduled = false;
        detectTimezoneViaIpApi();
      }
    } else {
      if (sWasConnected) {
        sWasConnected           = false;
        sLocalNet.wifiConnected = false;
        sLocalNet.ipStr[0]      = '\0';
        Serial.println("[NET] Wi-Fi disconnected; background retry armed");
      }

      if (sNetCfg.wifiSsid[0] != '\0' &&
          hasElapsedMs(millis(), sLastStaAttemptMs, WIFI_RETRY_INTERVAL_MS)) {
        sLastStaAttemptMs = millis();
        WiFi.mode(WIFI_STA);
        WiFi.begin(sNetCfg.wifiSsid, sNetCfg.wifiPass);
        Serial.println("[NET] Background Wi-Fi reconnect attempt...");
      }
    }

    // 4. Non-blocking NTP wall-clock sync check
    time_t epochNow = 0;
    struct tm tmNow{};
    time(&epochNow);
    localtime_r(&epochNow, &tmNow);
    sLocalNet.timeSynced = (tmNow.tm_year > (2016 - 1900));

    publishNetState();
    vTaskDelay(pdMS_TO_TICKS(NETWORK_TICK_MS));
  }
}

#endif  // ARDUINO
