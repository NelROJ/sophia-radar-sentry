#pragma once
#include <Arduino.h>

// 1 = Montagem na Seeed Studio Expansion Board Base (OLED 0.96" + Buzzer + RTC)
// 0 = Montagem direta compacta (sem a placa base)
#ifndef USE_EXPANSION_BASE
#define USE_EXPANSION_BASE 1
#endif

// 0 = Microfone em modo ambiente (.WAV) | 1 = Modelo Edge Impulse em lib/
#ifndef ENABLE_VOICE_MODEL
#define ENABLE_VOICE_MODEL 0
#endif

#define FW_PROJECT_NAME "SOPHIA RADAR SENTRY"
#define FW_VERSION      "v1.1 - FASE 6"

// === Barramento I2C (CardKB v1.1 + OLED/RTC da Base) ===
constexpr int PIN_I2C_SDA = 5;            // D4 (GPIO5)
constexpr int PIN_I2C_SCL = 6;            // D5 (GPIO6)
constexpr uint32_t I2C_CLOCK_HZ = 100000; // 100 kHz recomendado para CardKB v1.1

constexpr uint8_t ADDR_CARDKB = 0x5F;
constexpr uint8_t ADDR_OLED   = 0x3C;
constexpr uint8_t ADDR_RTC    = 0x51;

// === Barramento SPI Compartilhado (Display TFT 2.0" + MicroSD da Placa Sense) ===
constexpr int PIN_TFT_SCLK = 7;  // D8  (GPIO7)  -> Pino 3 (SCL) do TFT + SCK SD
constexpr int PIN_TFT_MISO = 8;  // D9  (GPIO8)  -> MISO do MicroSD da Placa Sense
constexpr int PIN_TFT_MOSI = 9;  // D10 (GPIO9)  -> Pino 4 (SDA) do TFT + MOSI SD

constexpr int PIN_TFT_CS   = 1;  // D0  (GPIO1)  -> Pino 7 (CS)  do TFT
constexpr int PIN_TFT_DC   = 2;  // D1  (GPIO2)  -> Pino 6 (DC)  do TFT
constexpr int PIN_TFT_RST  = 3;  // D2  (GPIO3)  -> Pino 5 (RST) do TFT
constexpr int PIN_SD_CS    = 21; // Interno      -> Chip Select do MicroSD da Placa Sense

// === UART do Radar 24 GHz HLK-LD2450 ===
// Cabo do usuario: Branco=Tx(RX|7), Vermelho=Rx(TX|6), Preto=5V, Amarelo=GND
constexpr int PIN_RADAR_TX    = 43;     // D6 (GPIO43) -> RX do HLK-LD2450
constexpr int PIN_RADAR_RX    = 44;     // D7 (GPIO44) -> TX do HLK-LD2450
constexpr uint32_t RADAR_BAUD = 256000; // Padrao de fabrica do HLK-LD2450

// === Buzzer Passivo (integrado em D3 na Expansion Base; opcional na direta) ===
constexpr int PIN_BUZZER = 4; // D3 (GPIO4)

// === Microfone Digital PDM Integrado (Placa XIAO ESP32-S3 Sense) ===
constexpr int PIN_MIC_CLK  = 42; // PDM Clock
constexpr int PIN_MIC_DATA = 41; // PDM Data

// === Protecao Termica do ESP32-S3 (Sensor Interno temperatureRead()) ===
constexpr float TEMP_WARN_C   = 68.0f; // Alerta visual ambar
constexpr float TEMP_CUTOFF_C = 75.0f; // Desligamento automatico de emergencia da camera
constexpr float TEMP_RESUME_C = 65.0f; // Histerese: so libera camera apos esfriar abaixo de 65 C

// === Camera OV3660 Integrada (Conector B2B - XIAO ESP32-S3 Sense) ===
constexpr int CAM_PIN_PWDN  = -1;
constexpr int CAM_PIN_RESET = -1;
constexpr int CAM_PIN_XCLK  = 10;
constexpr int CAM_PIN_SIOD  = 40;
constexpr int CAM_PIN_SIOC  = 39;

constexpr int CAM_PIN_Y9    = 48;
constexpr int CAM_PIN_Y8    = 11;
constexpr int CAM_PIN_Y7    = 12;
constexpr int CAM_PIN_Y6    = 14;
constexpr int CAM_PIN_Y5    = 16;
constexpr int CAM_PIN_Y4    = 18;
constexpr int CAM_PIN_Y3    = 17;
constexpr int CAM_PIN_Y2    = 15;
constexpr int CAM_PIN_VSYNC = 38;
constexpr int CAM_PIN_HREF  = 47;
constexpr int CAM_PIN_PCLK  = 13;