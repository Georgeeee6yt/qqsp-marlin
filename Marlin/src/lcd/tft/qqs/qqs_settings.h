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
  uint8_t drv;                 // v3.2.39 motor direction test (was reserved[0]: old EEPROM reads 0 = ask): QQS_DRV_*
  uint8_t wz_asked;            // v3.3.0 tuning wizard: a new machine was offered the wizard once (was reserved[0]: old EEPROM reads 0)
  uint8_t reserved[1];
} qqs_settings_t;

extern qqs_settings_t qqs_settings;

void qqs_settings_reset();

// v3.2.39: which driver the direction test confirmed. Kept by M502 / "restore defaults"; an unreadable EEPROM asks again.
enum : uint8_t { QQS_DRV_NONE = 0, QQS_DRV_TMC = 1, QQS_DRV_A4988 = 2, QQS_DRV_VERIFY = 0x10 };   // VERIFY: test again after the swap
#ifdef QQS_DRIVER_A4988
  #define QQS_DRV_THIS QQS_DRV_A4988
#else
  #define QQS_DRV_THIS QQS_DRV_TMC
#endif
extern bool qqs_drv_lock;      // no XYZ motion / homing until the direction is confirmed for this bin
extern bool qqs_drv_moving;    // the test move itself is allowed through

// v3.2.29 i18n: every UI string is a pair, picked at draw time. Both live in flash (~14 KB of English).
#define TR(zh, en) (qqs_settings.lang ? (en) : (zh))

extern uint8_t qqs_save_seq; extern bool qqs_save_ok;   // each settings save from the UI / M500 / M2003 S: count, result of the last
// Developer build: extra diagnostics and explanations (George's machine). 0 for the public release.
#ifndef QQS_DEV
  #define QQS_DEV 1
#endif
// Diagnostic lines on the serial port (every touch, clipped text). Off: a host such as Pronterface would be flooded.
#ifndef QQS_SERIAL_LOG
  #define QQS_SERIAL_LOG 0
#endif
