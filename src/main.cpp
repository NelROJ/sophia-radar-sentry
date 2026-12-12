#include <Arduino.h>
#include <Wire.h>
#include <math.h>
#include "board_config.h"
#include "display_config.h"
#include "cardkb.h"
#include "radar_ld2450.h"
#include "camera_ov3660.h"

#if USE_EXPANSION_BASE
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
Adafruit_SSD1306 baseOled(128, 64, &Wire, -1);
bool oledReady = false;
#endif

LGFX_ST7789 tft;
LGFX_Sprite canvas(&tft); // Buffer completo 320x240 na PSRAM (zero flicker)
CardKB      keyboard;
RadarLD2450 radar;
CameraOV3660 camera;

// Paleta tatica militar (RGB565)
constexpr uint16_t COL_BG        = 0x0020; // Preto esverdeado escuro
constexpr uint16_t COL_PANEL     = 0x0102; // Painel escuro
constexpr uint16_t COL_GREEN     = 0x07E0; // Verde fosforescente
constexpr uint16_t COL_MIDGREEN  = 0x0520; // Verde medio
constexpr uint16_t COL_DIMGREEN  = 0x02A0; // Verde grade/borda
constexpr uint16_t COL_DARKGRID  = 0x0180; // Grade sutil
constexpr uint16_t COL_AMBER     = 0xFD20; // Alerta ambar
constexpr uint16_t COL_RED       = 0xF800; // Alerta vermelho
constexpr uint16_t COL_CYAN      = 0x07FF; // Alvo 2
constexpr uint16_t COL_YELLOW    = 0xFFE0; // Alvo 3
constexpr uint16_t COL_TEXT      = 0xDEFB; // Branco suave

enum class AppScreen {
    MENU,
    RADAR,
    CAMERA
};

AppScreen currentScreen = AppScreen::MENU;

const char *MENU_ITEMS[] = {
    "1. RADAR MILITAR  [ATIVO]",
    "2. CAMERA OV3660  [ATIVO]",
    "3. REDE WI-FI/AP  [FASE 4]",
    "4. TESTE BUZZER / HARDWARE"
};
constexpr int MENU_COUNT = sizeof(MENU_ITEMS) / sizeof(MENU_ITEMS[0]);

int     selectedMenu  = 0;
String  inputBuffer   = "";
uint8_t lastKeyHex    = 0x00;
String  statusMessage = "Enter no item 1 (Radar) ou 2 (Camera).";

// === Parametros do Radar e Gatilho da Camera ===
float    radarScaleM         = 6.0f;  // Escala visual: 3m, 6m ou 8m (tecla R)
float    alertDistM          = 3.0f;  // Zona de disparo da camera (setas / + -)
uint32_t alertHoldSec        = 15;    // Tempo de retencao da camera apos deteccao (s)
bool     buzzerMuted         = false; // Tecla M
bool     mirrorX             = false; // Tecla X (espelha radar esquerda/direita)
bool     autoCamEnabled      = true;  // Tecla A (disparo automatico da camera)
bool     cameraOpenedByRadar = false; // Controla retorno automatico ao Radar

float    sweepDeg       = -60.0f;
float    sweepDir       = 3.5f;
bool     alertZoneNow   = false;
bool     alertHoldOn    = false;
uint32_t lastAlertMs    = 0;
uint32_t lastSonarBeep  = 0;

// Telemetria da camera
float    camFps         = 0.0f;
uint32_t camFrameAccum  = 0;
uint32_t camFpsTimerMs  = 0;
size_t   lastJpgBytes   = 0;

// Geometria do setor de radar na tela 320x240
constexpr int RADAR_CX = 114;
constexpr int RADAR_CY = 188;
constexpr int RADAR_R  = 126;

uint32_t remainingHoldSec() {
    if (!alertHoldOn || lastAlertMs == 0) return 0;
    uint32_t elapsed = (millis() - lastAlertMs) / 1000UL;
    return (elapsed < alertHoldSec) ? (alertHoldSec - elapsed) : 0;
}

void beep(uint16_t freq = 1800, uint16_t ms = 40) {
#if USE_EXPANSION_BASE
    if (!buzzerMuted) {
        tone(PIN_BUZZER, freq, ms);
    }
#else
    (void)freq;
    (void)ms;
#endif
}

void scanI2C() {
    Serial.println("\n[I2C] Escaneando barramento...");
    uint8_t found = 0;
    for (uint8_t addr = 1; addr < 127; addr++) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() == 0) {
            Serial.printf("  -> Dispositivo em 0x%02X", addr);
            if (addr == ADDR_CARDKB) Serial.print(" (M5Stack Unit CardKB)");
            else if (addr == ADDR_OLED) Serial.print(" (Base OLED 0.96\")");
            else if (addr == ADDR_RTC) Serial.print(" (Base RTC PCF8563)");
            Serial.println();
            found++;
        }
    }
    if (found == 0) Serial.println("  -> Nenhum dispositivo I2C detectado.");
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

void updateBaseOled() {
#if USE_EXPANSION_BASE
    if (!oledReady) return;
    baseOled.clearDisplay();
    baseOled.setTextColor(SSD1306_WHITE);
    baseOled.setTextSize(1);

    baseOled.setCursor(0, 0);
    baseOled.println("SOPHIA RADAR SENTRY");
    baseOled.drawFastHLine(0, 10, 128, SSD1306_WHITE);

    if (currentScreen == AppScreen::MENU) {
        baseOled.setCursor(0, 14);
        baseOled.printf("Radar : %s\n", radar.isConnected() ? "ONLINE" : "AGUARD.");
        baseOled.printf("Camera: %s\n", camera.sensorName());
        baseOled.printf("CardKB: %s\n", keyboard.isPresent() ? "OK (0x5F)" : "OFF");
        baseOled.printf("PSRAM : %u KB\n", ESP.getFreePsram() / 1024);
        baseOled.setCursor(0, 55);
        baseOled.print("FASE 3 - PRONTO");
    } else if (currentScreen == AppScreen::RADAR) {
        baseOled.setCursor(0, 14);
        baseOled.printf("MODO  : RADAR %s\n", autoCamEnabled ? "[AUTO]" : "[MAN]");
        baseOled.printf("ALVOS : %d | Z:%.1fm\n", radar.activeCount(), alertDistM);
        if (radar.activeCount() > 0) {
            baseOled.printf("PROX. : %.2f m\n", radar.closestDistanceM());
        } else {
            baseOled.println("PROX. : ---");
        }
        baseOled.printf("SOM:%s  PKT:%lu\n", buzzerMuted ? "OFF" : "ON ", radar.frameCount());

        baseOled.setCursor(0, 54);
        if (alertZoneNow) {
            baseOled.print(">> ALERTA PRESENCA <<");
        } else if (alertHoldOn) {
            baseOled.printf("RETENCAO: %lus", remainingHoldSec());
        } else {
            baseOled.print("PERIMETRO SEGURO");
        }
    } else {
        baseOled.setCursor(0, 14);
        baseOled.printf("MODO  : CAM %s\n", cameraOpenedByRadar ? "[AUTO]" : "[MAN]");
        baseOled.printf("SENSOR: %s %.1ffps\n", camera.sensorName(), camFps);
        if (radar.activeCount() > 0) {
            baseOled.printf("ALVO  : %.2fm (%d)\n", radar.closestDistanceM(), radar.activeCount());
        } else {
            baseOled.println("ALVO  : LIVRE");
        }
        baseOled.printf("JPG:%uB  BRIL:%+d\n", static_cast<unsigned>(lastJpgBytes), camera.brightness());

        baseOled.setCursor(0, 54);
        if (alertZoneNow) {
            baseOled.print(">> GRAV/ALERTA ATIVO");
        } else if (cameraOpenedByRadar && alertHoldOn) {
            baseOled.printf("VOLTA RADAR EM %lus", remainingHoldSec());
        } else {
            baseOled.print("PREVIEW AO VIVO");
        }
    }
    baseOled.display();
#endif
}

void drawMenuScreen() {
    canvas.fillScreen(COL_BG);

    // Cabecalho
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

    // Barra de telemetria de hardware
    canvas.setTextColor(COL_TEXT, COL_BG);
    canvas.setCursor(8, 38);
    canvas.printf("Radar:%s | Cam:%s | KB:%s | PSRAM:%uK",
                  radar.isConnected() ? "ON" : "OFF",
                  camera.sensorName(),
                  keyboard.isPresent() ? "OK" : "OFF",
                  ESP.getFreePsram() / 1024);
    canvas.drawFastHLine(0, 52, 320, COL_DIMGREEN);

    // Menu tatico
    for (int i = 0; i < MENU_COUNT; i++) {
        int y = 60 + i * 24;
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

    // Console CardKB
    canvas.drawRoundRect(8, 162, 304, 52, 4, COL_DIMGREEN);
    canvas.setTextColor(COL_GREEN, COL_BG);
    canvas.setCursor(14, 168);
    canvas.printf("CONSOLE CARDKB (AutoCam: %s | Ult: 0x%02X)",
                  autoCamEnabled ? "ON" : "OFF", lastKeyHex);

    canvas.setTextColor(COL_TEXT, COL_BG);
    canvas.setCursor(14, 184);
    canvas.print("> ");
    String visible = inputBuffer;
    if (visible.length() > 42) visible = visible.substring(visible.length() - 42);
    canvas.print(visible);
    canvas.print("_");

    // Rodape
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

    // 1. Cabecalho tatico superior
    uint16_t hdrBg = alertZoneNow ? 0x4000 : COL_PANEL;
    canvas.fillRect(0, 0, 320, 20, hdrBg);
    canvas.drawFastHLine(0, 20, 320, alertZoneNow ? COL_RED : COL_GREEN);

    canvas.setTextSize(1);
    canvas.setTextColor(alertZoneNow ? COL_RED : COL_GREEN, hdrBg);
    canvas.setCursor(6, 6);
    canvas.print("RADAR 24GHz");

    canvas.setTextColor(COL_TEXT, hdrBg);
    canvas.setCursor(80, 6);
    canvas.printf("Z:%.1fm AUTO:%s SOM:%s",
                  alertDistM,
                  autoCamEnabled ? "ON " : "OFF",
                  buzzerMuted ? "OFF" : "ON ");

    canvas.setTextColor(radar.isConnected() ? COL_GREEN : COL_RED, hdrBg);
    canvas.setCursor(280, 6);
    canvas.print(radar.isConnected() ? "LINK" : "NO RX");

    // 2. Faixa de status tatico
    canvas.fillRoundRect(4, 24, 220, 18, 3, COL_PANEL);
    canvas.drawRoundRect(4, 24, 220, 18, 3, alertZoneNow ? COL_RED : COL_DIMGREEN);
    canvas.setCursor(10, 29);
    if (!radar.isConnected()) {
        canvas.setTextColor(COL_RED, COL_PANEL);
        canvas.print("SEM SINAL RADAR (Verif. 5V/TX/RX)");
    } else if (alertZoneNow) {
        canvas.setTextColor(COL_RED, COL_PANEL);
        canvas.printf("ALERTA! ALVO A %.2fm (CAM READY)", radar.closestDistanceM());
    } else if (alertHoldOn) {
        canvas.setTextColor(COL_AMBER, COL_PANEL);
        canvas.printf("RETENCAO ATIVA: %lus", remainingHoldSec());
    } else {
        canvas.setTextColor(COL_GREEN, COL_PANEL);
        canvas.printf("VARREDURA %.0fm | ALVOS: %d", radarScaleM, radar.activeCount());
    }

    // 3. Grade polar militar (-60 a +60 graus)
    const int rings = 4;
    for (int r = 1; r <= rings; r++) {
        float radPx = (static_cast<float>(RADAR_R) * r) / rings;
        drawSectorArc(radPx, -60.0f, 60.0f, (r == rings) ? COL_DIMGREEN : COL_DARKGRID, false);

        float distLabel = (radarScaleM * r) / rings;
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

    // Arco tracejado da Zona de Disparo
    if (alertDistM <= radarScaleM) {
        float alertR = (alertDistM / radarScaleM) * RADAR_R;
        drawSectorArc(alertR, -60.0f, 60.0f, alertZoneNow ? COL_RED : COL_AMBER, true);
    }

    // 4. Feixe de varredura animado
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

    // 5. Alvos (T1, T2, T3) e rastros
    const uint16_t targetCols[3] = {COL_GREEN, COL_CYAN, COL_YELLOW};
    const float maxMm = radarScaleM * 1000.0f;
    const float scalePxPerMm = static_cast<float>(RADAR_R) / maxMm;

    for (int i = 0; i < RadarLD2450::MAX_TARGETS; i++) {
        for (int k = RadarLD2450::TRAIL_LEN - 1; k >= 1; k--) {
            const TrailPoint &pt = radar.trail(i, k);
            if (!pt.valid) continue;
            float xe = mirrorX ? -static_cast<float>(pt.x_mm) : static_cast<float>(pt.x_mm);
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

        float xe = mirrorX ? -static_cast<float>(tgt.x_mm) : static_cast<float>(tgt.x_mm);
        float ye = static_cast<float>(tgt.y_mm);
        float d  = sqrtf(xe * xe + ye * ye);
        if (d > maxMm && d > 1.0f) {
            xe *= (maxMm / d);
            ye *= (maxMm / d);
        }

        int px = constrain(RADAR_CX + static_cast<int>(roundf(xe * scalePxPerMm)), 8, 220);
        int py = constrain(RADAR_CY - static_cast<int>(roundf(ye * scalePxPerMm)), 60, RADAR_CY - 2);

        bool inZone = (tgt.dist_m <= alertDistM);
        uint16_t col = inZone ? COL_RED : targetCols[i];

        canvas.fillCircle(px, py, 4, col);
        canvas.drawCircle(px, py, 7, col);
        canvas.drawLine(px - 10, py, px - 5, py, col);
        canvas.drawLine(px + 5, py, px + 10, py, col);

        canvas.setTextColor(col, COL_BG);
        canvas.setCursor(px + 9, py - 4);
        canvas.printf("T%d", i + 1);
    }

    canvas.setTextColor(COL_MIDGREEN, COL_BG);
    canvas.setCursor(6, 198);
    canvas.printf("CAM:%s | EIXO X:%s | PKT:%lu",
                  camera.sensorName(), mirrorX ? "INV" : "NOR", radar.frameCount());

    // 6. Painel lateral direito (Telemetria)
    canvas.drawFastVLine(227, 21, 200, COL_DIMGREEN);

    for (int i = 0; i < RadarLD2450::MAX_TARGETS; i++) {
        int cy = 24 + i * 64;
        const RadarTarget &tgt = radar.target(i);
        bool inZone = tgt.active && (tgt.dist_m <= alertDistM);
        uint16_t borderCol = inZone ? COL_RED : (tgt.active ? targetCols[i] : COL_DARKGRID);

        canvas.fillRoundRect(231, cy, 86, 58, 3, COL_PANEL);
        canvas.drawRoundRect(231, cy, 86, 58, 3, borderCol);

        canvas.setCursor(236, cy + 5);
        canvas.setTextColor(tgt.active ? borderCol : COL_DIMGREEN, COL_PANEL);
        canvas.printf("ALVO T%d %s", i + 1, inZone ? "!" : "");

        canvas.setTextColor(tgt.active ? COL_TEXT : COL_DARKGRID, COL_PANEL);
        if (tgt.active) {
            float angDisp = mirrorX ? -tgt.angle_deg : tgt.angle_deg;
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

    // 7. Rodape de atalhos
    canvas.fillRect(0, 222, 320, 18, COL_PANEL);
    canvas.drawFastHLine(0, 222, 320, COL_DIMGREEN);
    canvas.setTextColor(COL_AMBER, COL_PANEL);
    canvas.setCursor(4, 227);
    canvas.print("[C]Cam [A]Auto [+/-]Zon [R]Esc [M]Som [X]Inv");

    canvas.pushSprite(0, 0);
}

void drawCameraScreen() {
    if (!camera.isReady()) {
        canvas.fillScreen(COL_BG);
        canvas.setTextColor(COL_RED, COL_BG);
        canvas.setTextSize(2);
        canvas.setCursor(32, 76);
        canvas.print("CAMERA INDISPONIVEL");
        canvas.setTextSize(1);
        canvas.setTextColor(COL_TEXT, COL_BG);
        canvas.setCursor(24, 112);
        canvas.printf("Erro esp_camera_init: 0x%X", camera.lastError());
        canvas.setCursor(24, 130);
        canvas.print("Verifique encaixe B2B da placa Sense e cabo flat.");
        canvas.setTextColor(COL_AMBER, COL_BG);
        canvas.setCursor(24, 210);
        canvas.print("[ESC] Voltar ao Menu   [R] Voltar ao Radar");
        canvas.pushSprite(0, 0);
        return;
    }

    camera_fb_t *fb = camera.capture();
    if (!fb) return;

    lastJpgBytes = fb->len;
    // Decodifica o JPEG 320x240 diretamente no sprite da PSRAM
    canvas.drawJpg(fb->buf, fb->len, 0, 0);
    camera.release(fb);

    // Calcula FPS real a cada 1 segundo
    camFrameAccum++;
    uint32_t now = millis();
    if (now - camFpsTimerMs >= 1000) {
        camFps = (camFrameAccum * 1000.0f) / static_cast<float>(now - camFpsTimerMs);
        camFrameAccum = 0;
        camFpsTimerMs = now;
    }

    // === HUD Tatico sobre a imagem da camera ===
    uint16_t hudCol = alertZoneNow ? COL_RED : (alertHoldOn ? COL_AMBER : COL_GREEN);

    // Cantoneiras de mira (viewfinder)
    constexpr int M_TOP = 24;
    constexpr int M_BOT = 216;
    constexpr int M_L   = 8;
    constexpr int M_R   = 311;
    constexpr int CLEN  = 16;
    // Superior esquerdo
    canvas.drawFastHLine(M_L, M_TOP, CLEN, hudCol);
    canvas.drawFastVLine(M_L, M_TOP, CLEN, hudCol);
    // Superior direito
    canvas.drawFastHLine(M_R - CLEN, M_TOP, CLEN, hudCol);
    canvas.drawFastVLine(M_R, M_TOP, CLEN, hudCol);
    // Inferior esquerdo
    canvas.drawFastHLine(M_L, M_BOT, CLEN, hudCol);
    canvas.drawFastVLine(M_L, M_BOT - CLEN, CLEN, hudCol);
    // Inferior direito
    canvas.drawFastHLine(M_R - CLEN, M_BOT, CLEN, hudCol);
    canvas.drawFastVLine(M_R, M_BOT - CLEN, CLEN, hudCol);

    // Barra superior de telemetria
    uint16_t topBg = alertZoneNow ? 0x4000 : COL_PANEL;
    canvas.fillRect(0, 0, 320, 19, topBg);
    canvas.drawFastHLine(0, 19, 320, hudCol);
    canvas.setTextSize(1);

    // Indicador pulsante quando em alerta de presenca
    if (alertZoneNow && ((now / 350) % 2 == 0)) {
        canvas.fillCircle(9, 9, 4, COL_RED);
    } else {
        canvas.drawCircle(9, 9, 4, hudCol);
    }

    canvas.setTextColor(hudCol, topBg);
    canvas.setCursor(18, 6);
    if (alertZoneNow) {
        canvas.printf("ALERTA! %.2fm", radar.closestDistanceM());
    } else if (cameraOpenedByRadar && alertHoldOn) {
        canvas.printf("AUTO RET: %lus", remainingHoldSec());
    } else {
        canvas.printf("CAM %s", camera.sensorName());
    }

    // Telemetria do alvo mais proximo (do radar em paralelo)
    canvas.setTextColor(COL_TEXT, topBg);
    canvas.setCursor(124, 6);
    if (radar.activeCount() > 0) {
        const RadarTarget &t1 = radar.target(0);
        float ang = mirrorX ? -t1.angle_deg : t1.angle_deg;
        canvas.printf("T1:%.2fm %+.0fd", radar.closestDistanceM(), ang);
    } else {
        canvas.print("RADAR: LIVRE");
    }

    // FPS e modo Auto
    canvas.setTextColor(COL_AMBER, topBg);
    canvas.setCursor(236, 6);
    canvas.printf("%.1ffps A:%s", camFps, autoCamEnabled ? "ON" : "OF");

    // Rodape de atalhos da camera
    canvas.fillRect(0, 222, 320, 18, COL_PANEL);
    canvas.drawFastHLine(0, 222, 320, hudCol);
    canvas.setTextColor(COL_AMBER, COL_PANEL);
    canvas.setCursor(4, 227);
    canvas.print("[R]Rad [ESC]Men [A]Aut [V]Flp [H]Esp [B]Bril");

    canvas.pushSprite(0, 0);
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
            statusMessage = "Wi-Fi Hibrido (STA/AP) entra na Fase 4.";
            drawMenuScreen();
            break;
        case 3:
            statusMessage = "Teste OK! Buzzer + Scan I2C executados.";
            beep(1500, 80);
            delay(100);
            beep(2400, 120);
            scanI2C();
            drawMenuScreen();
            break;
    }
}

void handleMenuKey(uint8_t key) {
    if (key == CardKBKey::UP) {
        selectedMenu = (selectedMenu - 1 + MENU_COUNT) % MENU_COUNT;
        beep(1600, 20);
    } else if (key == CardKBKey::DOWN) {
        selectedMenu = (selectedMenu + 1) % MENU_COUNT;
        beep(1400, 20);
    } else if (key == CardKBKey::ENTER) {
        if (inputBuffer.length() > 0) {
            statusMessage = "Enviado: " + inputBuffer;
            inputBuffer = "";
            beep(2000, 50);
        } else {
            executeMenuAction();
            return;
        }
    } else if (key == CardKBKey::BACKSPACE || key == CardKBKey::DEL) {
        if (inputBuffer.length() > 0) inputBuffer.remove(inputBuffer.length() - 1);
        beep(900, 15);
    } else if (key == CardKBKey::ESC) {
        inputBuffer = "";
        statusMessage = "Entrada limpa (ESC).";
        beep(1000, 30);
    } else if (key >= 0x20 && key <= 0x7E) {
        if (inputBuffer.length() < 64) inputBuffer += static_cast<char>(key);
        beep(2400, 12);
    }
    drawMenuScreen();
}

void handleRadarKey(uint8_t key) {
    if (key == CardKBKey::ESC) {
        currentScreen = AppScreen::MENU;
        cameraOpenedByRadar = false;
        statusMessage = "Retornou do Radar Militar.";
        beep(1200, 40);
        drawMenuScreen();
    } else if (key == 'c' || key == 'C') {
        currentScreen = AppScreen::CAMERA;
        cameraOpenedByRadar = false;
        camFrameAccum = 0;
        camFpsTimerMs = millis();
        beep(2100, 35);
    } else if (key == 'a' || key == 'A') {
        autoCamEnabled = !autoCamEnabled;
        beep(autoCamEnabled ? 2200 : 1200, 35);
    } else if (key == CardKBKey::UP || key == '+' || key == '=') {
        alertDistM = min(radarScaleM, alertDistM + 0.5f);
        beep(1900, 25);
    } else if (key == CardKBKey::DOWN || key == '-') {
        alertDistM = max(0.5f, alertDistM - 0.5f);
        beep(1400, 25);
    } else if (key == 'm' || key == 'M') {
        buzzerMuted = !buzzerMuted;
        if (!buzzerMuted) beep(2000, 40);
    } else if (key == 'x' || key == 'X') {
        mirrorX = !mirrorX;
        radar.clearTrails();
        beep(1700, 30);
    } else if (key == 'r' || key == 'R') {
        if (radarScaleM < 4.0f) radarScaleM = 6.0f;
        else if (radarScaleM < 7.0f) radarScaleM = 8.0f;
        else radarScaleM = 3.0f;
        if (alertDistM > radarScaleM) alertDistM = radarScaleM;
        radar.clearTrails();
        beep(1800, 30);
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
    } else if (key == 'a' || key == 'A') {
        autoCamEnabled = !autoCamEnabled;
        if (!autoCamEnabled) cameraOpenedByRadar = false;
        beep(autoCamEnabled ? 2200 : 1200, 35);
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
        buzzerMuted = !buzzerMuted;
        if (!buzzerMuted) beep(2000, 40);
    }
}

void setup() {
    Serial.begin(115200);
    delay(800);
    Serial.println("\n==========================================");
    Serial.printf(" %s (%s)\n", FW_PROJECT_NAME, FW_VERSION);
    Serial.println("==========================================");
    Serial.printf("PSRAM Total: %u bytes | Livre: %u bytes\n",
                  ESP.getPsramSize(), ESP.getFreePsram());

    // 1. Inicializa I2C (CardKB + OLED/RTC da Base)
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    Wire.setClock(I2C_CLOCK_HZ);
    scanI2C();

    if (keyboard.begin(Wire, ADDR_CARDKB)) {
        Serial.println("[CardKB] OK em 0x5F.");
    } else {
        Serial.println("[CardKB] AVISO: nao encontrado em 0x5F.");
    }

#if USE_EXPANSION_BASE
    pinMode(PIN_BUZZER, OUTPUT);
    oledReady = baseOled.begin(SSD1306_SWITCHCAPVCC, ADDR_OLED);
    Serial.printf("[OLED Base] %s\n", oledReady ? "OK (0x3C)" : "Nao detectado");
#endif

    // 2. Inicializa Radar HLK-LD2450
    radar.begin(Serial1, PIN_RADAR_RX, PIN_RADAR_TX, RADAR_BAUD);
    Serial.printf("[Radar] UART1 iniciada (RX=GPIO%d, TX=GPIO%d, %lu bps)\n",
                  PIN_RADAR_RX, PIN_RADAR_TX, RADAR_BAUD);

    // 3. Inicializa Camera OV3660 antes do primeiro beep (LEDC_TIMER_1)
    if (camera.begin()) {
        Serial.printf("[Camera] %s inicializada em QVGA JPEG (PSRAM livre: %u KB)\n",
                      camera.sensorName(), ESP.getFreePsram() / 1024);
    } else {
        Serial.printf("[Camera] ERRO na inicializacao: 0x%X\n", camera.lastError());
    }

    // 4. Inicializa TFT ST7789V + Sprite 320x240 na PSRAM
    tft.init();
    tft.setRotation(1);
    tft.setColorDepth(16);

    canvas.setPsram(true);
    canvas.setColorDepth(16);
    if (!canvas.createSprite(320, 240)) {
        Serial.println("[ERRO] Falha ao alocar sprite 320x240 na PSRAM!");
    }

    beep(1800, 60);
    drawMenuScreen();
}

void loop() {
    // 1. Leitura continua do radar (em todas as telas)
    bool newRadarFrame = radar.update();

    if (newRadarFrame) {
        alertZoneNow = (radar.activeCount() > 0) && (radar.closestDistanceM() <= alertDistM);
        if (alertZoneNow) {
            lastAlertMs = millis();
        }
    }
    alertHoldOn = (lastAlertMs > 0) && ((millis() - lastAlertMs) < (alertHoldSec * 1000UL));

    // === Gatilho Automatico Radar -> Camera -> Radar ===
    if (autoCamEnabled && camera.isReady()) {
        if (currentScreen == AppScreen::RADAR && alertZoneNow) {
            currentScreen = AppScreen::CAMERA;
            cameraOpenedByRadar = true;
            camFrameAccum = 0;
            camFpsTimerMs = millis();
            beep(2600, 75);
            Serial.printf("[AUTO] Presenca a %.2fm -> Acionando camera OV3660!\n",
                          radar.closestDistanceM());
        } else if (currentScreen == AppScreen::CAMERA && cameraOpenedByRadar && !alertZoneNow && !alertHoldOn) {
            currentScreen = AppScreen::RADAR;
            cameraOpenedByRadar = false;
            radar.clearTrails();
            beep(1300, 45);
            Serial.println("[AUTO] Retencao encerrada -> Retornando ao Radar Militar.");
        }
    }

    // Alerta sonoro cadenciado quando houver alvo na zona
    if ((currentScreen == AppScreen::RADAR || currentScreen == AppScreen::CAMERA) &&
        alertZoneNow && !buzzerMuted) {
        if (millis() - lastSonarBeep >= 850) {
            lastSonarBeep = millis();
            beep(2450, 40);
        }
    }

    // 2. Leitura do teclado CardKB (a cada 35 ms)
    static uint32_t lastKeyPoll = 0;
    if (millis() - lastKeyPoll >= 35) {
        lastKeyPoll = millis();
        uint8_t key = keyboard.readKey();
        if (key != CardKBKey::NONE) {
            lastKeyHex = key;
            if (currentScreen == AppScreen::MENU) {
                handleMenuKey(key);
            } else if (currentScreen == AppScreen::RADAR) {
                handleRadarKey(key);
            } else {
                handleCameraKey(key);
            }
        }
    }

    // 3. Atualizacao da tela ativa
    static uint32_t lastRadarDraw = 0;
    if (currentScreen == AppScreen::RADAR && (millis() - lastRadarDraw >= 50)) {
        lastRadarDraw = millis();

        sweepDeg += sweepDir;
        if (sweepDeg >= 60.0f) {
            sweepDeg = 60.0f;
            sweepDir = -fabsf(sweepDir);
        } else if (sweepDeg <= -60.0f) {
            sweepDeg = -60.0f;
            sweepDir = fabsf(sweepDir);
        }
        drawRadarScreen();
    } else if (currentScreen == AppScreen::CAMERA) {
        // Captura e exibe quadros continuos da camera com HUD
        drawCameraScreen();
    }

    // 4. Atualizacao do OLED da Base (a cada 300 ms)
    static uint32_t lastOledUpdate = 0;
    if (millis() - lastOledUpdate >= 300) {
        lastOledUpdate = millis();
        updateBaseOled();
    }
}