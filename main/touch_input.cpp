// SPDX-License-Identifier: MIT
#include "touch_input.hpp"
#include "esp_attr.h"
#include "esp_log.h"

namespace okou {
namespace {

constexpr char TAG[] = "okou_touch";
constexpr UBaseType_t sample_capacity = 64;
// Above the LVGL task so a long frame never delays the controller report acknowledgement.
constexpr UBaseType_t sample_priority = 7;
// Without the interrupt line, poll at the rate LVGL's own polling touch driver uses.
constexpr TickType_t fallback_poll = pdMS_TO_TICKS(20);
constexpr UBaseType_t transition_reserve = 4;

} // namespace

bool TouchInput::start(lv_display_t *display, bsp_display_rotation_t rotation) {
    if (bsp_touch_new(rotation, &touch_) != ESP_OK) {
        ESP_LOGW(TAG, "Touch controller unavailable");
        return false;
    }
    samples_ = xQueueCreate(sample_capacity, sizeof(Sample));
    input_ = samples_ ? lv_indev_create() : nullptr;
    if (!input_) {
        ESP_LOGE(TAG, "Touch input allocation failed");
        return false;
    }
    lv_indev_set_type(input_, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(input_, display);
    lv_indev_set_user_data(input_, this);
    lv_indev_set_read_cb(input_, read);
    if (xTaskCreate(sample_task, "okou_touch", 4096, this, sample_priority, &task_) != pdPASS) {
        ESP_LOGE(TAG, "Touch task start failed");
        return false;
    }
    interrupt_ =
        esp_lcd_touch_register_interrupt_callback_with_data(touch_, on_interrupt, this) == ESP_OK;
    if (!interrupt_)
        ESP_LOGW(TAG, "Touch interrupt unavailable; polling every 20 ms");
    xTaskNotifyGive(task_);
    return true;
}

void IRAM_ATTR TouchInput::on_interrupt(esp_lcd_touch_handle_t touch) {
    auto *self = static_cast<TouchInput *>(touch->config.user_data);
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(self->task_, &woken);
    portYIELD_FROM_ISR(woken);
}

void TouchInput::sample_task(void *arg) {
    auto &self = *static_cast<TouchInput *>(arg);
    Sample current{};
    while (true) {
        // Read only when the controller reports, as an unsolicited read can return an empty
        // frame that would look like a release in the middle of a press.
        ulTaskNotifyTake(pdTRUE, self.interrupt_ ? portMAX_DELAY : fallback_poll);
        const esp_err_t read_result = esp_lcd_touch_read_data(self.touch_);
        if (read_result == ESP_ERR_NOT_FINISHED)
            continue;
        esp_lcd_touch_point_data_t point{};
        uint8_t count = 0;
        const bool pressed = read_result == ESP_OK &&
                             esp_lcd_touch_get_data(self.touch_, &point, &count, 1) == ESP_OK &&
                             count > 0;
        Sample next = current;
        next.pressed = pressed;
        if (pressed) {
            next.x = static_cast<int16_t>(point.x);
            next.y = static_cast<int16_t>(point.y);
        }
        if (next.pressed == current.pressed &&
            (!pressed || (next.x == current.x && next.y == current.y)))
            continue;
        // Moves leave room for transitions, so a backlog never loses the press or release.
        const bool transition = next.pressed != current.pressed;
        if (!transition && uxQueueSpacesAvailable(self.samples_) <= transition_reserve)
            continue;
        if (xQueueSend(self.samples_, &next, 0) != pdTRUE)
            continue;
        if (transition)
            ESP_LOGI(TAG, "%s (%d,%d)", next.pressed ? "down" : "up", next.x, next.y);
        current = next;
    }
}

void TouchInput::read(lv_indev_t *input, lv_indev_data_t *data) {
    auto &self = *static_cast<TouchInput *>(lv_indev_get_user_data(input));
    Sample sample;
    if (xQueueReceive(self.samples_, &sample, 0) == pdTRUE)
        self.last_ = sample;
    data->point = {self.last_.x, self.last_.y};
    data->state = self.last_.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->continue_reading = uxQueueMessagesWaiting(self.samples_) > 0;
}

} // namespace okou
