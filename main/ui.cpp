// SPDX-License-Identifier: MIT
// 480x480 rounded-corner AMOLED LVGL UI faithfully adapted from e7h4n/okou-zero.
#include "ui.hpp"
#include "orbit.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

// Embedded TrueType fonts (linked via main/CMakeLists.txt EMBED_FILES).
extern const uint8_t geist_med_start[] asm("_binary_Geist_Medium_ttf_start");
extern const uint8_t geist_med_end[] asm("_binary_Geist_Medium_ttf_end");
extern const uint8_t geist_bold_start[] asm("_binary_Geist_Bold_ttf_start");
extern const uint8_t geist_bold_end[] asm("_binary_Geist_Bold_ttf_end");
extern const uint8_t silkscreen_start[] asm("_binary_Silkscreen_Regular_ttf_start");
extern const uint8_t silkscreen_end[] asm("_binary_Silkscreen_Regular_ttf_end");
extern const uint8_t cjk_font_start[] asm("_binary_NotoSansSC_Regular_sub_ttf_start");
extern const uint8_t cjk_font_end[] asm("_binary_NotoSansSC_Regular_sub_ttf_end");

namespace okou {
namespace {

// Exact okou-zero palette.
constexpr std::uint32_t paper = 0x111827;
constexpr std::uint32_t ink = 0xf4f4d9;
constexpr std::uint32_t muted = 0xa7b9be;
constexpr std::uint32_t accent = 0x334456;
constexpr std::uint32_t green = 0xdafa8c;
constexpr std::uint32_t border = 0x536677;
constexpr std::uint32_t face = 0xf0f0db;
constexpr std::uint32_t gold = 0xf0bd80;
constexpr std::uint32_t on_sheet = 0x263733;
constexpr std::uint32_t sheet_detail = 0x4c6259;

constexpr int fold_size = 18;

lv_obj_t *shape(lv_obj_t *parent, int x, int y, int width, int height, int radius,
                std::uint32_t color) {
    auto *object = lv_obj_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, width, height);
    lv_obj_set_style_radius(object, radius, 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    return object;
}

void draw_segment(lv_event_t *event, const lv_area_t &origin, int x1, int y1, int x2, int y2,
                  std::uint32_t color, int width = 2) {
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = origin.x1 + x1;
    d.p1.y = origin.y1 + y1;
    d.p2.x = origin.x1 + x2;
    d.p2.y = origin.y1 + y2;
    d.color = lv_color_hex(color);
    d.width = width;
    lv_draw_line(lv_event_get_layer(event), &d);
}

void animate_redraw(lv_obj_t *object, int fps) {
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, object);
    lv_anim_set_exec_cb(
        &anim, [](void *obj, int32_t) { lv_obj_invalidate(static_cast<lv_obj_t *>(obj)); });
    lv_anim_set_values(&anim, 0, fps);
    lv_anim_set_duration(&anim, 1000);
    lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&anim);
}

lv_obj_t *folded_sheet(lv_obj_t *parent, int x, int y, int width, int height) {
    auto *sheet = shape(parent, x, y, width, height, 0, face);
    lv_obj_add_event_cb(
        sheet,
        [](lv_event_t *e) {
            lv_area_t a;
            lv_obj_get_coords(lv_event_get_target_obj(e), &a);
            lv_area_t corner{a.x2 - fold_size, a.y1, a.x2, a.y1 + fold_size - 1};
            lv_draw_rect_dsc_t cutout;
            lv_draw_rect_dsc_init(&cutout);
            cutout.bg_color = lv_color_hex(paper);
            lv_draw_rect(lv_event_get_layer(e), &cutout, &corner);

            lv_draw_triangle_dsc_t d;
            lv_draw_triangle_dsc_init(&d);
            d.p[0] = {static_cast<lv_value_precise_t>(a.x2 - fold_size),
                      static_cast<lv_value_precise_t>(a.y1)};
            d.p[1] = {static_cast<lv_value_precise_t>(a.x2 - fold_size),
                      static_cast<lv_value_precise_t>(a.y1 + fold_size)};
            d.p[2] = {static_cast<lv_value_precise_t>(a.x2),
                      static_cast<lv_value_precise_t>(a.y1 + fold_size)};
            d.color = lv_color_hex(0xbfc8b3);
            lv_draw_triangle(lv_event_get_layer(e), &d);
        },
        LV_EVENT_DRAW_MAIN, nullptr);
    lv_obj_set_style_text_color(sheet, lv_color_hex(on_sheet), 0);
    return sheet;
}

struct ClickHolder {
    std::function<void()> fn;
};

void attach_click(lv_obj_t *obj, std::function<void()> cb) {
    auto *holder = new ClickHolder{std::move(cb)};
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(
        obj,
        [](lv_event_t *e) {
            auto *h = static_cast<ClickHolder *>(lv_event_get_user_data(e));
            if (h && h->fn)
                h->fn();
        },
        LV_EVENT_CLICKED, holder);
    lv_obj_add_event_cb(
        obj,
        [](lv_event_t *e) {
            delete static_cast<ClickHolder *>(lv_event_get_user_data(e));
        },
        LV_EVENT_DELETE, holder);
}

} // namespace

UI::UI(lv_display_t *display, ActionCallback on_action) : on_action_(std::move(on_action)) {
    root_ = lv_display_get_screen_active(display);
    lv_obj_remove_style_all(root_);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(root_, lv_color_hex(paper), 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    lv_obj_set_size(root_, 480, 480);

    orbit_ = std::make_unique<PocketOrbit>(root_, recording_waveform);

    const auto load_ttf = [this](const uint8_t *start, const uint8_t *end, int size,
                                 const lv_font_t *fallback = nullptr) -> const lv_font_t * {
        auto *f = lv_tiny_ttf_create_data(start, static_cast<std::size_t>(end - start), size);
        if (f) {
            if (fallback)
                f->fallback = fallback;
            loaded_fonts_.push_back(f);
        }
        return f ? f : fallback;
    };

    auto *cjk_body = load_ttf(cjk_font_start, cjk_font_end, 18, &lv_font_montserrat_16);
    auto *cjk_detail = load_ttf(cjk_font_start, cjk_font_end, 14, &lv_font_montserrat_14);
    auto *cjk_heading = load_ttf(cjk_font_start, cjk_font_end, 24, &lv_font_montserrat_16);

    font_ = load_ttf(geist_med_start, geist_med_end, 18, cjk_body);
    detail_font_ = load_ttf(geist_med_start, geist_med_end, 14, cjk_detail);
    markdown_fonts_.body = font_;
    markdown_fonts_.bold = load_ttf(geist_bold_start, geist_bold_end, 18, cjk_body);
    markdown_fonts_.italic = font_;
    markdown_fonts_.heading = load_ttf(geist_bold_start, geist_bold_end, 24, cjk_heading);
    markdown_fonts_.code = load_ttf(geist_med_start, geist_med_end, 15, cjk_detail);
    greeting_font_ = load_ttf(silkscreen_start, silkscreen_end, 34, cjk_heading);
    display_font_ = load_ttf(geist_bold_start, geist_bold_end, 34, cjk_heading);

    lv_obj_set_style_text_font(root_, font_ ? font_ : &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(root_, lv_color_hex(ink), 0);

    header_ = lv_obj_create(root_);
    body_ = lv_obj_create(root_);
    footer_ = lv_obj_create(root_);
    for (auto *obj : {header_, body_, footer_}) {
        lv_obj_remove_style_all(obj);
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    }
    lv_obj_set_pos(header_, 0, 0);
    lv_obj_set_size(header_, 480, 48);
    lv_obj_set_pos(body_, 0, 48);
    lv_obj_set_size(body_, 480, 352);
    lv_obj_set_pos(footer_, 0, 400);
    lv_obj_set_size(footer_, 480, 80);
}

UI::~UI() {
    orbit_.reset();
    lv_obj_clean(root_);
    for (auto it = loaded_fonts_.rbegin(); it != loaded_fonts_.rend(); ++it)
        lv_tiny_ttf_destroy(*it);
}

void UI::dispatch(Action action) {
    if (action != Action::none && on_action_)
        on_action_(action);
}

lv_obj_t *UI::label(lv_obj_t *parent, const std::string &text, int x, int y, int width,
                    std::uint32_t color, const lv_font_t *font, int height) {
    auto *obj = lv_label_create(parent);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_width(obj, width);
    lv_label_set_text(obj, text.c_str());
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    if (font)
        lv_obj_set_style_text_font(obj, font, 0);
    if (height > 0) {
        lv_obj_set_height(obj, height);
        lv_label_set_long_mode(obj, LV_LABEL_LONG_MODE_CLIP);
    }
    return obj;
}

lv_obj_t *UI::pill_button(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                          std::uint32_t bg, std::uint32_t fg, std::function<void()> cb) {
    auto *btn = lv_obj_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_radius(btn, h / 2, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_80, LV_STATE_PRESSED);

    auto *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, text);
    lv_obj_set_style_text_color(lbl, lv_color_hex(fg), 0);
    if (markdown_fonts_.bold)
        lv_obj_set_style_text_font(lbl, markdown_fonts_.bold, 0);
    lv_obj_center(lbl);
    attach_click(btn, std::move(cb));
    return btn;
}

void UI::reset_account() {
    messages.clear();
    thread_id.clear();
    pending_reply_to_.clear();
    org_id.clear();
    user_code.clear();
    verification_uri.clear();
    verification_uri_complete.clear();
    acknowledged_messages_.clear();
    navigation_ = {};
    turn_direction_ = 0;
    realtime_connected = false;
    busy = recording = uncertain = submitting = voice_pending = voice_working = false;
}

void UI::open_thread(const std::string &id) {
    pending_reply_to_.clear();
    thread_id = id;
    messages.clear();
    acknowledged_messages_.clear();
    navigation_ = {};
    turn_direction_ = 0;
    uncertain = false;
    page = Page::chat;
}

void UI::complete_send(const std::string &id, const SendResult &result) {
    if (thread_id == id) {
        uncertain = result.uncertain;
        if (!uncertain) {
            pending_reply_to_ = result.client_event_id;
            if (std::none_of(messages.begin(), messages.end(),
                             [&](const Message &m) { return m.id == result.client_event_id; })) {
                Message message{result.client_event_id, "user", "", false};
                acknowledged_messages_.push_back(message);
                if (acknowledged_messages_.size() > 30)
                    acknowledged_messages_.erase(acknowledged_messages_.begin());
                messages.push_back(std::move(message));
            }
            if (messages.back().id == result.client_event_id) {
                navigation_ = {};
                turn_direction_ = 0;
            }
        }
    }
    submitting = false;
}

void UI::update_history(std::vector<Message> history) {
    const auto visible = [&](const Message &message) {
        return std::any_of(history.begin(), history.end(),
                           [&](const Message &event) { return event.id == message.id; });
    };
    acknowledged_messages_.erase(
        std::remove_if(acknowledged_messages_.begin(), acknowledged_messages_.end(), visible),
        acknowledged_messages_.end());
    history.insert(history.end(), acknowledged_messages_.begin(), acknowledged_messages_.end());
    messages = std::move(history);
}

void UI::reconcile_send(const std::string &id, bool pending) {
    if (thread_id == id)
        uncertain = pending;
}

bool UI::take_local_reply() {
    if (pending_reply_to_.empty())
        return false;
    auto user = std::find_if(messages.begin(), messages.end(), [&](const Message &message) {
        return message.id == pending_reply_to_;
    });
    if (user == messages.end() || user->run_id.empty())
        return false;
    for (auto it = std::next(user); it != messages.end(); ++it) {
        if (it->role == "assistant" && it->run_id == user->run_id) {
            pending_reply_to_.clear();
            return true;
        }
    }
    if (user->terminal)
        pending_reply_to_.clear();
    return false;
}

bool UI::recording_too_short(std::chrono::steady_clock::time_point now) const {
    return recording_started == std::chrono::steady_clock::time_point{} ||
           now - recording_started < min_voice_duration;
}

void UI::update_recording_clock() {
    if (!recording_clock_)
        return;
    const auto elapsed =
        recording_started == std::chrono::steady_clock::time_point{}
            ? 0L
            : static_cast<long>(std::chrono::duration_cast<std::chrono::seconds>(
                                    std::chrono::steady_clock::now() - recording_started)
                                    .count());
    if (elapsed == recording_seconds_)
        return;
    recording_seconds_ = elapsed;
    char text[24]{};
    std::snprintf(text, sizeof(text), "%02ld:%02ld", elapsed / 60, elapsed % 60);
    lv_label_set_text(recording_clock_, text);
}

void UI::update_clock() {
    const auto now = std::time(nullptr);
    if (!clock_ || now < 1700000000L || now / 60 == clock_minute_)
        return;
    std::tm local{};
    if (!localtime_r(&now, &local))
        return;
    char text[8]{};
    std::strftime(text, sizeof(text), "%H:%M", &local);
    lv_label_set_text(clock_, text);
    clock_minute_ = now / 60;
}

void UI::on_ai_click() {
    if (page == Page::login) {
        if (user_code.empty() && !busy)
            dispatch(Action::login);
        return;
    }
    if (page == Page::settings) {
        page = Page::chat;
        render();
        return;
    }
    if (page == Page::chat && !thread_id.empty()) {
        if (recording) {
            if (recording_too_short()) {
                recording = false;
                voice_working = busy = true;
                status = "Recording too short";
                render();
                dispatch(Action::skip_short_recording);
                return;
            }
            send_started_ = lv_tick_get();
            recording = false;
            voice_pending = voice_working = busy = true;
            status = "Sending voice message...";
            render();
            dispatch(Action::send_voice);
            return;
        }
        if (!busy && !voice_pending && !submitting && !uncertain) {
            recording_waveform.clear();
            recording_started = {};
            recording = voice_working = busy = true;
            status.clear();
            render();
            dispatch(Action::start_recording);
        }
    }
}

void UI::on_ai_long_press() {
    if (page == Page::chat && recording) {
        recording = false;
        voice_working = busy = true;
        render();
        dispatch(Action::discard_recording);
        return;
    }
    if (page == Page::chat && !busy && !voice_pending && !submitting) {
        page = Page::settings;
        render();
    } else if (page == Page::settings) {
        page = Page::chat;
        render();
    }
}

void UI::render_header() {
    lv_obj_clean(header_);
    // Inset x: 56..424 keeps header cleanly inside the 60px rounded corners.
    clock_ = label(header_, "--:--", 58, 16, 70, muted, detail_font_, 22);
    clock_minute_ = -1;
    update_clock();

    // Live connection status dot + label.
    const std::uint32_t dot_color = realtime_connected ? green : (wifi_online ? gold : border);
    shape(header_, 132, 22, 8, 8, LV_RADIUS_CIRCLE, dot_color);
    const char *net_text = realtime_connected ? "Live" : (wifi_online ? "Wi-Fi" : "Offline");
    label(header_, net_text, 146, 16, 90, muted, detail_font_, 22);

    // Battery percentage + charging bolt + bar on right.
    auto *pct = label(header_,
                      battery.percent >= 0 ? std::to_string(battery.percent) + "%" : "--%",
                      326, 16, 56, muted, detail_font_, 22);
    lv_obj_set_style_text_align(pct, LV_TEXT_ALIGN_RIGHT, 0);
    if (battery.charging) {
        label(header_, LV_SYMBOL_CHARGE, 314, 17, 16, green, &lv_font_montserrat_14, 20);
    }
    const auto bat_color =
        battery.percent >= 0 && battery.percent <= 15 && !battery.charging ? gold : green;
    shape(header_, 390, 19, 26, 12, 2, muted);
    shape(header_, 392, 21, 22, 8, 1, paper);
    if (battery.percent > 0) {
        const int fill = std::max(2, 18 * std::min(100, battery.percent) / 100);
        shape(header_, 394, 23, fill, 4, 0, bat_color);
    }
    shape(header_, 416, 22, 3, 6, 0, muted);

    // Bottom hairline inside safe width.
    shape(header_, 56, 46, 368, 1, 0, border);
}

void UI::render_login() {
    const bool expired =
        status.rfind("Code expired", 0) == 0 || status.rfind("Sign-in expired", 0) == 0;
    if (user_code.empty() && busy) {
        orbit_->sky(body_, 480, 352);
        auto *t = label(body_, "Getting a code.", 40, 236, 400, ink, display_font_, 44);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        orbit_->show(OrbitScene::wait);
        auto *f = label(footer_, "Contacting Okou...", 56, 24, 368, muted, detail_font_, 24);
        lv_obj_set_style_text_align(f, LV_TEXT_ALIGN_CENTER, 0);
        return;
    }

    if (user_code.empty() && expired) {
        render_alert_card("Sign in again", status.c_str(), "Try again", Action::login, nullptr,
                          Action::none);
        return;
    }

    if (user_code.empty()) {
        orbit_->sky(body_, 480, 352);
        // Invisible tap target over PocketOrbit so tapping Okou nudges it into orbit!
        auto *tap = lv_obj_create(body_);
        lv_obj_remove_style_all(tap);
        lv_obj_set_pos(tap, 130, 32);
        lv_obj_set_size(tap, 220, 190);
        attach_click(tap, [this]() { orbit_->nudge(); });

        auto *h1 = label(body_, "Hello,", 40, 228, 400, ink, greeting_font_, 42);
        lv_obj_set_style_text_align(h1, LV_TEXT_ALIGN_CENTER, 0);
        auto *h2 = label(body_, "traveler.", 40, 268, 400, green, greeting_font_, 42);
        lv_obj_set_style_text_align(h2, LV_TEXT_ALIGN_CENTER, 0);

        if (!status.empty() && status != "Tap Sign in to connect") {
            auto *st = label(body_, status, 48, 316, 384, muted, detail_font_, 28);
            lv_obj_set_style_text_align(st, LV_TEXT_ALIGN_CENTER, 0);
        }
        orbit_->show(OrbitScene::welcome);

        shape(footer_, 56, 0, 368, 1, 0, border);
        pill_button(footer_, "Sign in", 140, 14, 200, 44, green, paper,
                    [this]() { dispatch(Action::login); });
        return;
    }

    // Device code pairing screen with scannable QR code + giant user code.
    label(body_, "Scan or open in browser", 42, 16, 300, ink, markdown_fonts_.heading, 34);

    // White rounded card hosting the QR code for instant phone scan.
    const std::string &qr_target =
        verification_uri_complete.empty() ? verification_uri : verification_uri_complete;
    auto *qr_card = shape(body_, 42, 62, 172, 172, 12, 0xffffff);
    auto *qr = lv_qrcode_create(qr_card);
    lv_qrcode_set_size(qr, 152);
    lv_qrcode_set_dark_color(qr, lv_color_hex(paper));
    lv_qrcode_set_light_color(qr, lv_color_hex(0xffffff));
    lv_qrcode_update(qr, qr_target.c_str(), qr_target.size());
    lv_obj_center(qr);

    // Code + URL on the right & bottom.
    label(body_, "CODE", 232, 148, 210, muted, detail_font_, 20);
    label(body_, user_code, 232, 170, 220, green, display_font_, 44);

    auto *uri_lbl = label(body_, verification_uri, 42, 248, 396, ink, detail_font_, 48);
    lv_label_set_long_mode(uri_lbl, LV_LABEL_LONG_MODE_WRAP);
    label(body_, status, 42, 304, 396, muted, detail_font_, 26);

    orbit_->show(OrbitScene::pairing);

    shape(footer_, 56, 0, 368, 1, 0, border);
    pill_button(footer_, "Cancel", 170, 14, 140, 42, accent, ink,
                [this]() { dispatch(Action::cancel_login); });
}

void UI::render_voice() {
    auto *panel = shape(body_, 0, 0, 480, 352, 0, paper);
    orbit_->sky(panel, 480, 352);

    auto *title =
        label(panel, recording ? "Listening." : "Sending.", 40, 198, 400, ink, display_font_, 42);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);

    if (recording) {
        recording_clock_ = label(panel, "00:00", 160, 244, 160, green, markdown_fonts_.heading, 30);
        lv_obj_set_style_text_align(recording_clock_, LV_TEXT_ALIGN_CENTER, 0);
        recording_seconds_ = -1;
        update_recording_clock();
    } else {
        sending_wave_ = recording_waveform.overview();
        const auto seconds = static_cast<unsigned>(sending_wave_.samples / voice_sample_rate);
        char duration[24]{};
        std::snprintf(duration, sizeof(duration), "%02u:%02u", seconds / 60, seconds % 60);
        auto *dur = label(panel, duration, 160, 244, 160, green, markdown_fonts_.heading, 30);
        lv_obj_set_style_text_align(dur, LV_TEXT_ALIGN_CENTER, 0);
    }

    // 48-bar log-scaled RecordingWaveform centered at y=282..342 (384px wide).
    auto *wave = lv_obj_create(panel);
    lv_obj_remove_style_all(wave);
    lv_obj_remove_flag(wave, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(wave, 48, 282);
    lv_obj_set_size(wave, 384, 58);
    lv_obj_add_event_cb(
        wave,
        [](lv_event_t *e) {
            const auto *ui = static_cast<UI *>(lv_event_get_user_data(e));
            lv_area_t a;
            lv_obj_get_coords(lv_event_get_target_obj(e), &a);
            const auto peaks =
                ui->recording ? ui->recording_waveform.snapshot() : ui->sending_wave_.peaks;
            const int filled =
                ui->recording
                    ? 384
                    : static_cast<int>(std::min<long>(
                          372L, std::lround(118.0 * std::log1p(lv_tick_elaps(ui->send_started_) /
                                                               450.0))));
            const auto height = [](int v) -> int {
                return static_cast<int>(
                    std::lround(24.0 * std::log1p(std::abs(v) / 48.0) / std::log1p(32768.0 / 48.0)));
            };
            draw_segment(e, a, 0, 26, 383, 26, border, 1);
            if (!ui->recording && filled > 0)
                draw_segment(e, a, 0, 26, filled, 26, green, 2);
            for (std::size_t i = 0; i < peaks.size(); ++i) {
                const int x = static_cast<int>(i) * 8 + 2;
                const int hi = height(peaks[i].high);
                const int lo = height(peaks[i].low);
                draw_segment(e, a, x, 26 - hi, x, 26 + lo, x < filled ? green : muted, 4);
            }
            for (int x = 0; x <= 384; x += 96)
                draw_segment(e, a, x, 52, x, 56, border, 1);
        },
        LV_EVENT_DRAW_MAIN, this);
    animate_redraw(wave, 20);
    orbit_->show(recording ? OrbitScene::record : OrbitScene::wait);

    shape(footer_, 56, 0, 368, 1, 0, border);
    if (recording) {
        pill_button(footer_, "Cancel", 68, 14, 146, 44, accent, ink, [this]() {
            recording = false;
            voice_working = busy = true;
            render();
            dispatch(Action::discard_recording);
        });
        pill_button(footer_, "Send", 232, 14, 180, 44, green, paper,
                    [this]() { on_ai_click(); });
    } else {
        auto *f = label(footer_, "Submitting voice message...", 56, 24, 368, muted, detail_font_, 24);
        lv_obj_set_style_text_align(f, LV_TEXT_ALIGN_CENTER, 0);
    }
}

void UI::render_thinking() {
    orbit_->sky(body_, 480, 352);
    auto *t = label(body_, "Thinking.", 40, 232, 400, ink, display_font_, 44);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    auto *sub = label(body_, "Okou is working on your request", 48, 282, 384, muted, detail_font_, 26);
    lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_CENTER, 0);
    orbit_->show(OrbitScene::wait);

    shape(footer_, 56, 0, 368, 1, 0, border);
    pill_button(footer_, "Refresh", 120, 14, 140, 42, accent, ink,
                [this]() { dispatch(Action::refresh); });
    pill_button(footer_, LV_SYMBOL_SETTINGS, 280, 14, 80, 42, accent, ink, [this]() {
        page = Page::settings;
        render();
    });
}

void UI::render_alert_card(const char *title, const char *hint, const char *primary_label,
                           Action primary_action, const char *secondary_label,
                           Action secondary_action) {
    auto *page_layer = lv_obj_create(body_);
    lv_obj_remove_style_all(page_layer);
    lv_obj_remove_flag(page_layer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(page_layer, 30, 48);
    lv_obj_set_size(page_layer, 376, 236);
    shape(page_layer, 6, fold_size, 370, 236 - fold_size, 0, accent);
    auto *panel = folded_sheet(page_layer, 0, 0, 370, 230);

    auto *t = label(panel, title, 22, 26, 310, on_sheet, display_font_, 86);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    auto *h = label(panel, hint, 22, 124, 326, sheet_detail, font_, 84);
    lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);

    orbit_->show(OrbitScene::marker, 198);

    shape(footer_, 56, 0, 368, 1, 0, border);
    if (primary_label && secondary_label) {
        pill_button(footer_, secondary_label, 68, 14, 156, 44, accent, ink,
                    [this, secondary_action]() { dispatch(secondary_action); });
        pill_button(footer_, primary_label, 240, 14, 172, 44, green, paper,
                    [this, primary_action]() { dispatch(primary_action); });
    } else if (primary_label) {
        pill_button(footer_, primary_label, 140, 14, 200, 44, green, paper,
                    [this, primary_action]() { dispatch(primary_action); });
    }
}

void UI::render_reader() {
    std::vector<std::size_t> replies;
    std::vector<std::string> ids;
    for (std::size_t i = 0; i < messages.size(); ++i) {
        if (messages[i].role == "user")
            continue;
        replies.push_back(i);
        ids.push_back(messages[i].id);
    }
    navigation_.layout(std::move(ids));
    const int pos = navigation_.position();
    const int count = static_cast<int>(replies.size());
    const bool latest = (pos == count - 1);

    if (latest && !messages.empty() && messages.back().role == "user" &&
        !messages.back().terminal && (status.empty() || status == "Message accepted")) {
        render_thinking();
        return;
    }

    if (pos < 0) {
        orbit_->sky(body_, 480, 352);
        auto *tap = lv_obj_create(body_);
        lv_obj_remove_style_all(tap);
        lv_obj_set_pos(tap, 140, 40);
        lv_obj_set_size(tap, 200, 180);
        attach_click(tap, [this]() { orbit_->nudge(); });

        const bool opening = busy;
        const char *title = opening             ? "Opening chat."
                            : thread_id.empty() ? "Chat unavailable."
                            : messages.empty()  ? "Ready when\nyou are."
                                                : "No reply yet.";
        auto *t = label(body_, title, 40, 224, 400, ink, display_font_, 92);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        orbit_->show(opening             ? OrbitScene::wait
                     : thread_id.empty() ? OrbitScene::marker
                                         : OrbitScene::ready);

        shape(footer_, 56, 0, 368, 1, 0, border);
        if (thread_id.empty()) {
            pill_button(footer_, "Retry", 96, 14, 140, 44, green, paper,
                        [this]() { dispatch(Action::refresh); });
            pill_button(footer_, LV_SYMBOL_SETTINGS, 260, 14, 120, 44, accent, ink, [this]() {
                page = Page::settings;
                render();
            });
        } else {
            pill_button(footer_, LV_SYMBOL_AUDIO "  Talk", 120, 14, 168, 44, green, paper,
                        [this]() { on_ai_click(); });
            pill_button(footer_, LV_SYMBOL_SETTINGS, 304, 14, 68, 44, accent, ink, [this]() {
                page = Page::settings;
                render();
            });
        }
        return;
    }

    // Folded cream Markdown sheet on the left, history rail on the right.
    constexpr int sheet_x = 24;
    constexpr int sheet_y = 10;
    constexpr int sheet_width = 386;
    constexpr int sheet_height = 330;
    constexpr int shadow_offset = 6;
    constexpr int sheet_right = sheet_x + sheet_width;
    constexpr int text_width = sheet_width - 36;
    constexpr int rail_x = 438;

    auto *page_layer = lv_obj_create(body_);
    lv_obj_remove_style_all(page_layer);
    lv_obj_remove_flag(page_layer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(page_layer, sheet_x, sheet_y);
    lv_obj_set_size(page_layer, sheet_width + shadow_offset, sheet_height + shadow_offset);
    shape(page_layer, shadow_offset, fold_size, sheet_width,
          sheet_height + shadow_offset - fold_size, 0, accent);
    auto *sheet = folded_sheet(page_layer, 0, 0, sheet_width, sheet_height);

    if (turn_direction_) {
        lv_anim_t turn;
        lv_anim_init(&turn);
        lv_anim_set_var(&turn, page_layer);
        lv_anim_set_exec_cb(
            &turn, [](void *obj, int32_t y) { lv_obj_set_y(static_cast<lv_obj_t *>(obj), y); });
        lv_anim_set_values(&turn, sheet_y + turn_direction_ * 12, sheet_y);
        lv_anim_set_duration(&turn, 180);
        lv_anim_set_path_cb(&turn, lv_anim_path_ease_out);
        lv_anim_start(&turn);
        turn_direction_ = 0;
    }

    {
        const auto &reply = messages[replies[pos]];
        const bool dated = !reply.local_sent_at.empty();
        if (dated) {
            label(sheet, reply.local_sent_at, 18, 10, text_width - 20, sheet_detail, detail_font_,
                  20);
        }
        const int body_top = dated ? 36 : 16;

        // Touch-scrollable clip container for long Markdown replies!
        auto *scroller = lv_obj_create(sheet);
        lv_obj_remove_style_all(scroller);
        lv_obj_set_pos(scroller, 18, body_top);
        lv_obj_set_size(scroller, text_width, sheet_height - body_top - 14);
        lv_obj_set_style_bg_color(scroller, lv_color_hex(face), 0);
        lv_obj_set_style_bg_opa(scroller, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(scroller, lv_color_hex(on_sheet), 0);
        lv_obj_set_scroll_dir(scroller, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(scroller, LV_SCROLLBAR_MODE_AUTO);

        std::string title;
        markdown_body(scroller, reply.text, text_width - 4, markdown_fonts_, title);
        if (!title.empty()) {
            label(sheet, title, 18, dated ? 32 : 12, text_width - 14, on_sheet,
                  markdown_fonts_.heading, 34);
            const int top = dated ? 70 : 52;
            lv_obj_set_y(scroller, top);
            lv_obj_set_height(scroller, sheet_height - top - 14);
        }
    }

    // Right-side History Rail (pin newest reply at bottom, show up to 5 nodes).
    const int max_visible = 5;
    const int start = std::max(0, std::min(pos - 1, count - max_visible));
    const int visible = std::min(max_visible, count);
    const auto dots = [&](std::size_t n, int y) {
        for (std::size_t j = 0; j < std::min<std::size_t>(n, 5); ++j)
            shape(body_, rail_x + 5 + static_cast<int>(j) * 5, y, 3, 3, 1, gold);
    };
    for (int j = 0; j < visible; ++j) {
        const int k = (j == visible - 1) ? (count - 1) : (start + j);
        const int y = 300 - (visible - 1 - j) * 56;
        if (j) {
            if (k == start + j) {
                shape(body_, rail_x, y - 48, 2, 44, 0, accent);
            } else {
                shape(body_, rail_x, y - 48, 2, 16, 0, accent);
                shape(body_, rail_x, y - 24, 2, 18, 0, accent);
            }
        }
        dots(replies[k] - (k ? replies[k - 1] + 1 : 0), y - 26);
        if (k == pos) {
            shape(body_, sheet_right, y, rail_x - sheet_right - 12, 2, 0, muted);
            orbit_->show(OrbitScene::bookmark, 48 + y);
            const int dist = count - 1 - pos;
            if (dist > 0) {
                label(body_, std::to_string(dist), rail_x + 14, y - 9, 26, green, detail_font_, 20);
            }
        } else {
            shape(body_, rail_x - 4, y, 10, 2, 0, muted);
        }
    }
    dots(messages.size() - (replies.empty() ? 0 : replies.back() + 1), 324);

    // Touch action footer: [ Older ] [ Talk ] [ Newer ] [ Settings ]
    shape(footer_, 56, 0, 368, 1, 0, border);
    pill_button(footer_, LV_SYMBOL_LEFT, 58, 14, 62, 44, pos > 0 ? accent : 0x1b2638,
                pos > 0 ? ink : border, [this, pos]() {
                    if (pos > 0) {
                        navigation_.step_reply(false);
                        turn_direction_ = -1;
                        render();
                    }
                });
    pill_button(footer_, LV_SYMBOL_AUDIO "  Talk", 132, 14, 150, 44, green, paper,
                [this]() { on_ai_click(); });
    pill_button(footer_, LV_SYMBOL_RIGHT, 294, 14, 62, 44, pos + 1 < count ? accent : 0x1b2638,
                pos + 1 < count ? ink : border, [this, pos, count]() {
                    if (pos + 1 < count) {
                        navigation_.step_reply(true);
                        turn_direction_ = 1;
                        render();
                    }
                });
    pill_button(footer_, LV_SYMBOL_SETTINGS, 368, 14, 54, 44, accent, ink, [this]() {
        page = Page::settings;
        render();
    });
}

void UI::render_settings() {
    label(body_, "Settings", 36, 14, 300, ink, display_font_, 42);

    struct Row {
        const char *title;
        std::string detail;
        Action action;
    };
    const Row rows[] = {
        {"Switch workspace", org_id.empty() ? "Not signed in" : org_id, Action::switch_workspace},
        {"Sign out", "Clear credentials on this device", Action::logout},
        {"Refresh chat", "Sync latest conversation history", Action::refresh},
        {"EspHub Bootloader", "Enter OTA update mode", Action::enter_bootloader},
    };

    for (int i = 0; i < 4; ++i) {
        auto *box = lv_obj_create(body_);
        lv_obj_remove_style_all(box);
        lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(box, 32, 68 + i * 68);
        lv_obj_set_size(box, 368, 58);
        lv_obj_set_style_radius(box, 10, 0);
        lv_obj_set_style_bg_color(box, lv_color_hex(i == 0 ? green : accent), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_80, LV_STATE_PRESSED);

        label(box, rows[i].title, 16, 8, 336, i == 0 ? paper : ink, markdown_fonts_.bold, 24);
        label(box, rows[i].detail, 16, 33, 336, i == 0 ? on_sheet : muted, detail_font_, 20);
        const Action act = rows[i].action;
        attach_click(box, [this, act]() {
            if (act == Action::refresh)
                page = Page::chat;
            dispatch(act);
        });
    }
    orbit_->show(OrbitScene::marker, 146);

    shape(footer_, 56, 0, 368, 1, 0, border);
    pill_button(footer_, "Back", 160, 14, 160, 44, accent, ink, [this]() {
        page = Page::chat;
        render();
    });
}

void UI::render() {
    render_header();
    if (page == Page::chat && recording && recording_clock_)
        return;
    recording_clock_ = nullptr;
    lv_obj_clean(body_);
    lv_obj_clean(footer_);

    if (page == Page::chat && recording) {
        render_voice();
        return;
    }
    if (page == Page::login) {
        render_login();
        return;
    }
    if (page == Page::settings) {
        render_settings();
        return;
    }
    if (uncertain || voice_pending || submitting || status == "Network unavailable") {
        const bool retained = voice_pending && !busy;
        const bool offline = (status == "Network unavailable");
        if (!uncertain && !retained && !offline) {
            render_voice();
            return;
        }
        if (uncertain) {
            render_alert_card("Delivery unconfirmed", "Refresh chat to check delivery.", "Refresh",
                              Action::refresh, nullptr, Action::none);
        } else if (retained) {
            render_alert_card("Recording saved", "Your voice clip is kept in memory.", "Retry",
                              Action::retry_voice, "Discard", Action::discard_recording);
        } else {
            render_alert_card("Offline", "Check Wi-Fi connection and retry.", "Reconnect",
                              Action::refresh, "Chat", Action::none);
        }
        return;
    }
    render_reader();
}

} // namespace okou
