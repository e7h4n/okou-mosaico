// SPDX-License-Identifier: MIT
#pragma once
#include "lvgl.h"
#include "recording_waveform.hpp"
#include <cstdint>

namespace okou {

enum class OrbitScene { welcome, pairing, ready, record, wait, bookmark, marker };

class PocketOrbit {
  public:
    PocketOrbit(lv_obj_t *root, const RecordingWaveform &mic);
    ~PocketOrbit();
    PocketOrbit(const PocketOrbit &) = delete;
    PocketOrbit &operator=(const PocketOrbit &) = delete;

    void sky(lv_obj_t *parent, int width, int height) const;
    void show(OrbitScene next, int marker_y = 0);
    void hide();
    void nudge();

  private:
    struct Pose {
        double x;
        double y;
        double radius;
    };

    const RecordingWaveform &microphone_;
    lv_obj_t *object_ = nullptr;
    lv_timer_t *timer_ = nullptr;
    OrbitScene scene_ = OrbitScene::welcome;
    Pose from_{};
    uint32_t entered_ = 0;
    uint32_t nudged_ = 0;
    int marker_y_ = 0;
    bool shown_ = false;
    bool nudging_ = false;

    bool continuous() const;
    void invalidate_art() const;
    Pose pose(uint32_t age) const;
    void draw(lv_event_t *event) const;
};

} // namespace okou
