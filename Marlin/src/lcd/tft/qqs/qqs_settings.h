/**
 * QQS-Pro v3 UI — settings kept in EEPROM (saved with M500, part of SettingsData).
 */
#pragma once

#include <stdint.h>

typedef struct __attribute__((__packed__)) {
  float   layer_offset;        // (mm) first-layer offset already folded into M665 H; + = nozzle raised
  uint8_t test_count;          // endstop repeatability test: samples per tower (5 or 10)
  uint8_t soak_minutes;        // calibration: wait after reaching temperature (0-5)
  uint8_t one_way_approach;    // calibration: always finish a Z adjustment moving down
  uint8_t show_remeasure_diff; // calibration: show the difference after "re-home and measure again"
  uint8_t probe_installed;     // sensor page: show the probe as installed (0 = dashed "not installed")
  uint8_t anim_off;            // printing screen: still picture instead of the animation
  uint8_t lang;                // v3.2.29 i18n: 0 = 中文, 1 = English (was reserved[0]: old EEPROM reads 0)
  uint8_t lang_set;            // v3.2.29 i18n: the language was picked once (0 = ask at power-up)
  uint8_t e_flip;              // v3.2.30 extruder page: 1 = E direction opposite to the build's INVERT_E0_DIR
  uint8_t reserved[3];
} qqs_settings_t;

extern qqs_settings_t qqs_settings;

void qqs_settings_reset();

// v3.2.29 i18n: every UI string is a pair, picked at draw time. Both live in flash (~14 KB of English).
#define TR(zh, en) (qqs_settings.lang ? (en) : (zh))
// Developer build: extra diagnostics and explanations (George's machine). 0 for the public release.
#ifndef QQS_DEV
  #define QQS_DEV 1
#endif
// Diagnostic lines on the serial port (every touch, clipped text). Off: a host such as Pronterface would be flooded.
#ifndef QQS_SERIAL_LOG
  #define QQS_SERIAL_LOG 0
#endif
