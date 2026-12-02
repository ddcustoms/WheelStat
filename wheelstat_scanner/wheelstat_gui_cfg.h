#pragma once
// Touchscreen UI switch. On by default only when building for the ESP32-S3 (the Waveshare
// ESP32-S3-Touch-LCD-5B), so the same sketch still builds for a plain ESP32 dev board without
// LVGL or ESP32_Display_Panel. Force it with -DWS_ENABLE_GUI=0 or =1 if needed.
#include <sdkconfig.h>

#ifndef WS_ENABLE_GUI
#if CONFIG_IDF_TARGET_ESP32S3
#define WS_ENABLE_GUI 1
#else
#define WS_ENABLE_GUI 0
#endif
#endif
