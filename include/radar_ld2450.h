#pragma once
#include <Arduino.h>
#include <math.h>

struct RadarTarget {
    bool     active      = false;
    int16_t  x_mm        = 0;     // Lateral: negativo = esquerda, positivo = direita
    int16_t  y_mm        = 0;     // Profundidade a frente do sensor (mm)
    int16_t  speed_cms   = 0;     // Velocidade (cm/s): negativo = aproximando
    uint16_t dist_res_mm = 0;     // Resolucao de distancia reportada
    float    dist_m      = 0.0f;  // Distancia linear (m)
    float    angle_deg   = 0.0f;  // Angulo em graus (-60 a +60)
};

struct TrailPoint {
    int16_t x_mm  = 0;
    int16_t y_mm  = 0;
    bool    valid = false;
};

class RadarLD2450 {
public:
    static constexpr int MAX_TARGETS = 3;
    static constexpr int TRAIL_LEN   = 8;

    void begin(HardwareSerial &serial, int rxPin, int txPin, uint32_t baud = 256000) {
        _serial = &serial;
        _serial->setRxBufferSize(512);
        _serial->begin(baud, SERIAL_8N1, rxPin, txPin);
        _idx = 0;
        _frameCount = 0;
        _lastFrameMs = 0;
        clearTrails();
    }

    // Chame continuamente no loop(). Retorna true quando um quadro completo e valido chega.
    bool update() {
        if (!_serial) return false;
        bool updated = false;

        while (_serial->available() > 0) {
            uint8_t b = static_cast<uint8_t>(_serial->read());

            // Sincronizacao rigorosa do cabecalho de 4 bytes: AA FF 03 00
            if (_idx == 0) {
                if (b == 0xAA) _buf[_idx++] = b;
            } else if (_idx == 1) {
                if (b == 0xFF) _buf[_idx++] = b;
                else _idx = (b == 0xAA) ? 1 : 0;
            } else if (_idx == 2) {
                if (b == 0x03) _buf[_idx++] = b;
                else _idx = (b == 0xAA) ? 1 : 0;
            } else if (_idx == 3) {
                if (b == 0x00) _buf[_idx++] = b;
                else _idx = (b == 0xAA) ? 1 : 0;
            } else {
                _buf[_idx++] = b;
                if (_idx == 30) {
                    if (_buf[28] == 0x55 && _buf[29] == 0xCC) {
                        parseFrame();
                        updated = true;
                    }
                    _idx = 0;
                }
            }
        }
        return updated;
    }

    bool isConnected() const {
        return (_frameCount > 0) && ((millis() - _lastFrameMs) < 1500);
    }

    uint32_t frameCount() const { return _frameCount; }

    int activeCount() const {
        int count = 0;
        for (int i = 0; i < MAX_TARGETS; i++) {
            if (_targets[i].active) count++;
        }
        return count;
    }

    float closestDistanceM() const {
        float best = 99.9f;
        for (int i = 0; i < MAX_TARGETS; i++) {
            if (_targets[i].active && _targets[i].dist_m < best) {
                best = _targets[i].dist_m;
            }
        }
        return best;
    }

    const RadarTarget &target(int i) const { return _targets[i]; }
    const TrailPoint &trail(int t, int k) const { return _trails[t][k]; }

    void clearTrails() {
        for (int t = 0; t < MAX_TARGETS; t++) {
            for (int k = 0; k < TRAIL_LEN; k++) {
                _trails[t][k].valid = false;
            }
        }
    }

private:
    HardwareSerial *_serial = nullptr;
    uint8_t  _buf[30] = {0};
    int      _idx = 0;
    uint32_t _frameCount = 0;
    uint32_t _lastFrameMs = 0;

    RadarTarget _targets[MAX_TARGETS];
    TrailPoint  _trails[MAX_TARGETS][TRAIL_LEN];

    // Protocolo HLK-LD2450 usa sinal-magnitude: bit 15 = 1 (positivo), bit 15 = 0 (negativo)
    static int16_t decodeSigned15(uint16_t raw) {
        int16_t mag = static_cast<int16_t>(raw & 0x7FFF);
        return (raw & 0x8000) ? mag : static_cast<int16_t>(-mag);
    }

    void pushTrail(int t, int16_t x_mm, int16_t y_mm) {
        for (int k = TRAIL_LEN - 1; k > 0; k--) {
            _trails[t][k] = _trails[t][k - 1];
        }
        _trails[t][0] = {x_mm, y_mm, true};
    }

    void parseFrame() {
        _frameCount++;
        _lastFrameMs = millis();

        for (int i = 0; i < MAX_TARGETS; i++) {
            int off = 4 + i * 8;
            uint16_t rawX   = static_cast<uint16_t>(_buf[off])     | (static_cast<uint16_t>(_buf[off + 1]) << 8);
            uint16_t rawY   = static_cast<uint16_t>(_buf[off + 2]) | (static_cast<uint16_t>(_buf[off + 3]) << 8);
            uint16_t rawSpd = static_cast<uint16_t>(_buf[off + 4]) | (static_cast<uint16_t>(_buf[off + 5]) << 8);
            uint16_t rawRes = static_cast<uint16_t>(_buf[off + 6]) | (static_cast<uint16_t>(_buf[off + 7]) << 8);

            RadarTarget &tgt = _targets[i];
            if (rawX == 0 && rawY == 0 && rawSpd == 0 && rawRes == 0) {
                tgt.active = false;
                // Apaga gradualmente o rastro mais antigo
                for (int k = TRAIL_LEN - 1; k > 0; k--) {
                    _trails[i][k] = _trails[i][k - 1];
                }
                _trails[i][0].valid = false;
                continue;
            }

            int16_t x_mm = decodeSigned15(rawX);
            int16_t y_mm = abs(decodeSigned15(rawY)); // Y e sempre a frente do radar
            int16_t spd  = decodeSigned15(rawSpd);

            tgt.active      = (y_mm > 0 || x_mm != 0);
            tgt.x_mm        = x_mm;
            tgt.y_mm        = y_mm;
            tgt.speed_cms   = spd;
            tgt.dist_res_mm = rawRes;
            tgt.dist_m      = sqrtf(static_cast<float>(x_mm) * x_mm + static_cast<float>(y_mm) * y_mm) / 1000.0f;
            tgt.angle_deg   = atan2f(static_cast<float>(x_mm), static_cast<float>(y_mm)) * (180.0f / PI);

            if (tgt.active) {
                pushTrail(i, x_mm, y_mm);
            }
        }
    }
};