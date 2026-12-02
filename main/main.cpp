// SPDX-License-Identifier: MIT
// Okou for ESP-Mosaico: native voice + folded Markdown client built on EspHub SDK & LVGL 9.
#include "audio.hpp"
#include "auth.hpp"
#include "bsp/esp_mosaico.h"
#include "client.hpp"
#include "eh_agent.h"
#include "eh_agent_ext.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hardware.hpp"
#include "http_client.hpp"
#include "okou_config.hpp"
#include "realtime.hpp"
#include "storage.hpp"
#include "ui.hpp"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>

namespace okou {
namespace {

constexpr char TAG[] = "okou_mosaico";
using UiUpdate = std::function<void(UI &)>;

class Engine {
  public:
    explicit Engine(Config config)
        : session_(std::make_shared<Session>(std::move(config))) {
        task_sem_ = xSemaphoreCreateBinary();
    }

    void bind_ui(UI *ui) {
        ui_ = ui;
        xTaskCreateWithCaps(worker_entry, "okou_work", 16384, this, 5, &worker_task_,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }

    bool drain_ui() {
        std::deque<UiUpdate> batch;
        {
            std::lock_guard<std::mutex> lock(ui_mutex_);
            batch.swap(ui_updates_);
        }
        if (batch.empty() || !ui_)
            return false;
        for (auto &fn : batch)
            fn(*ui_);
        return true;
    }

    void initialize() {
        enqueue([this] {
            auto s = load_session();
            // Wait briefly for Wi-Fi and SNTP so TLS certificates validate cleanly.
            for (int i = 0; i < 40 && !stopping_; ++i) {
                if (std::time(nullptr) > 1700000000L)
                    break;
                vTaskDelay(pdMS_TO_TICKS(250));
            }
            std::lock_guard<std::mutex> guard(s->io);
            s->tokens = s->auth.load();
            if (s->tokens.access_token.empty()) {
                emit([](UI &ui) {
                    ui.page = Page::login;
                    ui.busy = false;
                    ui.status = "Tap Sign in to connect";
                });
                return;
            }
            s->client = std::make_unique<Client>(s->config, s->http, s->tokens);
            ensure(*s);
            emit([org = s->tokens.org_id](UI &ui) {
                ui.org_id = org;
                ui.page = Page::chat;
                ui.busy = true;
                ui.status = "Opening your chat...";
            });
            open_fixed_chat();
        });
    }

    void handle_hub_message(UI &ui) {
        std::unique_ptr<char, decltype(&std::free)> message(eh_message_receive(), std::free);
        if (!message)
            return;
        const auto envelope = Json::parse(message.get(), nullptr, false);
        if (!envelope.contains("id") || !envelope["id"].is_string() ||
            !envelope.contains("payload") || envelope["payload"] != Json{{"action", "sign_in"}})
            return;
        const auto id = envelope["id"].get<std::string>();
        if (ui.page != Page::login || ui.busy || !ui.user_code.empty()) {
            eh_message_send(R"({"action":"sign_in","state":"unavailable"})", id.c_str());
            return;
        }
        ui.busy = true;
        login(id);
    }

    void handle_action(Action action) {
        switch (action) {
        case Action::login:
            login();
            break;
        case Action::cancel_login:
            cancel_login();
            break;
        case Action::refresh:
            if (selected_thread_.empty())
                open_fixed_chat();
            else
                refresh_history();
            break;
        case Action::start_recording:
            hw::haptic_tap(24);
            voice(false, selected_thread_);
            break;
        case Action::send_voice:
            hw::haptic_tap(30);
            voice(true, selected_thread_);
            break;
        case Action::retry_voice:
            retry_voice();
            break;
        case Action::discard_recording:
            discard_voice(false);
            break;
        case Action::skip_short_recording:
            discard_voice(true);
            break;
        case Action::switch_workspace:
            logout_and_relogin();
            break;
        case Action::logout:
            logout();
            break;
        case Action::enter_bootloader:
            ESP_LOGI(TAG, "Entering EspHub Bootloader mode");
            eh_enter_bootloader();
            break;
        case Action::none:
            break;
        }
    }

  private:
    struct Session {
        Config config;
        std::atomic_bool cancelled{false};
        Http http{&cancelled};
        OAuth auth;
        Tokens tokens;
        std::unique_ptr<Client> client;
        std::mutex io;
        explicit Session(Config cfg) : config(std::move(cfg)), auth(config, http) {}
    };

    UI *ui_ = nullptr;
    std::mutex session_mutex_;
    std::shared_ptr<Session> session_;
    std::unique_ptr<Realtime> realtime_;
    std::unique_ptr<AudioCapture> audio_;
    std::vector<std::int16_t> voice_pcm_;
    std::string voice_file_id_;
    std::string voice_thread_;
    std::string selected_thread_;
    std::atomic_bool stopping_{false};
    std::atomic_bool login_cancelled_{false};
    std::atomic_bool history_pending_{false};

    std::mutex task_mutex_;
    std::deque<std::function<void()>> tasks_;
    SemaphoreHandle_t task_sem_ = nullptr;
    TaskHandle_t worker_task_ = nullptr;

    std::mutex ui_mutex_;
    std::deque<UiUpdate> ui_updates_;

    std::shared_ptr<Session> load_session() {
        std::lock_guard<std::mutex> lock(session_mutex_);
        return session_;
    }

    void emit(UiUpdate update) {
        std::lock_guard<std::mutex> lock(ui_mutex_);
        ui_updates_.push_back(std::move(update));
    }

    void enqueue(std::function<void()> task) {
        {
            std::lock_guard<std::mutex> lock(task_mutex_);
            tasks_.push_back(std::move(task));
        }
        if (task_sem_)
            xSemaphoreGive(task_sem_);
    }

    void ensure(Session &s) {
        if (!s.client)
            throw std::runtime_error("Sign in to continue");
        const auto now = static_cast<std::int64_t>(std::time(nullptr));
        if (s.tokens.expires_at <= now + 60) {
            s.tokens = s.auth.refresh(s.tokens);
            s.auth.save(s.tokens);
            s.client->set_tokens(s.tokens);
        }
    }

    void handle_error(const std::exception &ex, long status_code = 0) {
        ESP_LOGW(TAG, "Operation error (status=%ld): %s", status_code, ex.what());
        const long st = status_code;
        std::string msg = (st == 401)   ? "Sign-in expired; sign in again"
                          : (st == 403) ? "Access not granted; check scopes"
                                        : "Network unavailable";
        emit([msg, st](UI &ui) {
            ui.status = msg;
            ui.busy = false;
            if (st == 401) {
                ui.page = Page::login;
                ui.user_code.clear();
                ui.verification_uri.clear();
                ui.verification_uri_complete.clear();
            }
        });
    }

    void start_realtime(const std::shared_ptr<Session> &s, const std::string &thread_id) {
        realtime_.reset();
        realtime_ = std::make_unique<Realtime>(
            [this, s] {
                std::lock_guard<std::mutex> guard(s->io);
                if (s->cancelled.load())
                    throw std::runtime_error("Session closed");
                ensure(*s);
                return s->client->realtime_token();
            },
            s->tokens.user_id, s->tokens.org_id, thread_id,
            [this] {
                if (!stopping_)
                    refresh_history();
            },
            [this](bool connected) {
                emit([connected](UI &ui) { ui.realtime_connected = connected; });
            });
    }

    void cancel_login() {
        login_cancelled_.store(true);
        auto s = load_session();
        s->cancelled.store(true);
        emit([](UI &ui) {
            ui.busy = false;
            ui.user_code.clear();
            ui.verification_uri.clear();
            ui.verification_uri_complete.clear();
            ui.status = "Tap Sign in to connect";
        });
    }

    void login(std::string reply_to = {}) {
        login_cancelled_.store(false);
        emit([](UI &ui) {
            ui.page = Page::login;
            ui.busy = true;
            ui.user_code.clear();
            ui.verification_uri.clear();
            ui.verification_uri_complete.clear();
            ui.status = "Requesting device code...";
        });
        enqueue([this, reply_to = std::move(reply_to)] {
            realtime_.reset();
            auto s = load_session();
            s->cancelled.store(false);
            DeviceCode code;
            {
                std::lock_guard<std::mutex> guard(s->io);
                code = s->auth.begin();
            }
            if (login_cancelled_.load())
                return;
            emit([code](UI &ui) {
                ui.page = Page::login;
                ui.busy = true;
                ui.user_code = code.user_code;
                ui.verification_uri = code.verification_uri;
                ui.verification_uri_complete = code.verification_uri_complete;
                ui.status = "Choose your workspace when approving";
            });
            if (!reply_to.empty()) {
                const auto reply = Json{{"action", "sign_in"},
                                        {"state", "awaiting_approval"},
                                        {"verification_uri", code.verification_uri},
                                        {"verification_uri_complete", code.verification_uri_complete},
                                        {"user_code", code.user_code},
                                        {"expires_in", code.expires_in}}.dump();
                eh_message_send(reply.c_str(), reply_to.c_str());
            }

            const auto deadline =
                std::chrono::steady_clock::now() + std::chrono::seconds(code.expires_in);
            int interval = std::max(2, code.interval);
            while (!stopping_ && !login_cancelled_.load() &&
                   std::chrono::steady_clock::now() < deadline) {
                for (int waited = 0; waited < interval * 4 && !stopping_ && !login_cancelled_.load();
                     ++waited) {
                    vTaskDelay(pdMS_TO_TICKS(250));
                }
                if (stopping_ || login_cancelled_.load() ||
                    std::chrono::steady_clock::now() >= deadline)
                    break;
                PollResult res;
                {
                    std::lock_guard<std::mutex> guard(s->io);
                    res = s->auth.poll(code);
                }
                if (res.state == PollState::pending)
                    continue;
                if (res.state == PollState::slow_down) {
                    interval += 5;
                    continue;
                }
                if (res.state == PollState::denied || res.state == PollState::expired) {
                    emit([](UI &ui) {
                        ui.busy = false;
                        ui.user_code.clear();
                        ui.verification_uri.clear();
                        ui.verification_uri_complete.clear();
                        ui.status = "Code expired or denied; tap Try again";
                    });
                    return;
                }
                {
                    std::lock_guard<std::mutex> guard(s->io);
                    s->tokens = res.tokens;
                    s->auth.save(s->tokens);
                    s->client = std::make_unique<Client>(s->config, s->http, s->tokens);
                }
                selected_thread_.clear();
                hw::haptic_tap(40);
                emit([org = s->tokens.org_id](UI &ui) {
                    ui.reset_account();
                    ui.org_id = org;
                    ui.page = Page::chat;
                    ui.busy = true;
                    ui.status = "Opening your chat...";
                });
                open_fixed_chat();
                return;
            }
            if (!stopping_ && !login_cancelled_.load()) {
                emit([](UI &ui) {
                    ui.busy = false;
                    ui.user_code.clear();
                    ui.verification_uri.clear();
                    ui.verification_uri_complete.clear();
                    ui.status = "Code expired; tap Try again";
                });
            }
        });
    }

    void open_fixed_chat() {
        enqueue([this] {
            auto s = load_session();
            std::string id;
            {
                std::lock_guard<std::mutex> guard(s->io);
                ensure(*s);
                id = s->client->fixed_thread_id();
            }
            if (id != selected_thread_ || !realtime_) {
                selected_thread_ = id;
                start_realtime(s, id);
            }
            emit([id](UI &ui) {
                if (ui.thread_id != id)
                    ui.open_thread(id);
                ui.busy = true;
                ui.status = "Loading conversation...";
            });
            refresh_history();
        });
    }

    void refresh_history() {
        if (history_pending_.exchange(true))
            return;
        enqueue([this] {
            history_pending_.store(false);
            if (selected_thread_.empty())
                return;
            const std::string id = selected_thread_;
            auto s = load_session();
            std::vector<Message> messages;
            bool pending = false;
            {
                std::lock_guard<std::mutex> guard(s->io);
                ensure(*s);
                messages = s->client->history(id);
                pending = s->client->has_pending_send(id);
            }
            emit([id, messages = std::move(messages), pending](UI &ui) mutable {
                ui.reconcile_send(id, pending);
                if (ui.thread_id == id) {
                    ui.update_history(std::move(messages));
                    if (ui.take_local_reply())
                        hw::haptic_tap(45);
                    if (!ui.recording && !ui.voice_pending && !ui.submitting) {
                        ui.busy = false;
                        if (pending)
                            ui.status = "Send uncertain; do not resend";
                        else
                            ui.status.clear();
                    }
                }
            });
        });
    }

    void voice(bool finish, const std::string &thread_id) {
        enqueue([this, finish, thread_id] {
            auto s = load_session();
            try {
                if (!finish) {
                    voice_thread_ = thread_id;
                    voice_file_id_.clear();
                    voice_pcm_.clear();
                    if (!audio_)
                        audio_ = std::make_unique<AudioCapture>();
                    audio_->start(ui_->recording_waveform);
                    emit([](UI &ui) {
                        ui.recording_started = std::chrono::steady_clock::now();
                        ui.voice_working = false;
                    });
                    return;
                }
                if (audio_)
                    voice_pcm_ = audio_->finish();
                if (voice_recording_too_short(voice_pcm_.size())) {
                    voice_pcm_.clear();
                    emit([](UI &ui) {
                        ui.recording = ui.voice_pending = ui.voice_working = ui.busy = false;
                        ui.status = "Recording too short";
                    });
                    return;
                }
                submit_retained_voice(*s);
            } catch (const std::exception &ex) {
                ESP_LOGW(TAG, "Voice error: %s", ex.what());
                emit([](UI &ui) {
                    ui.recording = ui.submitting = ui.voice_working = ui.busy = false;
                    ui.voice_pending = true;
                    ui.status = "Voice upload failed";
                });
            }
        });
    }

    void retry_voice() {
        emit([](UI &ui) {
            ui.busy = ui.submitting = ui.voice_working = true;
            ui.status = "Retrying voice message...";
        });
        enqueue([this] {
            auto s = load_session();
            try {
                submit_retained_voice(*s);
            } catch (...) {
                emit([](UI &ui) {
                    ui.submitting = ui.voice_working = ui.busy = false;
                    ui.voice_pending = true;
                });
            }
        });
    }

    void submit_retained_voice(Session &s) {
        std::string file_id;
        SendResult result;
        {
            std::lock_guard<std::mutex> guard(s.io);
            ensure(s);
            if (voice_file_id_.empty())
                voice_file_id_ = s.client->upload_voice(voice_pcm_);
            file_id = voice_file_id_;
            result = s.client->send_voice(voice_thread_, file_id);
        }
        voice_pcm_.clear();
        voice_file_id_.clear();
        const std::string tid = voice_thread_;
        emit([tid, result](UI &ui) {
            ui.complete_send(tid, result);
            ui.voice_pending = false;
            ui.voice_working = false;
            ui.busy = false;
            ui.status = result.uncertain ? "Delivery unconfirmed" : "Message accepted";
        });
        refresh_history();
    }

    void discard_voice(bool too_short) {
        enqueue([this, too_short] {
            if (audio_)
                audio_->cancel();
            voice_pcm_.clear();
            voice_file_id_.clear();
            emit([too_short](UI &ui) {
                ui.recording = ui.voice_pending = ui.voice_working = ui.submitting = ui.busy = false;
                ui.status = too_short ? "Recording too short" : "";
            });
        });
    }

    void logout() {
        enqueue([this] {
            realtime_.reset();
            auto s = load_session();
            s->cancelled.store(true);
            {
                std::lock_guard<std::mutex> guard(s->io);
                s->auth.logout(s->tokens);
                s->tokens = {};
                s->client.reset();
            }
            selected_thread_.clear();
            emit([](UI &ui) {
                ui.reset_account();
                ui.page = Page::login;
                ui.status = "Signed out";
            });
        });
    }

    void logout_and_relogin() {
        logout();
        login();
    }

    void run_worker() {
        while (!stopping_) {
            std::function<void()> task;
            {
                std::lock_guard<std::mutex> lock(task_mutex_);
                if (!tasks_.empty()) {
                    task = std::move(tasks_.front());
                    tasks_.pop_front();
                }
            }
            if (!task) {
                xSemaphoreTake(task_sem_, pdMS_TO_TICKS(100));
                continue;
            }
            try {
                task();
            } catch (const HttpError &ex) {
                if (!stopping_)
                    handle_error(ex, ex.status);
            } catch (const std::exception &ex) {
                if (!stopping_)
                    handle_error(ex, 0);
            } catch (...) {
                ESP_LOGE(TAG, "Unknown worker exception");
            }
        }
    }

    static void worker_entry(void *arg) {
        static_cast<Engine *>(arg)->run_worker();
        vTaskDelete(nullptr);
    }
};

} // namespace
} // namespace okou

extern "C" void app_main(void) {
    // Default timezone (Asia/Shanghai; matches ESP-Mosaico default).
    setenv("TZ", "CST-8", 1);
    tzset();

    // The agent manages Wi-Fi and OTA. Applications own clock synchronization.
    ESP_ERROR_CHECK(eh_agent_start());
    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    const esp_err_t sntp_result = esp_netif_sntp_init(&sntp);
    if (sntp_result != ESP_OK) {
        ESP_LOGW(okou::TAG, "SNTP start failed: %s", esp_err_to_name(sntp_result));
    }

    // Mount /data LittleFS for durable OAuth tokens, thread binding, and pending send ledger.
    okou::storage::mount_data_partition();
    okou::hw::init_peripherals();

    // Start CO5300 480x480 AMOLED + CST9220 touch via ESP-Mosaico BSP + LVGL 9 adapter.
    bsp_display_config_t disp_cfg = BSP_DISPLAY_DEFAULT_CONFIG();
    // The BSP's QSPI bus accepts at most eight full-width rows per transfer.
    disp_cfg.buffer_height = 8;
    disp_cfg.enable_touch = true;
    disp_cfg.task_stack_size = 16384;
    lv_display_t *disp = bsp_display_start_with_config(&disp_cfg);
    ESP_ERROR_CHECK(disp ? ESP_OK : ESP_FAIL);

    static okou::Config cfg;
    static okou::Engine engine(cfg);
    std::unique_ptr<okou::UI> ui;

    if (bsp_display_lock(-1)) {
        ui = std::make_unique<okou::UI>(disp, [](okou::Action a) { engine.handle_action(a); });
        ui->battery = okou::hw::read_battery();
        ui->render();
        bsp_display_unlock();
    }

    static std::atomic_bool ai_clicked{false};
    static std::atomic_bool ai_long_pressed{false};
    okou::hw::init_ai_button([] { ai_clicked.store(true); }, [] { ai_long_pressed.store(true); });

    engine.bind_ui(ui.get());
    engine.initialize();

    TickType_t last_battery_tick = xTaskGetTickCount();
    while (true) {
        const bool clicked = ai_clicked.exchange(false);
        const bool long_pressed = ai_long_pressed.exchange(false);
        const bool battery_due = (xTaskGetTickCount() - last_battery_tick) >= pdMS_TO_TICKS(5000);

        if (bsp_display_lock(50)) {
            bool dirty = engine.drain_ui();
            engine.handle_hub_message(*ui);
            if (clicked) {
                ui->on_ai_click();
                dirty = false; // on_ai_click renders when needed
            }
            if (long_pressed) {
                ui->on_ai_long_press();
                dirty = false;
            }
            if (battery_due) {
                last_battery_tick = xTaskGetTickCount();
                const bool wifi_online = eh_net_has_ip();
                if (wifi_online != ui->wifi_online) {
                    ui->wifi_online = wifi_online;
                    dirty = true;
                }
                const auto next_bat = okou::hw::read_battery();
                if (next_bat.percent != ui->battery.percent ||
                    next_bat.charging != ui->battery.charging) {
                    ui->battery = next_bat;
                    dirty = true;
                }
            }
            if (dirty) {
                ui->render();
            } else {
                ui->update_clock();
                ui->update_recording_clock();
            }
            bsp_display_unlock();
        }
        vTaskDelay(pdMS_TO_TICKS(40));
    }
}
