// SPDX-License-Identifier: MIT
// PocketOrbit animated Okou mascot & starry sky adapted for 480x480 ESP-Mosaico AMOLED.
#include "orbit.hpp"
#include "assets/okou_avatars.h"
#include <algorithm>
#include <cmath>

namespace okou {
namespace {

constexpr double pi = 3.141592653589793;
constexpr double tau = 2.0 * pi;
constexpr std::uint32_t lime = 0xdafa8c;
constexpr std::uint32_t pale = 0xb5c899;
constexpr std::uint32_t moss = 0x647c76;
constexpr int canvas_top = 48;
constexpr int canvas_height = 352;
constexpr std::uint32_t transition_ms = 340;
constexpr double nudge_reach = 22.0;
constexpr double bob_reach = 3.0;
constexpr double paint_margin = 8.0;

double smooth(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

struct Point {
    double x, y;
};

void draw_line(lv_layer_t *layer, Point a, Point b, std::uint32_t color, int width = 2) {
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1 = {static_cast<lv_value_precise_t>(std::lround(a.x)),
            static_cast<lv_value_precise_t>(std::lround(a.y))};
    d.p2 = {static_cast<lv_value_precise_t>(std::lround(b.x)),
            static_cast<lv_value_precise_t>(std::lround(b.y))};
    d.color = lv_color_hex(color);
    d.width = width;
    lv_draw_line(layer, &d);
}

void draw_dot(lv_layer_t *layer, Point p, double radius, std::uint32_t color) {
    const int x = static_cast<int>(std::lround(p.x));
    const int y = static_cast<int>(std::lround(p.y));
    const int r = std::max(1, static_cast<int>(std::lround(radius)));
    lv_area_t area{x - r, y - r, x + r, y + r};
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.radius = LV_RADIUS_CIRCLE;
    lv_draw_rect(layer, &d, &area);
}

Point along(Point c, double rx, double ry, double a) {
    const double x = rx * std::cos(a);
    const double y = ry * std::sin(a);
    return {c.x + 0.928 * x + 0.373 * y, c.y - 0.373 * x + 0.928 * y};
}

void draw_ring(lv_layer_t *layer, Point c, double rx, double ry, double begin, double end,
               std::uint32_t color, int width = 2) {
    const int steps = std::max(12, static_cast<int>((end - begin) * std::sqrt(rx) * 1.2));
    Point last = along(c, rx, ry, begin);
    for (int i = 1; i <= steps; ++i) {
        Point next = along(c, rx, ry, begin + (end - begin) * i / steps);
        draw_line(layer, last, next, color, width);
        last = next;
    }
}

void draw_star(lv_layer_t *layer, Point c, double size) {
    draw_line(layer, {c.x - size, c.y}, {c.x + size, c.y}, lime, 2);
    draw_line(layer, {c.x, c.y - size}, {c.x, c.y + size}, lime, 2);
    draw_dot(layer, c, std::max(1.5, size * 0.36), 0xeaffaf);
}

struct SkyStar {
    int16_t x;
    int16_t y;
    uint8_t size;
    uint32_t color;
};

constexpr SkyStar kSkyStars[] = {
    {62, 34, 1, 0x3b4d63},  {118, 22, 2, 0x62778d}, {174, 46, 1, 0x45586e},
    {312, 28, 1, 0x4b6078}, {382, 44, 2, 0x6f859c}, {424, 72, 1, 0x3b4d63},
    {48, 118, 1, 0x4b6078}, {96, 94, 2, 0x778ea5},  {152, 134, 1, 0x3b4d63},
    {346, 92, 2, 0x8ea3b8}, {404, 138, 1, 0x4b6078},{74, 198, 2, 0x647a91},
    {132, 224, 1, 0x3b4d63},{364, 196, 1, 0x4b6078},{432, 218, 2, 0x647a91},
    {58, 274, 1, 0x45586e}, {112, 298, 2, 0x8298ae},{210, 314, 1, 0x3b4d63},
    {308, 286, 1, 0x4b6078},{388, 276, 1, 0x45586e},{426, 306, 2, 0x647a91},
    {86, 62, 1, 0x3b4d63},  {264, 18, 1, 0x45586e}, {448, 162, 1, 0x3b4d63},
    {28, 168, 1, 0x45586e}, {188, 266, 1, 0x3b4d63},{336, 242, 1, 0x45586e},
};

} // namespace

PocketOrbit::PocketOrbit(lv_obj_t *root, const RecordingWaveform &mic) : microphone_(mic) {
    object_ = lv_obj_create(root);
    lv_obj_remove_style_all(object_);
    lv_obj_remove_flag(object_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(object_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(object_, 0, canvas_top);
    lv_obj_set_size(object_, 480, canvas_height);
    lv_obj_add_event_cb(
        object_,
        [](lv_event_t *event) {
            static_cast<PocketOrbit *>(lv_event_get_user_data(event))->draw(event);
        },
        LV_EVENT_DRAW_MAIN, this);

    timer_ = lv_timer_create(
        [](lv_timer_t *timer) {
            auto &art = *static_cast<PocketOrbit *>(lv_timer_get_user_data(timer));
            if (!art.shown_) {
                lv_timer_pause(timer);
                return;
            }
            art.invalidate_art();
            if (!art.continuous() && lv_tick_elaps(art.entered_) >= transition_ms)
                lv_timer_pause(timer);
        },
        50, this);
    lv_timer_pause(timer_);
}

PocketOrbit::~PocketOrbit() {
    if (timer_)
        lv_timer_delete(timer_);
    if (object_)
        lv_obj_delete(object_);
}

void PocketOrbit::nudge() {
    if (scene_ == OrbitScene::welcome || scene_ == OrbitScene::ready) {
        nudged_ = lv_tick_get();
        nudging_ = true;
        lv_timer_resume(timer_);
    }
}

void PocketOrbit::sky(lv_obj_t *parent, int width, int height) const {
    auto *bg = lv_obj_create(parent);
    lv_obj_remove_style_all(bg);
    lv_obj_remove_flag(bg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(bg, 0, 0);
    lv_obj_set_size(bg, width, height);
    lv_obj_set_style_bg_color(bg, lv_color_hex(0x111827), 0);
    lv_obj_set_style_bg_opa(bg, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(
        bg,
        [](lv_event_t *e) {
            lv_area_t a;
            lv_obj_get_coords(lv_event_get_target_obj(e), &a);
            auto *layer = lv_event_get_layer(e);
            for (const auto &s : kSkyStars) {
                const Point p{static_cast<double>(a.x1 + s.x), static_cast<double>(a.y1 + s.y)};
                if (s.size == 1) {
                    draw_dot(layer, p, 1.0, s.color);
                } else {
                    draw_line(layer, {p.x - 3, p.y}, {p.x + 3, p.y}, s.color, 1);
                    draw_line(layer, {p.x, p.y - 3}, {p.x, p.y + 3}, s.color, 1);
                    draw_dot(layer, p, 1.0, 0xa7b9be);
                }
            }
            // Subtle bottom-right orbital guide arcs echoing okou-zero's sky.png.
            const Point corner{static_cast<double>(a.x2 + 28), static_cast<double>(a.y2 + 34)};
            draw_ring(layer, corner, 128, 128, pi * 0.95, pi * 1.55, 0x1d2b3d, 1);
            draw_ring(layer, corner, 152, 152, pi * 0.95, pi * 1.55, 0x1a2636, 1);
        },
        LV_EVENT_DRAW_MAIN, nullptr);
}

void PocketOrbit::invalidate_art() const {
    // A scene change moves the art across the canvas, so repaint everything until it settles.
    if (lv_tick_elaps(entered_) < transition_ms) {
        lv_obj_invalidate(object_);
        return;
    }
    // Once settled, bobbing, nudging and the ring swing stay inside a fixed box around the
    // pose; repainting only that box keeps frames short enough for responsive input.
    const auto p = pose(transition_ms);
    const double r = p.radius;
    const bool recording = scene_ == OrbitScene::record;
    const bool playful = scene_ == OrbitScene::welcome || scene_ == OrbitScene::ready;
    const double rx = r * (recording ? 1.62 : 1.34);
    const double ry = r * (recording ? 0.64 : 0.40);
    const double star = std::max(3.0, r * 0.10) + 2.0;
    const double face = r * (scene_ == OrbitScene::wait ? 1.40 : 1.85) * 0.5 * std::sqrt(2.0);
    double reach_x = std::max(0.928 * rx + 0.373 * ry + star, face);
    double reach_y = std::max(0.373 * rx + 0.928 * ry + r * 0.10 + star, face + r * 0.08);
    if (playful) {
        reach_x += nudge_reach;
        reach_y += nudge_reach + bob_reach;
    }
    lv_area_t coords;
    lv_obj_get_coords(object_, &coords);
    const double cx = p.x + coords.x1;
    const double cy = p.y + coords.y1 - canvas_top;
    const lv_area_t area{
        static_cast<int32_t>(std::floor(cx - reach_x - paint_margin)),
        static_cast<int32_t>(std::floor(cy - reach_y - paint_margin)),
        static_cast<int32_t>(std::ceil(cx + reach_x + paint_margin)),
        static_cast<int32_t>(std::ceil(cy + reach_y + paint_margin)),
    };
    lv_obj_invalidate_area(object_, &area);
}

bool PocketOrbit::continuous() const {
    return scene_ == OrbitScene::welcome || scene_ == OrbitScene::record ||
           scene_ == OrbitScene::wait || scene_ == OrbitScene::ready;
}

PocketOrbit::Pose PocketOrbit::pose(uint32_t age) const {
    Pose to{};
    switch (scene_) {
    case OrbitScene::welcome:
        to = {240, 178, 72};
        break;
    case OrbitScene::pairing:
        to = {372, 146, 36};
        break;
    case OrbitScene::ready:
        to = {240, 172, 60};
        break;
    case OrbitScene::record:
        to = {240, 152, 56};
        break;
    case OrbitScene::wait:
        to = {240, 168, 56};
        break;
    case OrbitScene::bookmark:
        to = {438, static_cast<double>(marker_y_), 10};
        break;
    case OrbitScene::marker:
        to = {424, static_cast<double>(marker_y_), 13};
        break;
    }
    if (!shown_)
        return to;
    const double f = smooth(static_cast<double>(age) / transition_ms);
    return {from_.x + (to.x - from_.x) * f, from_.y + (to.y - from_.y) * f,
            from_.radius + (to.radius - from_.radius) * f};
}

void PocketOrbit::show(OrbitScene next, int marker_y) {
    lv_obj_remove_flag(object_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(object_);
    if (shown_ && scene_ == next && marker_y_ == marker_y)
        return;
    const auto previous = pose(lv_tick_elaps(entered_));
    scene_ = next;
    nudging_ = false;
    marker_y_ = marker_y;
    entered_ = lv_tick_get();
    from_ = shown_ ? previous : pose(0);
    shown_ = true;
    lv_obj_invalidate(object_);
    lv_timer_reset(timer_);
    lv_timer_resume(timer_);
}

void PocketOrbit::hide() {
    shown_ = false;
    lv_obj_add_flag(object_, LV_OBJ_FLAG_HIDDEN);
    lv_timer_pause(timer_);
}

void PocketOrbit::draw(lv_event_t *event) const {
    if (!shown_)
        return;
    const auto age = lv_tick_elaps(entered_);
    const auto p = pose(age);
    lv_area_t area;
    lv_obj_get_coords(object_, &area);
    Point c{p.x + area.x1, p.y + area.y1 - canvas_top};
    auto *layer = lv_event_get_layer(event);
    const double r = p.radius;
    double phase = 0.75;
    double level = 0.0;

    if (scene_ == OrbitScene::record) {
        const auto peaks = microphone_.snapshot();
        int amplitude = 0;
        for (std::size_t i = peaks.size() - 4; i < peaks.size(); ++i)
            amplitude = std::max({amplitude, -static_cast<int>(peaks[i].low),
                                  static_cast<int>(peaks[i].high)});
        level = std::log1p(amplitude / 120.0) / std::log1p(32768.0 / 120.0);
        phase += age * 0.0012;
    } else if (scene_ == OrbitScene::wait || scene_ == OrbitScene::welcome ||
               scene_ == OrbitScene::ready) {
        phase += age * (scene_ == OrbitScene::wait ? 0.0011 : 0.0008);
    }

    if (r < 18.0) {
        draw_ring(layer, c, r * 1.18, r * 0.46, 0, tau, pale, 1);
        draw_dot(layer, c, std::max(2.0, r * 0.24), lime);
        draw_dot(layer, along(c, r * 1.18, r * 0.46, 0.1), 1.5, lime);
        return;
    }

    const bool playful = (scene_ == OrbitScene::welcome || scene_ == OrbitScene::ready);
    if (playful) {
        c.y += std::sin(phase * 1.7) * 3.0;
        const auto elapsed = lv_tick_elaps(nudged_);
        if (nudging_ && elapsed < 850U) {
            const double t = elapsed / 850.0;
            const double excursion = 22.0 * std::sin(t * pi);
            c.x += excursion * std::cos(t * tau);
            c.y -= excursion * std::sin(t * tau);
            phase += tau * smooth(t);
        }
    }

    // Planet sphere + subtle horizontal scanlines.
    draw_dot(layer, c, r * 0.82, 0x263847);
    for (int h = -static_cast<int>(r * 0.72); h < static_cast<int>(r * 0.75); h += 7) {
        const double edge = std::sqrt(std::max(0.0, r * r * 0.64 - h * h));
        draw_line(layer, {c.x - edge, c.y + h}, {c.x + edge, c.y + h}, 0x344653, 1);
    }

    // Tilted dual rings behind avatar.
    const Point center{c.x, c.y + r * 0.10};
    const double rx = r * (1.34 + 0.28 * level);
    const double ry = r * (0.40 + 0.24 * level);
    draw_ring(layer, center, rx * 0.91, ry * 0.8, 0, tau, moss, 2);
    draw_ring(layer, center, rx, ry, 0, tau, pale, 2);

    // Okou mascot avatar (96x96 ARGB8888 scaled smoothly around center).
    const double side = r * (scene_ == OrbitScene::wait ? 1.40 : 1.85);
    const int x = static_cast<int>(std::lround(c.x)) - 48;
    const int y = static_cast<int>(std::lround(c.y - r * 0.08)) - 48;
    lv_area_t image_area{x, y, x + 95, y + 95};
    lv_draw_image_dsc_t face;
    lv_draw_image_dsc_init(&face);
    const unsigned blink = age % 4800U;
    const bool eyes_closed =
        playful && ((blink >= 3440U && blink < 3550U) || (blink >= 3790U && blink < 3870U));
    face.src = eyes_closed ? &okou_avatar_blink_img : &okou_avatar_img;
    face.pivot = {48, 48};
    face.scale_x = face.scale_y = static_cast<int32_t>(std::lround(LV_SCALE_NONE * side / 96.0));
    face.rotation =
        static_cast<int32_t>(std::lround(-30.0 + (playful ? 22.0 * std::sin(phase) : 0.0)));
    lv_draw_image(layer, &face, &image_area);

    // Front orbital arc + lime satellite star.
    draw_ring(layer, center, rx, ry, 0.02, pi, 0xd9ecab, 2);
    draw_star(layer, along(center, rx, ry, phase), std::max(3.0, r * 0.10));
}

} // namespace okou
