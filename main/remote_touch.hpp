// SPDX-License-Identifier: MIT
#pragma once

#include "lvgl.h"

namespace okou {

class RemoteTouch {
  public:
    // Both calls run with the BSP display lock held.
    void initialize(lv_display_t *display);
    void poll();

  private:
    lv_indev_t *input_ = nullptr;
    lv_point_t point_{};
    bool pressed_ = false;
    uint32_t last_event_ = 0;

    void send_point(bool pressed);
};

} // namespace okou
