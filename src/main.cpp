#include <Arduino.h>
#include <Wire.h>
#include "board_config.h"
#include "display_config.h"
#include "cardkb.h"

#if USE_EXPANSION_BASE
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
Adafruit_SSD1306 baseOled(128, 64, &Wire, -1);
bool oledReady = false;
#endif

LGFX_ST7789 tft;
CardKB keyboard;

// Paleta tatica militar (RGB565)
constexpr uint16_t COL_BG       = 0x0020; // Preto esverdeado escuro
constexpr uint16_t COL_PANEL    = 0x0102; // Painel escuro
constexpr uint16_t COL_GREEN    = 0x07E0; // Verde fosforescente
constexpr uint16_t COL_DIMGREEN = 0x0360; // Verde grade/borda
constexpr uint16_t COL_AMBER    = 0xFD20; // Alerta ambar
constexpr uint16_t COL_TEXT     = 0xDEFB; // Branco suave

const char *MENU_ITEMS[] = {
    "1. RADAR MILITAR  [FASE 2]",
    "2. CAMERA OV3660  [FASE 3]",
    "3. REDE WI-FI/AP  [FASE 4]",
    "4. TESTE BUZZER / HARDWARE"
};
constexpr int MENU_COUNT = sizeof(MENU_ITEMS) / sizeof(MENU_ITEMS[0]);

int selectedMenu = 0;
String inputBuffer = "";
uint8_t lastKeyHex = 0x00;
String statusMessage = "Pronto. Use setas, Enter ou digite.";

void beep(uint16_t freq = 1800, uint16_t ms = 45) {
#if USE_EXPANSION_BASE
    tone(PIN_BUZZER, freq, ms);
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
            Serial.printf("  -> Dispositivo encontrado em 0x%02X", addr);
            if (addr == ADDR_CARDKB) Serial.print(" (M5Stack Unit CardKB)");
            else if (addr == ADDR_OLED) Serial.print(" (Base OLED 0.96\")");
            else if (addr == ADDR_RTC) Serial.print(" (Base RTC PCF8563)");
            Serial.println();
            found++;
        }
    }
    if (found == 0) {
        Serial.println("  -> Nenhum dispositivo I2C detectado.");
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

    baseOled.setCursor(0, 15);
    baseOled.printf("CardKB: %s\n", keyboard.isPresent() ? "OK (0x5F)" : "NAO DETEC.");
    baseOled.printf("PSRAM : %u KB\n", ESP.getFreePsram() / 1024);
    baseOled.printf("Menu  : Item %d/%d\n", selectedMenu + 1, MENU_COUNT);
    baseOled.printf("Tecla : 0x%02X\n", lastKeyHex);

    baseOled.setCursor(0, 54);
    baseOled.print("BASE MODE: ATIVO");
    baseOled.display();
#endif
}

void drawUI() {
    tft.startWrite();
    tft.fillScreen(COL_BG);

    // Cabecalho
    tft.fillRect(0, 0, 320, 30, COL_PANEL);
    tft.drawFastHLine(0, 30, 320, COL_GREEN);
    tft.setTextColor(COL_GREEN, COL_PANEL);
    tft.setTextSize(2);
    tft.setCursor(8, 7);
    tft.print("SOPHIA SENTRY");

    tft.setTextSize(1);
    tft.setTextColor(COL_AMBER, COL_PANEL);
    tft.setCursor(220, 11);
    tft.print(FW_VERSION);

    // Barra de telemetria de hardware
    tft.setTextColor(COL_TEXT, COL_BG);
    tft.setCursor(8, 38);
    tft.printf("PSRAM: %u KB | CardKB: %s | Modo: %s",
               ESP.getFreePsram() / 1024,
               keyboard.isPresent() ? "OK" : "OFF",
               USE_EXPANSION_BASE ? "BASE" : "DIRETO");
    tft.drawFastHLine(0, 52, 320, COL_DIMGREEN);

    // Menu tatico
    for (int i = 0; i < MENU_COUNT; i++) {
        int y = 60 + i * 24;
        if (i == selectedMenu) {
            tft.fillRoundRect(8, y - 2, 304, 20, 3, COL_DIMGREEN);
            tft.setTextColor(COL_GREEN, COL_DIMGREEN);
            tft.setCursor(14, y + 4);
            tft.print("> ");
        } else {
            tft.setTextColor(COL_TEXT, COL_BG);
            tft.setCursor(14, y + 4);
            tft.print("  ");
        }
        tft.print(MENU_ITEMS[i]);
    }

    // Caixa de entrada do Unit CardKB
    tft.drawRoundRect(8, 162, 304, 52, 4, COL_DIMGREEN);
    tft.setTextColor(COL_GREEN, COL_BG);
    tft.setCursor(14, 168);
    tft.printf("CONSOLE CARDKB (Ultima tecla: 0x%02X)", lastKeyHex);

    tft.setTextColor(COL_TEXT, COL_BG);
    tft.setCursor(14, 184);
    tft.print("> ");
    String visible = inputBuffer;
    if (visible.length() > 42) {
        visible = visible.substring(visible.length() - 42);
    }
    tft.print(visible);
    tft.print("_");

    // Rodape de status
    tft.fillRect(0, 220, 320, 20, COL_PANEL);
    tft.drawFastHLine(0, 220, 320, COL_DIMGREEN);
    tft.setTextColor(COL_AMBER, COL_PANEL);
    tft.setCursor(8, 226);
    tft.print(statusMessage);

    tft.endWrite();
    updateBaseOled();
}

void executeMenuAction() {
    beep(2200, 70);
    switch (selectedMenu) {
        case 0:
            statusMessage = "Radar HLK-LD2450 entra na Fase 2.";
            break;
        case 1:
            statusMessage = "Camera OV3660 entra na Fase 3.";
            break;
        case 2:
            statusMessage = "Wi-Fi Hibrido (STA/AP) entra na Fase 4.";
            break;
        case 3:
            statusMessage = "Teste OK! Buzzer acionado + I2C re-escaneado.";
            beep(1500, 80);
            delay(100);
            beep(2400, 120);
            scanI2C();
            break;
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

    // Inicializa I2C em 100 kHz
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    Wire.setClock(I2C_CLOCK_HZ);
    scanI2C();

    // Inicializa CardKB
    if (keyboard.begin(Wire, ADDR_CARDKB)) {
        Serial.println("[CardKB] Inicializado com sucesso em 0x5F.");
    } else {
        Serial.println("[CardKB] AVISO: nao encontrado em 0x5F. Verifique cabo Grove IIC.");
    }

#if USE_EXPANSION_BASE
    pinMode(PIN_BUZZER, OUTPUT);
    oledReady = baseOled.begin(SSD1306_SWITCHCAPVCC, ADDR_OLED);
    Serial.printf("[OLED Base] %s\n", oledReady ? "OK (0x3C)" : "Nao detectado");
#endif

    // Inicializa TFT ST7789V em paisagem (320x240)
    tft.init();
    tft.setRotation(1);
    tft.setColorDepth(16);

    beep(1800, 60);
    drawUI();
}

void loop() {
    static uint32_t lastPoll = 0;
    if (millis() - lastPoll >= 30) {
        lastPoll = millis();
        uint8_t key = keyboard.readKey();

        if (key != CardKBKey::NONE) {
            lastKeyHex = key;
            Serial.printf("[CardKB] Tecla: 0x%02X ('%c')\n",
                          key, (key >= 0x20 && key <= 0x7E) ? (char)key : '.');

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
                }
            } else if (key == CardKBKey::BACKSPACE || key == CardKBKey::DEL) {
                if (inputBuffer.length() > 0) {
                    inputBuffer.remove(inputBuffer.length() - 1);
                }
                beep(900, 15);
            } else if (key == CardKBKey::ESC) {
                inputBuffer = "";
                statusMessage = "Entrada limpa (ESC).";
                beep(1000, 30);
            } else if (key >= 0x20 && key <= 0x7E) {
                if (inputBuffer.length() < 64) {
                    inputBuffer += (char)key;
                }
                beep(2400, 12);
            }

            drawUI();
        }
    }
}