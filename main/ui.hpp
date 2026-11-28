// SPDX-License-Identifier: MIT
#pragma once
#include "chat_navigation.hpp"
#include "lvgl.h"
#include "markdown.hpp"
#include "okou_config.hpp"
#include "recording_waveform.hpp"
#include <chrono>
#include <ctime>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okou {

class PocketOrbit;

enum class Page { login, chat, settings };

enum class Action {
    none,
    login,
    cancel_login,
    refresh,
    start_recording,
    send_voice,
    discard_recording,
    skip_short_recording,
    retry_voice,
    switch_workspace,
    logout,
    enter_bootloader,
};

class UI {
  public:
    using ActionCallback = std::function<void(Action)>;

    Page page = Page::login;
    std::vector<Message> messages;
    std::string thread_id;
    std::string status = "Tap Sign in to connect";
    std::string org_id;
    std::string user_code;
    std::string verification_uri;
    std::string verification_uri_complete;
    BatteryStatus battery;
    RecordingWaveform recording_waveform;
    bool wifi_online = false;
    bool realtime_connected = false;
    bool busy = false;
    bool recording = false;
    bool uncertain = false;
    bool submitting = false;
    bool voice_pending = false;
    bool voice_working = false;
    std::chrono::steady_clock::time_point recording_started{};

    UI(lv_display_t *display, ActionCallback on_action);
    ~UI();
    UI(const UI &) = delete;
    UI &operator=(const UI &) = delete;

    void render();
    void on_ai_click();
    void on_ai_long_press();

    void open_thread(const std::string &id);
    void reset_account();
    void complete_send(const std::string &id, const SendResult &result);
    void update_history(std::vector<Message> history);
    void reconcile_send(const std::string &id, bool pending);
    bool take_local_reply();
    void update_recording_clock();
    void update_clock();
    bool recording_too_short(
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) const;

  private:
    ActionCallback on_action_;
    lv_obj_t *root_ = nullptr;
    lv_obj_t *header_ = nullptr;
    lv_obj_t *body_ = nullptr;
    lv_obj_t *footer_ = nullptr;
    lv_obj_t *clock_ = nullptr;
    lv_obj_t *recording_clock_ = nullptr;
    std::time_t clock_minute_ = -1;
    long recording_seconds_ = -1;

    const lv_font_t *font_ = nullptr;
    const lv_font_t *detail_font_ = nullptr;
    const lv_font_t *greeting_font_ = nullptr;
    const lv_font_t *display_font_ = nullptr;
    std::vector<lv_font_t *> loaded_fonts_;
    MarkdownFonts markdown_fonts_;

    std::unique_ptr<PocketOrbit> orbit_;
    std::string pending_reply_to_;
    ChatNavigation navigation_;
    std::vector<Message> acknowledged_messages_;
    RecordingWaveform::Overview sending_wave_;
    uint32_t send_started_ = 0;
    int turn_direction_ = 0;

    void dispatch(Action action);
    void render_header();
    void render_login();
    void render_voice();
    void render_thinking();
    void render_reader();
    void render_settings();
    void render_alert_card(const char *title, const char *hint, const char *primary_label,
                           Action primary_action, const char *secondary_label,
                           Action secondary_action);

    lv_obj_t *label(lv_obj_t *parent, const std::string &text, int x, int y, int width,
                    std::uint32_t color, const lv_font_t *font = nullptr, int height = 0);
    lv_obj_t *pill_button(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                          std::uint32_t bg, std::uint32_t fg, std::function<void()> cb);
};

} // namespace okou
