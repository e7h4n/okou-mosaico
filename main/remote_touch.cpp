// SPDX-License-Identifier: MIT
#include "remote_touch.hpp"
#include "eh_agent.h"
#include "nlohmann/json.hpp"
#include <cstdlib>
#include <memory>

namespace okou {

void RemoteTouch::initialize(lv_display_t *display) {
    input_ = lv_indev_create();
    if (!input_)
        return;
    lv_indev_set_display(input_, display);
    lv_indev_set_type(input_, LV_INDEV_TYPE_POINTER);
    lv_indev_set_user_data(input_, this);
    lv_indev_set_read_cb(input_, [](lv_indev_t *input, lv_indev_data_t *data) {
        auto *touch = static_cast<RemoteTouch *>(lv_indev_get_user_data(input));
        data->point = touch->point_;
        data->state = touch->pressed_ ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    });
    lv_indev_set_mode(input_, LV_INDEV_MODE_EVENT);
}

void RemoteTouch::send_point(bool pressed) {
    pressed_ = pressed;
    last_event_ = lv_tick_get();
    lv_indev_read(input_);
}

void RemoteTouch::poll() {
    if (pressed_ && (lv_tick_elaps(last_event_) >= 5000 || !eh_connected())) {
        lv_indev_wait_release(input_);
        send_point(false);
    }
    std::unique_ptr<char, decltype(&std::free)> message(eh_message_receive(), std::free);
    if (!message) {
        if (pressed_)
            lv_indev_read(input_);
        return;
    }
    const auto envelope = nlohmann::json::parse(message.get(), nullptr, false);
    if (!envelope.contains("id") || !envelope["id"].is_string() ||
        !envelope.contains("payload") || !envelope["payload"].is_object())
        return;
    const auto &payload = envelope["payload"];
    if (!payload.contains("action") || payload["action"] != "touch")
        return;
    const auto &id = envelope["id"].get_ref<const std::string &>();
    const auto reply = [&](const char *status) {
        const auto result = nlohmann::json{{"action", "touch"}, {"status", status}}.dump();
        eh_message_send(result.c_str(), id.c_str());
    };
    if (!input_) {
        reply("unavailable");
        return;
    }
    if (!payload.contains("phase") || !payload["phase"].is_string() ||
        !payload.contains("x") || !payload["x"].is_number_integer() ||
        !payload.contains("y") || !payload["y"].is_number_integer()) {
        reply("invalid_event");
        return;
    }
    const auto &phase = payload["phase"].get_ref<const std::string &>();
    const auto x = payload["x"].get<double>(), y = payload["y"].get<double>();
    auto *display = lv_indev_get_display(input_);
    if (x < 0 || x >= lv_display_get_horizontal_resolution(display) ||
        y < 0 || y >= lv_display_get_vertical_resolution(display) ||
        (phase != "tap" && phase != "down" && phase != "move" && phase != "up")) {
        reply("invalid_event");
        return;
    }
    if (pressed_ != (phase == "move" || phase == "up")) {
        reply("invalid_sequence");
        return;
    }
    point_ = {static_cast<int32_t>(x), static_cast<int32_t>(y)};
    send_point(phase != "up");
    if (phase == "tap")
        send_point(false);
    reply("ok");
}

} // namespace okou
