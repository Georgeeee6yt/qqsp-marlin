#pragma once
// QQS-Pro: the Wi-Fi module's web page (file list, start a print, status during heat waits). See qqs_wifi_web.cpp.

extern bool qqs_wifi_idle_ctx;          // mks_wifi_input is being fed from idle() (an SD print's heat wait)
bool qqs_wifi_direct(const char *line); // a G-code line from the module answered here: true = handled
uint8_t qqs_file_delete(const char *path);   // v3.4.7: a G-code file by its 8.3 path ("/DIR/NAME.GCO"); re-mounts the card. 0 = done, codes as M2017
void qqs_wifi_task();                   // call from idle()
bool mks_wifi_in_input();               // mks_wifi.cpp
uint32_t qqs_wifi_fattime();            // FAT date/time from the module's NTP clock (M2016), 0 = not set
