#pragma once
#include <Arduino.h>
#include <Preferences.h>

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

#ifndef DEFAULT_WIFI_SSID
#define DEFAULT_WIFI_SSID "SUA_REDE_WIFI"
#endif
#ifndef DEFAULT_WIFI_PASSWORD
#define DEFAULT_WIFI_PASSWORD "SUA_SENHA_WIFI"
#endif
#ifndef AP_MODE_SSID
#define AP_MODE_SSID "Sophia-Radar-Sentry"
#endif
#ifndef AP_MODE_PASSWORD
#define AP_MODE_PASSWORD "sentry1234"
#endif

struct AppSettings {
    float    radarScaleM    = 6.0f;  // Escala visual: 3m, 6m ou 8m
    float    alertMinDistM  = 0.75f; // Zona morta minima
    float    alertDistM     = 3.0f;  // Distancia maxima de disparo
    uint32_t alertHoldSec   = 15;    // Tempo de retencao da camera apos deteccao (s)
    bool     autoCamEnabled = false; // Inicia manual (tecla A ativa automatico)
    bool     sdAutoRec      = true;  // Grava foto automatica no SD ao detectar presenca (tecla G)
    bool     buzzerMuted    = false;
    bool     mirrorX        = false;

    bool     useApMode      = true;  // true = AP proprio | false = Wi-Fi local/Hotspot
    String   wifiSsid       = "";
    String   wifiPass       = "";
};

class SettingsStore {
public:
    void load(AppSettings &s) {
        Preferences prefs;
        if (!prefs.begin("sentry", true)) {
            applyFallbackWifi(s);
            clamp(s);
            return;
        }

        s.radarScaleM    = prefs.getFloat("scaleM", 6.0f);
        s.alertMinDistM  = prefs.getFloat("minM", 0.75f);
        s.alertDistM     = prefs.getFloat("maxM", 3.0f);
        s.alertHoldSec   = prefs.getUInt("holdS", 15);
        s.autoCamEnabled = prefs.getBool("autoCam", false);
        s.sdAutoRec      = prefs.getBool("sdRec", true);
        s.buzzerMuted    = prefs.getBool("mute", false);
        s.mirrorX        = prefs.getBool("mirrorX", false);
        s.useApMode      = prefs.getBool("apMode", true);
        s.wifiSsid       = prefs.getString("ssid", "");
        s.wifiPass       = prefs.getString("pass", "");
        prefs.end();

        if (s.wifiSsid.length() == 0) {
            applyFallbackWifi(s);
        }
        clamp(s);
    }

    void save(const AppSettings &s) {
        Preferences prefs;
        if (!prefs.begin("sentry", false)) return;

        prefs.putFloat("scaleM", s.radarScaleM);
        prefs.putFloat("minM", s.alertMinDistM);
        prefs.putFloat("maxM", s.alertDistM);
        prefs.putUInt("holdS", s.alertHoldSec);
        prefs.putBool("autoCam", s.autoCamEnabled);
        prefs.putBool("sdRec", s.sdAutoRec);
        prefs.putBool("mute", s.buzzerMuted);
        prefs.putBool("mirrorX", s.mirrorX);
        prefs.putBool("apMode", s.useApMode);
        prefs.putString("ssid", s.wifiSsid);
        prefs.putString("pass", s.wifiPass);
        prefs.end();
    }

    static float clampFloat(float v, float lo, float hi) {
        if (v < lo) return lo;
        if (v > hi) return hi;
        return v;
    }

    static void clamp(AppSettings &s) {
        s.radarScaleM   = clampFloat(s.radarScaleM, 3.0f, 8.0f);
        s.alertDistM    = clampFloat(s.alertDistM, 0.5f, s.radarScaleM);
        float maxMin    = (s.alertDistM > 0.25f) ? (s.alertDistM - 0.25f) : 0.0f;
        s.alertMinDistM = clampFloat(s.alertMinDistM, 0.0f, maxMin);
    }

private:
    static void applyFallbackWifi(AppSettings &s) {
        String defSsid = String(DEFAULT_WIFI_SSID);
        if (defSsid.length() > 0 && defSsid != "SUA_REDE_WIFI") {
            s.wifiSsid  = defSsid;
            s.wifiPass  = String(DEFAULT_WIFI_PASSWORD);
            s.useApMode = false;
        }
    }
};