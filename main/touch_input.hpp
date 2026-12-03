// SPDX-License-Identifier: MIT
#pragma once

#include "bsp/display.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lvgl.h"

namespace okou {

// Physical CST9220 touch input. A dedicated task samples the controller and queues every
// press, move and release, so a tap shorter than one LVGL frame is still delivered in order.
class TouchInput {
  public:
    // Call with the BSP display lock held, after bsp_display_start_with_config() with touch off.
    bool start(lv_display_t *display, bsp_display_rotation_t rotation);

  private:
    struct Sample {
        int16_t x;
        int16_t y;
        bool pressed;
    };

    esp_lcd_touch_handle_t touch_ = nullptr;
    QueueHandle_t samples_ = nullptr;
    TaskHandle_t task_ = nullptr;
    lv_indev_t *input_ = nullptr;
    volatile bool interrupt_ = false;
    Sample last_{};

    static void sample_task(void *arg);
    static void read(lv_indev_t *input, lv_indev_data_t *data);
    static void on_interrupt(esp_lcd_touch_handle_t touch);
};

} // namespace okou
