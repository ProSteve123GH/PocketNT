#pragma once
#include <string>
#include <windows.h>

namespace quicksettings {
void init();
void toggle();
bool shown();
void refresh();
bool wifi_on(); int wifi_signal(); std::wstring wifi_ssid();
bool bt_on(); int bt_devices();
bool battery_present(); int battery_percent(); bool battery_charging();
wchar_t wifi_glyph(); wchar_t bt_glyph(); wchar_t battery_glyph();
}
