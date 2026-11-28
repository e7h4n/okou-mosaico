// SPDX-License-Identifier: MIT
#include "hardware.hpp"
#include "bsp/esp_mosaico.h"
#include "esp_log.h"
#include "esp_timer.h"

namespace okou::hw {
namespace {

constexpr char TAG[] = "okou_hw";
bool g_battery_ok = false;
bool g_motor_ok = false;
esp_timer_handle_t g_motor_timer = nullptr;
std::function<void()> g_on_click;
std::function<void()> g_on_long_press;

void motor_stop_cb(void *) {
    if (g_motor_ok)
        (void)bsp_motor_set(false);
}

void on_button_click(void *, void *) {
    if (g_on_click)
        g_on_click();
}

void on_button_long_press(void *, void *) {
    if (g_on_long_press)
        g_on_long_press();
}

} // namespace

void init_peripherals() {
    if (bsp_battery_init() == ESP_OK) {
        g_battery_ok = true;
    } else {
        ESP_LOGW(TAG, "BQ27220 battery gauge unavailable");
    }

    if (bsp_motor_init() == ESP_OK) {
        g_motor_ok = true;
        (void)bsp_motor_set(false);
        esp_timer_create_args_t args = {};
        args.callback = motor_stop_cb;
        args.name = "okou_haptic";
        (void)esp_timer_create(&args, &g_motor_timer);
    }
}

BatteryStatus read_battery() {
    BatteryStatus status{};
    if (!g_battery_ok)
        return status;
    bsp_battery_status_t raw{};
    if (bsp_battery_read(&raw) == ESP_OK) {
        status.percent = static_cast<int>(raw.state_of_charge);
        status.charging = (raw.current_ma > 10);
    }
    return status;
}

void haptic_tap(int duration_ms) {
    if (!g_motor_ok || !g_motor_timer)
        return;
    (void)esp_timer_stop(g_motor_timer);
    (void)bsp_motor_set_strength(55);
    (void)esp_timer_start_once(g_motor_timer, static_cast<uint64_t>(duration_ms) * 1000ULL);
}

void init_ai_button(std::function<void()> on_click, std::function<void()> on_long_press) {
    g_on_click = std::move(on_click);
    g_on_long_press = std::move(on_long_press);
    button_handle_t btns[BSP_BUTTON_NUM] = {};
    int count = 0;
    if (bsp_iot_button_create(btns, &count, BSP_BUTTON_NUM) != ESP_OK || count <= BSP_BUTTON_AI) {
        ESP_LOGW(TAG, "AI button unavailable");
        return;
    }
    (void)iot_button_register_cb(btns[BSP_BUTTON_AI], BUTTON_SINGLE_CLICK, nullptr,
                                 on_button_click, nullptr);
    (void)iot_button_register_cb(btns[BSP_BUTTON_AI], BUTTON_LONG_PRESS_START, nullptr,
                                 on_button_long_press, nullptr);
}

} // namespace okou::hw
