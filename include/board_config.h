#pragma once
#include <Arduino.h>

// 1 = Montagem na Seeed Studio Expansion Board Base (OLED 0.96" + Buzzer + RTC)
// 0 = Montagem direta compacta (sem a placa base)
#ifndef USE_EXPANSION_BASE
#define USE_EXPANSION_BASE 1
#endif

#define FW_PROJECT_NAME "SOPHIA RADAR SENTRY"
#define FW_VERSION      "v0.2 - FASE 2"

// === Barramento I2C (CardKB v1.1 + OLED/RTC da Base) ===
constexpr int PIN_I2C_SDA = 5;            // D4 (GPIO5)
constexpr int PIN_I2C_SCL = 6;            // D5 (GPIO6)
constexpr uint32_t I2C_CLOCK_HZ = 100000; // 100 kHz recomendado para CardKB v1.1

constexpr uint8_t ADDR_CARDKB = 0x5F;
constexpr uint8_t ADDR_OLED   = 0x3C;
constexpr uint8_t ADDR_RTC    = 0x51;

// === Barramento SPI (Display TFT 2.0" ST7789V GMT020-03-SD) ===
constexpr int PIN_TFT_SCLK = 7;  // D8  (GPIO7)  -> Pino 3 (SCL) do TFT
constexpr int PIN_TFT_MISO = 8;  // D9  (GPIO8)  -> Reservado para SD da placa Sense
constexpr int PIN_TFT_MOSI = 9;  // D10 (GPIO9)  -> Pino 4 (SDA) do TFT

constexpr int PIN_TFT_CS   = 1;  // D0  (GPIO1)  -> Pino 7 (CS)  do TFT
constexpr int PIN_TFT_DC   = 2;  // D1  (GPIO2)  -> Pino 6 (DC)  do TFT
constexpr int PIN_TFT_RST  = 3;  // D2  (GPIO3)  -> Pino 5 (RST) do TFT

// === UART do Radar 24 GHz HLK-LD2450 ===
constexpr int PIN_RADAR_TX       = 43;     // D6 (GPIO43) -> RX do HLK-LD2450
constexpr int PIN_RADAR_RX       = 44;     // D7 (GPIO44) -> TX do HLK-LD2450
constexpr uint32_t RADAR_BAUD    = 256000; // Padrao de fabrica do HLK-LD2450

// === Buzzer Passivo (integrado em D3 na Expansion Base; opcional na direta) ===
constexpr int PIN_BUZZER   = 4;  // D3  (GPIO4)