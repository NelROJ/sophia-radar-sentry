#pragma once
#include <Arduino.h>
#include <Wire.h>
#include "board_config.h"

namespace CardKBKey {
    constexpr uint8_t NONE      = 0x00;
    constexpr uint8_t BACKSPACE = 0x08;
    constexpr uint8_t TAB       = 0x09;
    constexpr uint8_t ENTER     = 0x0D;
    constexpr uint8_t ESC       = 0x1B;
    constexpr uint8_t DEL       = 0x7F;
    constexpr uint8_t LEFT      = 0xB4;
    constexpr uint8_t UP        = 0xB5;
    constexpr uint8_t DOWN      = 0xB6;
    constexpr uint8_t RIGHT     = 0xB7;
}

class CardKB {
public:
    bool begin(TwoWire &wire = Wire, uint8_t addr = ADDR_CARDKB) {
        _wire = &wire;
        _addr = addr;
        _wire->beginTransmission(_addr);
        _present = (_wire->endTransmission() == 0);
        return _present;
    }

    bool isPresent() const {
        return _present;
    }

    uint8_t readKey() {
        if (!_wire || !_present) return CardKBKey::NONE;
        if (_wire->requestFrom(_addr, (uint8_t)1) == 1) {
            return _wire->read();
        }
        return CardKBKey::NONE;
    }

private:
    TwoWire *_wire = nullptr;
    uint8_t  _addr = ADDR_CARDKB;
    bool     _present = false;
};