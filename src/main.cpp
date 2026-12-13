#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <math.h>
#include <time.h>
#include "board_config.h"
#include "display_config.h"
#include "cardkb.h"
#include "radar_ld2450.h"
#include "camera_ov3660.h"
#include "settings_store.h"
#include "web_portal.h"
#include "sd_logger.h"

#if USE_EXPANSION_BASE
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
Adafruit_SSD1306 baseOled(128, 64, &Wire, -1);
bool oledReady = false;
#endif

LGFX_ST7789   tft;
LGFX_Sprite   canvas(&tft); // Buffer 320x240 na PSRAM (zero flicker)
CardKB        keyboard;
RadarLD2450   radar;
CameraOV3660  camera;
SettingsStore store;
AppSettings   cfg;
WebPortal     portal;
SdLogger      sdLogger;

// Buffer PSRAM exclusivo para decodificacao no TFT e gravacao no MicroSD
constexpr size_t TFT_JPG_MAX = 65536;
uint8_t *tftJpgBuf = nullptr;

// Paleta tatica militar (RGB565)
constexpr uint16_t COL_BG       = 0x0020;
constexpr uint16_t COL_PANEL    = 0x0102;
constexpr uint16_t COL_GREEN    = 0x07E0;
constexpr uint16_t COL_MIDGREEN = 0x0520;
constexpr uint16_t COL_DIMGREEN = 0x02A0;
constexpr uint16_t COL_DARKGRID = 0x0180;
constexpr uint16_t COL_DEADZONE = 0x632C;
constexpr uint16_t COL_AMBER    = 0xFD20;
constexpr uint16_t COL_RED      = 0xF800;
constexpr uint16_t COL_CYAN     = 0x07FF;
constexpr uint16_t COL_YELLOW   = 0xFFE0;
constexpr uint16_t COL_TEXT     = 0xDEFB;

enum class AppScreen {
    MENU,
    RADAR,
    CAMERA,
    WIFI
};

enum class WifiEditField {
    NONE,
    SSID,
    PASS
};

AppScreen     currentScreen = AppScreen::MENU;
WifiEditField wifiEdit      = WifiEditField::NONE;

const char *MENU_ITEMS[] = {
    "1. RADAR MILITAR  [ATIVO]",
    "2. CAMERA OV3660  [ATIVO]",
    "3. REDE WI-FI/AP  [ATIVO]",
    "4. TESTE BUZZER / CARTAO SD"
};
constexpr int MENU_COUNT = sizeof(MENU_ITEMS) / sizeof(MENU_ITEMS[0]);

int     selectedMenu        = 0;
String  inputBuffer         = "";
uint8_t lastKeyHex          = 0x00;
String  statusMessage       = "Sistema completo. Use 1-4 ou setas + Enter.";
bool    cameraOpenedByRadar = false;

// Scanner de redes Wi-Fi para a Tela 3
constexpr int MAX_SCAN_NETS = 5;
String scannedSsids[MAX_SCAN_NETS];
int    scannedRssi[MAX_SCAN_NETS];
int    scannedCount = 0;
String wifiMsg      = "Pressione [F] buscar redes ou [A] Modo AP.";

// Estado dinamico do Radar
float    sweepDeg      = -60.0f;
float    sweepDir      = 3.5f;
bool     alertZoneNow  = false;
bool     alertHoldOn   = false;
uint32_t lastAlertMs   = 0;
uint32_t lastSonarBeep = 0;

// Controle de gravacao no MicroSD
constexpr uint32_t AUTO_SNAP_INTERVAL_MS = 2000; // 1 foto a cada 2s durante alerta
uint32_t lastAutoSnapMs   = 0;
uint32_t snapFlashUntilMs = 0;

// Telemetria da camera
float    camFps        = 0.0f;
uint32_t camFrameAccum = 0;
uint32_t camFpsTimerMs = 0;
size_t   lastJpgBytes  = 0;

// Geometria do setor de radar na tela 320x240
constexpr int RADAR_CX = 114;
constexpr int RADAR_CY = 188;
constexpr int RADAR_R  = 126;

bool isTargetIgnored(const RadarTarget &tgt) {
    return tgt.active && (tgt.dist_m < cfg.alertMinDistM);
}

bool isTargetInAlertZone(const RadarTarget &tgt) {
    return tgt.active && (tgt.dist_m >= cfg.alertMinDistM) && (tgt.dist_m <= cfg.alertDistM);
}

float closestValidDistanceM() {
    float best = 99.9f;
    for (int i = 0; i < RadarLD2450::MAX_TARGETS; i++) {
        const RadarTarget &t = radar.target(i);
        if (t.active && !isTargetIgnored(t) && t.dist_m < best) {
            best = t.dist_m;
        }
    }
    return best;
}

float closestValidAngleDeg() {
    float bestD = 99.9f;
    float ang   = 0.0f;
    for (int i = 0; i < RadarLD2450::MAX_TARGETS; i++) {
        const RadarTarget &t = radar.target(i);
        if (t.active && !isTargetIgnored(t) && t.dist_m < bestD) {
            bestD = t.dist_m;
            ang   = cfg.mirrorX ? -t.angle_deg : t.angle_deg;
        }
    }
    return ang;
}

int validActiveCount() {
    int count = 0;
    for (int i = 0; i < RadarLD2450::MAX_TARGETS; i++) {
        const RadarTarget &t = radar.target(i);
        if (t.active && !isTargetIgnored(t)) count++;
    }
    return count;
}

uint32_t remainingHoldSec() {
    if (!alertHoldOn || lastAlertMs == 0) return 0;
    uint32_t elapsed = (millis() - lastAlertMs) / 1000UL;
    return (elapsed < cfg.alertHoldSec) ? (cfg.alertHoldSec - elapsed) : 0;
}

void beep(uint16_t freq = 1800, uint16_t ms = 40) {
#if USE_EXPANSION_BASE
    if (!cfg.buzzerMuted) {
        tone(PIN_BUZZER, freq, ms);
    }
#else
    (void)freq;
    (void)ms;
#endif
}

void syncNtpIfSta() {
    if (portal.isWifiUp() && !portal.isApMode()) {
        // Horario de Brasilia (UTC-3)
        configTime(-3 * 3600, 0, "a.st1.ntp.br", "pool.ntp.org");
    }
}

bool captureSnapshotToSd(const char *reason) {
    if (!sdLogger.isReady() || !camera.isReady() || tftJpgBuf == nullptr) {
        return false;
    }

    size_t jpgLen = 0;
    if (!camera.captureJpegCopy(tftJpgBuf, TFT_JPG_MAX, jpgLen) || jpgLen == 0) {
        return false;
    }

    float d = closestValidDistanceM();
    if (d > 90.0f) d = 0.0f;
    float ang = closestValidAngleDeg();

    if (sdLogger.saveSnapshot(tftJpgBuf, jpgLen, reason, d, ang)) {
        snapFlashUntilMs = millis() + 700;
        return true;
    }
    return false;
}

void scanI2C() {
    Serial.println("\n[I2C] Escaneando barramento...");
    for (uint8_t addr = 1; addr < 127; addr++) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() == 0) {
            Serial.printf("  -> Dispositivo em 0x%02X", addr);
            if (addr == ADDR_CARDKB) Serial.print(" (M5Stack Unit CardKB)");
            else if (addr == ADDR_OLED) Serial.print(" (Base OLED 0.96\")");
            else if (addr == ADDR_RTC) Serial.print(" (Base RTC PCF8563)");
            Serial.println();
        }
    }
}

void polarToScreen(float angleDeg, float radiusPx, int &outX, int &outY) {
    float rad = angleDeg * (PI / 180.0f);
    outX = RADAR_CX + static_cast<int>(roundf(sinf(rad) * radiusPx));
    outY = RADAR_CY - static_cast<int>(roundf(cosf(rad) * radiusPx));
}

void drawSectorArc(float radiusPx, float degStart, float degEnd, uint16_t color, bool dashed = false) {
    int prevX = 0, prevY = 0;
    bool hasPrev = false;
    int stepIdx = 0;
    for (float a = degStart; a <= degEnd + 0.1f; a += 4.0f) {
        int x, y;
        polarToScreen(a, radiusPx, x, y);
        if (hasPrev && (!dashed || (stepIdx % 2 == 0))) {
            canvas.drawLine(prevX, prevY, x, y, color);
        }
        prevX = x;
        prevY = y;
        hasPrev = true;
        stepIdx++;
    }
}

void pushPortalTelemetry() {
    TelemetrySnapshot snap;
    snap.radarConnected = radar.isConnected();
    snap.frameCount     = radar.frameCount();
    for (int i = 0; i < RadarLD2450::MAX_TARGETS; i++) {
        snap.targets[i] = radar.target(i);
    }
    snap.alertZoneNow   = alertZoneNow;
    snap.alertHoldOn    = alertHoldOn;
    snap.holdRemSec     = remainingHoldSec();
    snap.radarScaleM    = cfg.radarScaleM;
    snap.alertMinDistM  = cfg.alertMinDistM;
    snap.alertDistM     = cfg.alertDistM;
    snap.autoCamEnabled = cfg.autoCamEnabled;
    snap.buzzerMuted    = cfg.buzzerMuted;
    snap.mirrorX        = cfg.mirrorX;
    snap.camReady       = camera.isReady();
    portal.updateSnapshot(snap);
}

void updateBaseOled() {
#if USE_EXPANSION_BASE
    if (!oledReady) return;
    baseOled.clearDisplay();
    baseOled.setTextColor(SSD1306_WHITE);
    baseOled.setTextSize(1);

    baseOled.setCursor(0, 0);
    baseOled.printf("%s %s\n", portal.isApMode() ? "AP:" : "WF:", portal.ipAddress().c_str());
    baseOled.drawFastHLine(0, 10, 128, SSD1306_WHITE);

    if (currentScreen == AppScreen::MENU) {
        baseOled.setCursor(0, 14);
        baseOled.printf("Radar : %s\n", radar.isConnected() ? "ONLINE" : "AGUARD.");
        baseOled.printf("Camera: %s\n", camera.sensorName());
        baseOled.printf("SD    : %s (%lu)\n",
                        sdLogger.isReady() ? "OK" : "OFF",
                        static_cast<unsigned long>(sdLogger.savedCount()));
        baseOled.printf("WebCam: %d cli\n", portal.streamClients());
        baseOled.setCursor(0, 55);
        baseOled.print("FASE 5 - COMPLETO");
    } else if (currentScreen == AppScreen::RADAR) {
        baseOled.setCursor(0, 14);
        baseOled.printf("RADAR %s REC:%s\n",
                        cfg.autoCamEnabled ? "A" : "M",
                        (sdLogger.isReady() && cfg.sdAutoRec) ? "ON" : "OF");
        baseOled.printf("ZONA: %.2f a %.1fm\n", cfg.alertMinDistM, cfg.alertDistM);
        float dValid = closestValidDistanceM();
        if (dValid < 90.0f) baseOled.printf("ALVO: %.2fm (%d)\n", dValid, validActiveCount());
        else baseOled.println("ALVO: LIVRE");
        baseOled.printf("SD:%lu WEB:%d\n",
                        static_cast<unsigned long>(sdLogger.savedCount()),
                        portal.streamClients());

        baseOled.setCursor(0, 54);
        if (millis() < snapFlashUntilMs) baseOled.print(">> FOTO SALVA NO SD!");
        else if (alertZoneNow) baseOled.print(">> ALERTA PRESENCA <<");
        else if (alertHoldOn) baseOled.printf("RETENCAO: %lus", remainingHoldSec());
        else baseOled.print("PERIMETRO SEGURO");
    } else if (currentScreen == AppScreen::CAMERA) {
        baseOled.setCursor(0, 14);
        baseOled.printf("CAM %s %.1ffps\n", camera.sensorName(), camFps);
        baseOled.printf("SD:%s (%lu) W:%d\n",
                        sdLogger.isReady() ? "OK" : "OF",
                        static_cast<unsigned long>(sdLogger.savedCount()),
                        portal.streamClients());
        float dValid = closestValidDistanceM();
        if (dValid < 90.0f) baseOled.printf("ALVO: %.2fm\n", dValid);
        else baseOled.println("ALVO: LIVRE");
        baseOled.printf("REC:%s Z:%.1fm\n", cfg.sdAutoRec ? "AUTO" : "MAN ", cfg.alertDistM);
        baseOled.setCursor(0, 54);
        if (millis() < snapFlashUntilMs) baseOled.print(">> FOTO SALVA NO SD!");
        else baseOled.print(alertZoneNow ? ">> ALERTA ATIVO <<" : "PREVIEW + STREAM");
    } else {
        baseOled.setCursor(0, 14);
        baseOled.printf("MODO: %s\n", portal.isApMode() ? "AP PROPRIO" : "WI-FI STA");
        baseOled.printf("SSID: %.14s\n", portal.activeSsid().c_str());
        baseOled.printf("IP  : %s\n", portal.ipAddress().c_str());
        baseOled.printf("SD  : %s (%lu)\n",
                        sdLogger.isReady() ? "OK" : "OFF",
                        static_cast<unsigned long>(sdLogger.savedCount()));
        baseOled.setCursor(0, 54);
        baseOled.print("CONFIG REDE CARDKB");
    }
    baseOled.display();
#endif
}

void drawMenuScreen() {
    canvas.fillScreen(COL_BG);

    canvas.fillRect(0, 0, 320, 30, COL_PANEL);
    canvas.drawFastHLine(0, 30, 320, COL_GREEN);
    canvas.setTextColor(COL_GREEN, COL_PANEL);
    canvas.setTextSize(2);
    canvas.setCursor(8, 7);
    canvas.print("SOPHIA SENTRY");

    canvas.setTextSize(1);
    canvas.setTextColor(COL_AMBER, COL_PANEL);
    canvas.setCursor(224, 11);
    canvas.print(FW_VERSION);

    canvas.setTextColor(COL_TEXT, COL_BG);
    canvas.setCursor(8, 37);
    canvas.printf("Rad:%s Cam:%s SD:%s(%lu) | %s",
                  radar.isConnected() ? "ON" : "OF",
                  camera.sensorName(),
                  sdLogger.isReady() ? "OK" : "OF",
                  static_cast<unsigned long>(sdLogger.savedCount()),
                  portal.ipAddress().c_str());
    canvas.drawFastHLine(0, 50, 320, COL_DIMGREEN);

    for (int i = 0; i < MENU_COUNT; i++) {
        int y = 58 + i * 24;
        if (i == selectedMenu) {
            canvas.fillRoundRect(8, y - 2, 304, 20, 3, COL_DIMGREEN);
            canvas.setTextColor(COL_GREEN, COL_DIMGREEN);
            canvas.setCursor(14, y + 4);
            canvas.print("> ");
        } else {
            canvas.setTextColor(COL_TEXT, COL_BG);
            canvas.setCursor(14, y + 4);
            canvas.print("  ");
        }
        canvas.print(MENU_ITEMS[i]);
    }

    canvas.drawRoundRect(8, 160, 304, 54, 4, COL_DIMGREEN);
    canvas.setTextColor(COL_GREEN, COL_BG);
    canvas.setCursor(14, 166);
    canvas.printf("ZONA: %.2fm-%.1fm | AutoCam:%s | SDRec:%s",
                  cfg.alertMinDistM, cfg.alertDistM,
                  cfg.autoCamEnabled ? "ON" : "OF",
                  cfg.sdAutoRec ? "ON" : "OF");

    canvas.setTextColor(COL_TEXT, COL_BG);
    canvas.setCursor(14, 182);
    canvas.printf("Rede (%s): %s", portal.isApMode() ? "AP" : "STA", portal.activeSsid().c_str());
    canvas.setCursor(14, 197);
    canvas.printf("Celular: http://%s | SD: %lu MB",
                  portal.ipAddress().c_str(),
                  static_cast<unsigned long>(sdLogger.cardSizeMb()));

    canvas.fillRect(0, 220, 320, 20, COL_PANEL);
    canvas.drawFastHLine(0, 220, 320, COL_DIMGREEN);
    canvas.setTextColor(COL_AMBER, COL_PANEL);
    canvas.setCursor(8, 226);
    canvas.print(statusMessage);

    canvas.pushSprite(0, 0);
    updateBaseOled();
}

void drawRadarScreen() {
    canvas.fillScreen(COL_BG);

    uint16_t hdrBg = alertZoneNow ? 0x4000 : COL_PANEL;
    canvas.fillRect(0, 0, 320, 20, hdrBg);
    canvas.drawFastHLine(0, 20, 320, alertZoneNow ? COL_RED : COL_GREEN);

    canvas.setTextSize(1);
    canvas.setTextColor(alertZoneNow ? COL_RED : COL_GREEN, hdrBg);
    canvas.setCursor(5, 6);
    canvas.print("RADAR");

    canvas.setTextColor(COL_TEXT, hdrBg);
    canvas.setCursor(42, 6);
    canvas.printf("Z:%.2f-%.1fm A:%s G:%s SD:%lu",
                  cfg.alertMinDistM, cfg.alertDistM,
                  cfg.autoCamEnabled ? "1" : "0",
                  cfg.sdAutoRec ? "1" : "0",
                  static_cast<unsigned long>(sdLogger.savedCount()));

    canvas.setTextColor(radar.isConnected() ? COL_GREEN : COL_RED, hdrBg);
    canvas.setCursor(280, 6);
    canvas.print(radar.isConnected() ? "LINK" : "NO RX");

    canvas.fillRoundRect(4, 24, 220, 18, 3, COL_PANEL);
    canvas.drawRoundRect(4, 24, 220, 18, 3, alertZoneNow ? COL_RED : COL_DIMGREEN);
    canvas.setCursor(9, 29);
    if (millis() < snapFlashUntilMs) {
        canvas.setTextColor(COL_CYAN, COL_PANEL);
        canvas.printf("FOTO SALVA: %s", sdLogger.lastFile().c_str());
    } else if (!radar.isConnected()) {
        canvas.setTextColor(COL_RED, COL_PANEL);
        canvas.print("SEM SINAL RADAR (Verif. 5V/TX/RX)");
    } else if (alertZoneNow) {
        canvas.setTextColor(COL_RED, COL_PANEL);
        canvas.printf("ALERTA! ALVO A %.2fm", closestValidDistanceM());
    } else if (alertHoldOn) {
        canvas.setTextColor(COL_AMBER, COL_PANEL);
        canvas.printf("RETENCAO: %lus | WEB:%d", remainingHoldSec(), portal.streamClients());
    } else {
        canvas.setTextColor(COL_GREEN, COL_PANEL);
        canvas.printf("ESC:%.0fm | IP:%s", cfg.radarScaleM, portal.ipAddress().c_str());
    }

    const int rings = 4;
    for (int r = 1; r <= rings; r++) {
        float radPx = (static_cast<float>(RADAR_R) * r) / rings;
        drawSectorArc(radPx, -60.0f, 60.0f, (r == rings) ? COL_DIMGREEN : COL_DARKGRID, false);

        float distLabel = (cfg.radarScaleM * r) / rings;
        canvas.setTextColor(COL_MIDGREEN);
        canvas.setCursor(RADAR_CX + 3, RADAR_CY - static_cast<int>(radPx) + 2);
        canvas.printf("%.1fm", distLabel);
    }

    const float angles[] = {-60.0f, -30.0f, 0.0f, 30.0f, 60.0f};
    for (float ang : angles) {
        int ex, ey;
        polarToScreen(ang, RADAR_R, ex, ey);
        uint16_t lineCol = (ang == -60.0f || ang == 60.0f) ? COL_DIMGREEN : COL_DARKGRID;
        canvas.drawLine(RADAR_CX, RADAR_CY, ex, ey, lineCol);
    }

    if (cfg.alertMinDistM > 0.01f && cfg.alertMinDistM <= cfg.radarScaleM) {
        float minR = (cfg.alertMinDistM / cfg.radarScaleM) * RADAR_R;
        drawSectorArc(minR, -60.0f, 60.0f, COL_DEADZONE, true);
    }

    if (cfg.alertDistM <= cfg.radarScaleM) {
        float alertR = (cfg.alertDistM / cfg.radarScaleM) * RADAR_R;
        drawSectorArc(alertR, -60.0f, 60.0f, alertZoneNow ? COL_RED : COL_AMBER, true);
    }

    if (radar.isConnected()) {
        for (int t = 4; t >= 1; t--) {
            float trailAng = sweepDeg - (sweepDir * t * 1.4f);
            if (trailAng >= -60.0f && trailAng <= 60.0f) {
                int sx, sy;
                polarToScreen(trailAng, RADAR_R, sx, sy);
                uint16_t fadeCol = (t == 1) ? COL_MIDGREEN : COL_DARKGRID;
                canvas.drawLine(RADAR_CX, RADAR_CY, sx, sy, fadeCol);
            }
        }
        int sx, sy;
        polarToScreen(sweepDeg, RADAR_R, sx, sy);
        canvas.drawLine(RADAR_CX, RADAR_CY, sx, sy, COL_GREEN);
    }
    canvas.fillCircle(RADAR_CX, RADAR_CY, 3, COL_GREEN);

    const uint16_t targetCols[3] = {COL_GREEN, COL_CYAN, COL_YELLOW};
    const float maxMm = cfg.radarScaleM * 1000.0f;
    const float scalePxPerMm = static_cast<float>(RADAR_R) / maxMm;

    for (int i = 0; i < RadarLD2450::MAX_TARGETS; i++) {
        for (int k = RadarLD2450::TRAIL_LEN - 1; k >= 1; k--) {
            const TrailPoint &pt = radar.trail(i, k);
            if (!pt.valid) continue;
            float xe = cfg.mirrorX ? -static_cast<float>(pt.x_mm) : static_cast<float>(pt.x_mm);
            float ye = static_cast<float>(pt.y_mm);
            float d  = sqrtf(xe * xe + ye * ye);
            if (d > maxMm && d > 1.0f) {
                xe *= (maxMm / d);
                ye *= (maxMm / d);
            }
            int px = constrain(RADAR_CX + static_cast<int>(roundf(xe * scalePxPerMm)), 6, 222);
            int py = constrain(RADAR_CY - static_cast<int>(roundf(ye * scalePxPerMm)), 58, RADAR_CY);
            canvas.fillCircle(px, py, 1, COL_MIDGREEN);
        }

        const RadarTarget &tgt = radar.target(i);
        if (!tgt.active) continue;

        float xe = cfg.mirrorX ? -static_cast<float>(tgt.x_mm) : static_cast<float>(tgt.x_mm);
        float ye = static_cast<float>(tgt.y_mm);
        float d  = sqrtf(xe * xe + ye * ye);
        if (d > maxMm && d > 1.0f) {
            xe *= (maxMm / d);
            ye *= (maxMm / d);
        }

        int px = constrain(RADAR_CX + static_cast<int>(roundf(xe * scalePxPerMm)), 8, 220);
        int py = constrain(RADAR_CY - static_cast<int>(roundf(ye * scalePxPerMm)), 60, RADAR_CY - 2);

        if (isTargetIgnored(tgt)) {
            canvas.drawCircle(px, py, 5, COL_DEADZONE);
            canvas.setTextColor(COL_DEADZONE, COL_BG);
            canvas.setCursor(px + 7, py - 4);
            canvas.printf("T%d*", i + 1);
        } else {
            bool inZone  = isTargetInAlertZone(tgt);
            uint16_t col = inZone ? COL_RED : targetCols[i];
            canvas.fillCircle(px, py, 4, col);
            canvas.drawCircle(px, py, 7, col);
            canvas.drawLine(px - 10, py, px - 5, py, col);
            canvas.drawLine(px + 5, py, px + 10, py, col);

            canvas.setTextColor(col, COL_BG);
            canvas.setCursor(px + 9, py - 4);
            canvas.printf("T%d", i + 1);
        }
    }

    canvas.setTextColor(COL_MIDGREEN, COL_BG);
    canvas.setCursor(5, 198);
    canvas.printf("SD:%s | SOM:%s | WEB:%d",
                  sdLogger.isReady() ? "OK" : "OFF",
                  cfg.buzzerMuted ? "OF" : "ON",
                  portal.streamClients());

    canvas.drawFastVLine(227, 21, 200, COL_DIMGREEN);

    for (int i = 0; i < RadarLD2450::MAX_TARGETS; i++) {
        int cy = 24 + i * 64;
        const RadarTarget &tgt = radar.target(i);
        bool ign    = isTargetIgnored(tgt);
        bool inZone = isTargetInAlertZone(tgt);
        uint16_t borderCol = ign ? COL_DEADZONE : (inZone ? COL_RED : (tgt.active ? targetCols[i] : COL_DARKGRID));

        canvas.fillRoundRect(231, cy, 86, 58, 3, COL_PANEL);
        canvas.drawRoundRect(231, cy, 86, 58, 3, borderCol);

        canvas.setCursor(236, cy + 5);
        canvas.setTextColor(tgt.active ? borderCol : COL_DIMGREEN, COL_PANEL);
        canvas.printf("ALVO T%d %s", i + 1, ign ? "IGN" : (inZone ? "!" : ""));

        canvas.setTextColor(ign ? COL_DEADZONE : (tgt.active ? COL_TEXT : COL_DARKGRID), COL_PANEL);
        if (tgt.active) {
            float angDisp = cfg.mirrorX ? -tgt.angle_deg : tgt.angle_deg;
            float spdMs   = tgt.speed_cms / 100.0f;
            canvas.setCursor(236, cy + 19);
            canvas.printf("D: %.2f m", tgt.dist_m);
            canvas.setCursor(236, cy + 32);
            canvas.printf("A: %+.0f deg", angDisp);
            canvas.setCursor(236, cy + 45);
            canvas.printf("V: %+.2fm/s", spdMs);
        } else {
            canvas.setCursor(236, cy + 26);
            canvas.print("-- LIVRE --");
        }
    }

    canvas.fillRect(0, 222, 320, 18, COL_PANEL);
    canvas.drawFastHLine(0, 222, 320, COL_DIMGREEN);
    canvas.setTextColor(COL_AMBER, COL_PANEL);
    canvas.setCursor(3, 227);
    canvas.print("[C]Cam [K]Foto [G]Rec [A]Aut [UD/LR]Zon [R]Esc");

    canvas.pushSprite(0, 0);
}

void drawCameraScreen() {
    if (!camera.isReady() || !tftJpgBuf) {
        canvas.fillScreen(COL_BG);
        canvas.setTextColor(COL_RED, COL_BG);
        canvas.setTextSize(2);
        canvas.setCursor(32, 76);
        canvas.print("CAMERA INDISPONIVEL");
        canvas.setTextSize(1);
        canvas.setTextColor(COL_AMBER, COL_BG);
        canvas.setCursor(24, 210);
        canvas.print("[ESC] Menu   [R] Radar");
        canvas.pushSprite(0, 0);
        return;
    }

    size_t jpgLen = 0;
    if (!camera.captureJpegCopy(tftJpgBuf, TFT_JPG_MAX, jpgLen) || jpgLen == 0) {
        return;
    }

    lastJpgBytes = jpgLen;
    canvas.drawJpg(tftJpgBuf, jpgLen, 0, 0);

    camFrameAccum++;
    uint32_t now = millis();
    if (now - camFpsTimerMs >= 1000) {
        camFps = (camFrameAccum * 1000.0f) / static_cast<float>(now - camFpsTimerMs);
        camFrameAccum = 0;
        camFpsTimerMs = now;
    }

    uint16_t hudCol = alertZoneNow ? COL_RED : (alertHoldOn ? COL_AMBER : COL_GREEN);

    constexpr int M_TOP = 24, M_BOT = 216, M_L = 8, M_R = 311, CLEN = 16;
    canvas.drawFastHLine(M_L, M_TOP, CLEN, hudCol);
    canvas.drawFastVLine(M_L, M_TOP, CLEN, hudCol);
    canvas.drawFastHLine(M_R - CLEN, M_TOP, CLEN, hudCol);
    canvas.drawFastVLine(M_R, M_TOP, CLEN, hudCol);
    canvas.drawFastHLine(M_L, M_BOT, CLEN, hudCol);
    canvas.drawFastVLine(M_L, M_BOT - CLEN, CLEN, hudCol);
    canvas.drawFastHLine(M_R - CLEN, M_BOT, CLEN, hudCol);
    canvas.drawFastVLine(M_R, M_BOT - CLEN, CLEN, hudCol);

    uint16_t topBg = alertZoneNow ? 0x4000 : COL_PANEL;
    canvas.fillRect(0, 0, 320, 19, topBg);
    canvas.drawFastHLine(0, 19, 320, hudCol);
    canvas.setTextSize(1);

    if (now < snapFlashUntilMs) {
        canvas.fillCircle(9, 9, 4, COL_CYAN);
    } else if (alertZoneNow && ((now / 350) % 2 == 0)) {
        canvas.fillCircle(9, 9, 4, COL_RED);
    } else {
        canvas.drawCircle(9, 9, 4, hudCol);
    }

    canvas.setTextColor(hudCol, topBg);
    canvas.setCursor(18, 6);
    if (now < snapFlashUntilMs) {
        canvas.setTextColor(COL_CYAN, topBg);
        canvas.printf("SD SALVO #%lu", static_cast<unsigned long>(sdLogger.savedCount()));
    } else if (alertZoneNow) {
        canvas.printf("ALERTA %.2fm", closestValidDistanceM());
    } else if (cameraOpenedByRadar && alertHoldOn) {
        canvas.printf("RET: %lus", remainingHoldSec());
    } else {
        canvas.printf("%s", camera.sensorName());
    }

    canvas.setTextColor(COL_TEXT, topBg);
    canvas.setCursor(102, 6);
    canvas.printf("IP:%s", portal.ipAddress().c_str());

    canvas.setTextColor(COL_AMBER, topBg);
    canvas.setCursor(218, 6);
    canvas.printf("%.0ffp G:%s SD:%lu",
                  camFps,
                  cfg.sdAutoRec ? "1" : "0",
                  static_cast<unsigned long>(sdLogger.savedCount()));

    canvas.fillRect(0, 222, 320, 18, COL_PANEL);
    canvas.drawFastHLine(0, 222, 320, hudCol);
    canvas.setTextColor(COL_AMBER, COL_PANEL);
    canvas.setCursor(3, 227);
    canvas.print("[R]Rad [K]Foto [G]Rec [A]Aut [V]Flp [H]Esp [B]Br");

    canvas.pushSprite(0, 0);
}

void drawWifiScreen() {
    canvas.fillScreen(COL_BG);

    canvas.fillRect(0, 0, 320, 24, COL_PANEL);
    canvas.drawFastHLine(0, 24, 320, COL_GREEN);
    canvas.setTextColor(COL_GREEN, COL_PANEL);
    canvas.setTextSize(1);
    canvas.setCursor(8, 8);
    canvas.print("CONFIGURACAO WI-FI HIBRIDO (STA / HOTSPOT / AP)");

    canvas.fillRoundRect(6, 30, 308, 46, 4, COL_PANEL);
    canvas.drawRoundRect(6, 30, 308, 46, 4, COL_DIMGREEN);
    canvas.setTextColor(COL_TEXT, COL_PANEL);
    canvas.setCursor(12, 36);
    canvas.printf("Modo Ativo : %s%s",
                  portal.isApMode() ? "AP PROPRIO" : "WI-FI LOCAL / CELULAR",
                  portal.isFallbackAp() ? " (Fallback)" : "");
    canvas.setCursor(12, 49);
    canvas.printf("Rede Atual : %s", portal.activeSsid().c_str());
    canvas.setTextColor(COL_GREEN, COL_PANEL);
    canvas.setCursor(12, 62);
    canvas.printf("URL Celular: http://%s  (Stream: %d)",
                  portal.ipAddress().c_str(), portal.streamClients());

    canvas.drawRoundRect(6, 82, 308, 44, 4, (wifiEdit != WifiEditField::NONE) ? COL_AMBER : COL_DIMGREEN);
    canvas.setTextColor(COL_AMBER, COL_BG);
    canvas.setCursor(12, 87);
    if (wifiEdit == WifiEditField::SSID) {
        canvas.print("DIGITANDO SSID (Enter confirma / ESC cancela):");
    } else if (wifiEdit == WifiEditField::PASS) {
        canvas.print("DIGITANDO SENHA (Enter confirma / ESC cancela):");
    } else {
        canvas.print("CREDENCIAIS SALVAS (Wi-Fi Local ou Hotspot):");
    }

    canvas.setTextColor(COL_TEXT, COL_BG);
    canvas.setCursor(12, 100);
    if (wifiEdit == WifiEditField::SSID) {
        canvas.printf("SSID : %s_", inputBuffer.c_str());
    } else {
        canvas.printf("SSID : %s", cfg.wifiSsid.length() ? cfg.wifiSsid.c_str() : "(vazio)");
    }

    canvas.setCursor(12, 113);
    if (wifiEdit == WifiEditField::PASS) {
        canvas.printf("SENHA: %s_", inputBuffer.c_str());
    } else {
        canvas.printf("SENHA: %s", cfg.wifiPass.length() ? "******** (salva)" : "(vazia)");
    }

    canvas.drawRoundRect(6, 132, 308, 66, 4, COL_DARKGRID);
    canvas.setTextColor(COL_MIDGREEN, COL_BG);
    canvas.setCursor(12, 137);
    if (scannedCount == 0) {
        canvas.print("Pressione [F] para buscar redes 2.4 GHz proximas.");
        canvas.setCursor(12, 154);
        canvas.setTextColor(COL_TEXT, COL_BG);
        canvas.printf("Modo AP -> Rede: %s", AP_MODE_SSID);
        canvas.setCursor(12, 168);
        canvas.printf("Senha AP: %s | IP: 192.168.4.1", AP_MODE_PASSWORD);
    } else {
        canvas.print("REDES 2.4 GHz (aperte 1 a 5 para escolher):");
        canvas.setTextColor(COL_TEXT, COL_BG);
        for (int i = 0; i < scannedCount; i++) {
            canvas.setCursor(12, 149 + i * 10);
            canvas.printf("[%d] %-24.24s (%ddBm)", i + 1, scannedSsids[i].c_str(), scannedRssi[i]);
        }
    }

    canvas.setTextColor(COL_AMBER, COL_BG);
    canvas.setCursor(8, 204);
    canvas.print(wifiMsg);

    canvas.fillRect(0, 220, 320, 20, COL_PANEL);
    canvas.drawFastHLine(0, 220, 320, COL_DIMGREEN);
    canvas.setTextColor(COL_AMBER, COL_PANEL);
    canvas.setCursor(4, 226);
    canvas.print("[F]Scan [S]SSID [P]Pass [C]Conectar [A]AP [ESC]Men");

    canvas.pushSprite(0, 0);
    updateBaseOled();
}

void scanNearbyWifi() {
    wifiMsg = "Buscando redes Wi-Fi 2.4 GHz...";
    drawWifiScreen();

    if (portal.isApMode()) {
        WiFi.mode(WIFI_AP_STA);
        delay(100);
    }
    int n = WiFi.scanNetworks();
    scannedCount = 0;
    if (n > 0) {
        for (int i = 0; i < n && scannedCount < MAX_SCAN_NETS; i++) {
            String s = WiFi.SSID(i);
            if (s.length() == 0) continue;
            scannedSsids[scannedCount] = s;
            scannedRssi[scannedCount]  = WiFi.RSSI(i);
            scannedCount++;
        }
        wifiMsg = "Redes encontradas! Aperte 1-5 e depois [P] Senha.";
    } else {
        wifiMsg = "Nenhuma rede 2.4 GHz encontrada.";
    }
    WiFi.scanDelete();
    beep(2100, 40);
    drawWifiScreen();
}

void executeMenuAction() {
    beep(2200, 60);
    switch (selectedMenu) {
        case 0:
            currentScreen = AppScreen::RADAR;
            cameraOpenedByRadar = false;
            radar.clearTrails();
            drawRadarScreen();
            updateBaseOled();
            break;
        case 1:
            currentScreen = AppScreen::CAMERA;
            cameraOpenedByRadar = false;
            camFrameAccum = 0;
            camFpsTimerMs = millis();
            drawCameraScreen();
            updateBaseOled();
            break;
        case 2:
            currentScreen = AppScreen::WIFI;
            wifiEdit = WifiEditField::NONE;
            drawWifiScreen();
            break;
        case 3:
            beep(1500, 70);
            delay(90);
            beep(2400, 100);
            scanI2C();
            if (!sdLogger.isReady()) {
                sdLogger.begin();
            }
            if (sdLogger.isReady()) {
                bool ok = captureSnapshotToSd("TESTE");
                statusMessage = ok ? ("SD OK! Foto teste: " + sdLogger.lastFile())
                                   : "SD pronto, mas falha ao gravar teste.";
            } else {
                statusMessage = "Cartao SD ausente no slot da placa Sense.";
            }
            drawMenuScreen();
            break;
    }
}

void handleMenuKey(uint8_t key) {
    if (key == CardKBKey::UP) {
        selectedMenu = (selectedMenu - 1 + MENU_COUNT) % MENU_COUNT;
        beep(1600, 20);
        drawMenuScreen();
    } else if (key == CardKBKey::DOWN) {
        selectedMenu = (selectedMenu + 1) % MENU_COUNT;
        beep(1400, 20);
        drawMenuScreen();
    } else if (key == CardKBKey::ENTER) {
        executeMenuAction();
    } else if (key == '1' || key == '2' || key == '3' || key == '4') {
        selectedMenu = key - '1';
        executeMenuAction();
    }
}

void handleRadarKey(uint8_t key) {
    bool changed = false;

    if (key == CardKBKey::ESC) {
        currentScreen = AppScreen::MENU;
        cameraOpenedByRadar = false;
        statusMessage = "Retornou do Radar Militar.";
        beep(1200, 40);
        drawMenuScreen();
        return;
    } else if (key == 'c' || key == 'C') {
        currentScreen = AppScreen::CAMERA;
        cameraOpenedByRadar = false;
        camFrameAccum = 0;
        camFpsTimerMs = millis();
        beep(2100, 35);
    } else if (key == 'k' || key == 'K' || key == ' ') {
        bool ok = captureSnapshotToSd("MANUAL");
        beep(ok ? 2800 : 800, 50);
    } else if (key == 'g' || key == 'G') {
        cfg.sdAutoRec = !cfg.sdAutoRec;
        changed = true;
        beep(cfg.sdAutoRec ? 2300 : 1100, 35);
    } else if (key == 'a' || key == 'A') {
        cfg.autoCamEnabled = !cfg.autoCamEnabled;
        changed = true;
        beep(cfg.autoCamEnabled ? 2200 : 1200, 35);
    } else if (key == CardKBKey::UP || key == '+' || key == '=') {
        cfg.alertDistM = fminf(cfg.radarScaleM, cfg.alertDistM + 0.5f);
        changed = true;
        beep(1900, 25);
    } else if (key == CardKBKey::DOWN || key == '-') {
        cfg.alertDistM = fmaxf(0.5f, cfg.alertDistM - 0.5f);
        changed = true;
        beep(1400, 25);
    } else if (key == CardKBKey::RIGHT || key == ']') {
        cfg.alertMinDistM += 0.25f;
        changed = true;
        beep(2100, 20);
    } else if (key == CardKBKey::LEFT || key == '[') {
        cfg.alertMinDistM -= 0.25f;
        changed = true;
        beep(1300, 20);
    } else if (key == 'm' || key == 'M') {
        cfg.buzzerMuted = !cfg.buzzerMuted;
        changed = true;
        if (!cfg.buzzerMuted) beep(2000, 40);
    } else if (key == 'x' || key == 'X') {
        cfg.mirrorX = !cfg.mirrorX;
        radar.clearTrails();
        changed = true;
        beep(1700, 30);
    } else if (key == 'r' || key == 'R') {
        if (cfg.radarScaleM < 4.0f) cfg.radarScaleM = 6.0f;
        else if (cfg.radarScaleM < 7.0f) cfg.radarScaleM = 8.0f;
        else cfg.radarScaleM = 3.0f;
        radar.clearTrails();
        changed = true;
        beep(1800, 30);
    }

    if (changed) {
        SettingsStore::clamp(cfg);
        store.save(cfg);
    }
}

void handleCameraKey(uint8_t key) {
    if (key == CardKBKey::ESC) {
        currentScreen = AppScreen::MENU;
        cameraOpenedByRadar = false;
        statusMessage = "Retornou da Camera OV3660.";
        beep(1200, 40);
        drawMenuScreen();
    } else if (key == 'r' || key == 'R') {
        currentScreen = AppScreen::RADAR;
        cameraOpenedByRadar = false;
        radar.clearTrails();
        beep(1700, 35);
    } else if (key == 'k' || key == 'K' || key == ' ') {
        bool ok = captureSnapshotToSd("MANUAL");
        beep(ok ? 2800 : 800, 50);
    } else if (key == 'g' || key == 'G') {
        cfg.sdAutoRec = !cfg.sdAutoRec;
        store.save(cfg);
        beep(cfg.sdAutoRec ? 2300 : 1100, 35);
    } else if (key == 'a' || key == 'A') {
        cfg.autoCamEnabled = !cfg.autoCamEnabled;
        if (!cfg.autoCamEnabled) cameraOpenedByRadar = false;
        store.save(cfg);
        beep(cfg.autoCamEnabled ? 2200 : 1200, 35);
    } else if (key == 'v' || key == 'V') {
        camera.toggleVFlip();
        beep(1900, 25);
    } else if (key == 'h' || key == 'H') {
        camera.toggleHMirror();
        beep(1900, 25);
    } else if (key == 'b' || key == 'B') {
        camera.cycleBrightness();
        beep(2100, 25);
    } else if (key == 'm' || key == 'M') {
        cfg.buzzerMuted = !cfg.buzzerMuted;
        store.save(cfg);
        if (!cfg.buzzerMuted) beep(2000, 40);
    }
}

void handleWifiKey(uint8_t key) {
    if (wifiEdit != WifiEditField::NONE) {
        if (key == CardKBKey::ESC) {
            wifiEdit = WifiEditField::NONE;
            inputBuffer = "";
            wifiMsg = "Edicao cancelada.";
            beep(1000, 25);
        } else if (key == CardKBKey::ENTER) {
            if (wifiEdit == WifiEditField::SSID) {
                cfg.wifiSsid = inputBuffer;
                wifiMsg = "SSID salvo! Aperte [P] Senha ou [C] Conectar.";
            } else if (wifiEdit == WifiEditField::PASS) {
                cfg.wifiPass = inputBuffer;
                wifiMsg = "Senha salva! Aperte [C] para conectar.";
            }
            store.save(cfg);
            wifiEdit = WifiEditField::NONE;
            inputBuffer = "";
            beep(2200, 50);
        } else if (key == CardKBKey::BACKSPACE || key == CardKBKey::DEL) {
            if (inputBuffer.length() > 0) inputBuffer.remove(inputBuffer.length() - 1);
            beep(900, 15);
        } else if (key >= 0x20 && key <= 0x7E) {
            if (inputBuffer.length() < 48) inputBuffer += static_cast<char>(key);
            beep(2400, 10);
        }
        drawWifiScreen();
        return;
    }

    if (key == CardKBKey::ESC) {
        currentScreen = AppScreen::MENU;
        statusMessage = "Rede ativa: http://" + portal.ipAddress();
        beep(1200, 40);
        drawMenuScreen();
        return;
    } else if (key == 'f' || key == 'F') {
        scanNearbyWifi();
        return;
    } else if (key == 's' || key == 'S') {
        wifiEdit = WifiEditField::SSID;
        inputBuffer = cfg.wifiSsid;
        wifiMsg = "Digite o nome do Wi-Fi ou Hotspot e aperte Enter.";
        beep(1800, 25);
    } else if (key == 'p' || key == 'P') {
        wifiEdit = WifiEditField::PASS;
        inputBuffer = "";
        wifiMsg = "Digite a senha do Wi-Fi e aperte Enter.";
        beep(1800, 25);
    } else if (key == 'c' || key == 'C') {
        if (cfg.wifiSsid.length() == 0) {
            wifiMsg = "Defina o SSID primeiro ([F] ou [S]).";
            beep(900, 60);
        } else {
            cfg.useApMode = false;
            store.save(cfg);
            wifiMsg = "Conectando em " + cfg.wifiSsid + "...";
            drawWifiScreen();
            bool ok = portal.startWiFi(cfg);
            if (ok) syncNtpIfSta();
            wifiMsg = ok ? ("Conectado! Abra http://" + portal.ipAddress())
                         : "Falha no STA! Ativado AP 192.168.4.1";
            beep(ok ? 2400 : 1000, 80);
        }
    } else if (key == 'a' || key == 'A') {
        cfg.useApMode = true;
        store.save(cfg);
        wifiMsg = "Ativando Modo AP proprio...";
        drawWifiScreen();
        portal.startWiFi(cfg);
        wifiMsg = "Modo AP ativo! Conecte o celular em " + String(AP_MODE_SSID);
        beep(2000, 60);
    } else if (key >= '1' && key <= '5') {
        int idx = key - '1';
        if (idx < scannedCount) {
            cfg.wifiSsid = scannedSsids[idx];
            store.save(cfg);
            wifiMsg = "Rede [" + cfg.wifiSsid + "] escolhida! Aperte [P] Senha.";
            beep(2100, 35);
        }
    }
    drawWifiScreen();
}

void applyWebConfigIfNeeded() {
    WebConfigPatch p;
    if (!portal.consumePendingConfig(p)) return;

    if (p.hasScale) cfg.radarScaleM   = p.scaleM;
    if (p.hasMax)   cfg.alertDistM    = p.maxM;
    if (p.hasMin)   cfg.alertMinDistM = p.minM;
    if (p.hasAuto) {
        cfg.autoCamEnabled = p.autoCam;
        if (!cfg.autoCamEnabled) cameraOpenedByRadar = false;
    }
    if (p.hasMute)   cfg.buzzerMuted = p.mute;
    if (p.hasMirror) {
        cfg.mirrorX = p.mirrorX;
        radar.clearTrails();
    }

    SettingsStore::clamp(cfg);
    store.save(cfg);
    beep(2000, 25);
    if (currentScreen == AppScreen::MENU) drawMenuScreen();
    updateBaseOled();
}

void setup() {
    Serial.begin(115200);
    delay(800);
    Serial.println("\n==========================================");
    Serial.printf(" %s (%s)\n", FW_PROJECT_NAME, FW_VERSION);
    Serial.println("==========================================");

    store.load(cfg);

    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    Wire.setClock(I2C_CLOCK_HZ);
    scanI2C();
    keyboard.begin(Wire, ADDR_CARDKB);

#if USE_EXPANSION_BASE
    pinMode(PIN_BUZZER, OUTPUT);
    oledReady = baseOled.begin(SSD1306_SWITCHCAPVCC, ADDR_OLED);
#endif

    radar.begin(Serial1, PIN_RADAR_RX, PIN_RADAR_TX, RADAR_BAUD);

    if (camera.begin()) {
        Serial.printf("[Camera] %s pronta (PSRAM livre: %u KB)\n",
                      camera.sensorName(), ESP.getFreePsram() / 1024);
    } else {
        Serial.printf("[Camera] ERRO: 0x%X\n", camera.lastError());
    }

    tftJpgBuf = static_cast<uint8_t *>(ps_malloc(TFT_JPG_MAX));
    if (!tftJpgBuf) {
        tftJpgBuf = static_cast<uint8_t *>(malloc(TFT_JPG_MAX));
    }

    // Inicia MicroSD da placa Sense ANTES do TFT no barramento SPI compartilhado
    sdLogger.begin();

    tft.init();
    tft.setRotation(1);
    tft.setColorDepth(16);
    canvas.setPsram(true);
    canvas.setColorDepth(16);
    canvas.createSprite(320, 240);

    canvas.fillScreen(COL_BG);
    canvas.setTextColor(COL_GREEN, COL_BG);
    canvas.setTextSize(2);
    canvas.setCursor(44, 88);
    canvas.print("SOPHIA SENTRY");
    canvas.setTextSize(1);
    canvas.setTextColor(COL_AMBER, COL_BG);
    canvas.setCursor(42, 122);
    canvas.print("Iniciando Wi-Fi, SD e Servidores...");
    canvas.pushSprite(0, 0);

    portal.init(&camera);
    portal.startWiFi(cfg);
    syncNtpIfSta();
    pushPortalTelemetry();

    beep(1800, 60);
    drawMenuScreen();
}

void loop() {
    applyWebConfigIfNeeded();

    bool newRadarFrame = radar.update();
    if (newRadarFrame) {
        bool hit = false;
        for (int i = 0; i < RadarLD2450::MAX_TARGETS; i++) {
            if (isTargetInAlertZone(radar.target(i))) {
                hit = true;
                break;
            }
        }
        alertZoneNow = hit;
        if (alertZoneNow) {
            lastAlertMs = millis();
        }
        pushPortalTelemetry();
    }
    alertHoldOn = (lastAlertMs > 0) && ((millis() - lastAlertMs) < (cfg.alertHoldSec * 1000UL));

    // Gatilho automatico Radar -> Camera -> Radar
    if (cfg.autoCamEnabled && camera.isReady()) {
        if (currentScreen == AppScreen::RADAR && alertZoneNow) {
            currentScreen = AppScreen::CAMERA;
            cameraOpenedByRadar = true;
            camFrameAccum = 0;
            camFpsTimerMs = millis();
            beep(2600, 75);
        } else if (currentScreen == AppScreen::CAMERA && cameraOpenedByRadar && !alertZoneNow && !alertHoldOn) {
            currentScreen = AppScreen::RADAR;
            cameraOpenedByRadar = false;
            radar.clearTrails();
            beep(1300, 45);
        }
    }

    // Captura automatica de fotos no MicroSD durante presenca na zona
    if (cfg.sdAutoRec && sdLogger.isReady() && alertZoneNow &&
        (currentScreen == AppScreen::RADAR || currentScreen == AppScreen::CAMERA)) {
        if (millis() - lastAutoSnapMs >= AUTO_SNAP_INTERVAL_MS) {
            lastAutoSnapMs = millis();
            captureSnapshotToSd("ALERTA");
        }
    }

    // Alerta sonoro cadenciado
    if ((currentScreen == AppScreen::RADAR || currentScreen == AppScreen::CAMERA) &&
        alertZoneNow && !cfg.buzzerMuted) {
        if (millis() - lastSonarBeep >= 850) {
            lastSonarBeep = millis();
            beep(2450, 40);
        }
    }

    // Leitura do CardKB
    static uint32_t lastKeyPoll = 0;
    if (millis() - lastKeyPoll >= 35) {
        lastKeyPoll = millis();
        uint8_t key = keyboard.readKey();
        if (key != CardKBKey::NONE) {
            lastKeyHex = key;
            if (currentScreen == AppScreen::MENU) handleMenuKey(key);
            else if (currentScreen == AppScreen::RADAR) handleRadarKey(key);
            else if (currentScreen == AppScreen::CAMERA) handleCameraKey(key);
            else handleWifiKey(key);
        }
    }

    // Renderizacao da tela ativa
    static uint32_t lastRadarDraw = 0;
    static uint32_t lastCamDraw   = 0;
    if (currentScreen == AppScreen::RADAR && (millis() - lastRadarDraw >= 50)) {
        lastRadarDraw = millis();
        sweepDeg += sweepDir;
        if (sweepDeg >= 60.0f) { sweepDeg = 60.0f; sweepDir = -fabsf(sweepDir); }
        else if (sweepDeg <= -60.0f) { sweepDeg = -60.0f; sweepDir = fabsf(sweepDir); }
        drawRadarScreen();
    } else if (currentScreen == AppScreen::CAMERA) {
        uint32_t camInterval = (portal.streamClients() > 0) ? 80 : 45;
        if (millis() - lastCamDraw >= camInterval) {
            lastCamDraw = millis();
            drawCameraScreen();
        }
    }

    // Atualizacao do OLED da Base e telemetria periodica
    static uint32_t lastAuxUpdate = 0;
    if (millis() - lastAuxUpdate >= 300) {
        lastAuxUpdate = millis();
        pushPortalTelemetry();
        updateBaseOled();
    }
}