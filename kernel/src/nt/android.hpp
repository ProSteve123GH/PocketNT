#pragma once
#include "../nt.hpp"

namespace pn {

// The input is "open" or "share", a tab, and a Windows path or an address, in UTF-16; or "menu" and a tab, for the app's menu;
// or "taskbar", a tab and where the taskbar's button for that menu is, in thousandths of the screen's width, 0 while it is covered;
// or "wifi"/"bt" with "on"/"off"/"toggle"/"settings"; or "wifi_status"/"bt_status" to read the cached payload into the output buffer.
NTSTATUS android_ioctl(u32 code, u64 in, u32 in_len, u64 out, u32 out_len, u64& info);

}  // namespace pn
