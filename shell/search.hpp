#pragma once
#include "ui.hpp"

// A small popup listing the installed programs, opened from the taskbar's Search button.
namespace search {
void init();
void toggle();
bool shown();
}
