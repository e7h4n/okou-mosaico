// SPDX-License-Identifier: MIT
#pragma once
#include "okou_config.hpp"
#include <functional>

namespace okou::hw {

void init_peripherals();
BatteryStatus read_battery();
void haptic_tap(int duration_ms = 28);
void init_ai_button(std::function<void()> on_click, std::function<void()> on_long_press);

} // namespace okou::hw
