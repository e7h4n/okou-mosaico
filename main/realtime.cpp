// SPDX-License-Identifier: MIT
// Ably Realtime WebSocket v6 subscriber over esp_websocket_client.
#include "realtime.hpp"
#include "ably_protocol.hpp"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "http_client.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <deque>
#include <mutex>

namespace okou {
namespace {
constexpr char TAG[] = "okou_realtime";
} // namespace

struct Realtime::Impl {
    using Clock = std::chrono::steady_clock;

    std::function<Json()> provider;
    std::string user;
    Notify refresh_history;
    StatusCb on_status;
    std::atomic_bool stopping{false};
    std::mutex queue_mutex;
    SemaphoreHandle_t wake_sem = nullptr;
    SemaphoreHandle_t done_sem = nullptr;
    TaskHandle_t task_handle = nullptr;

    struct Frame {
        bool closed;
        std::string data;
    };
    std::deque<Frame> queue;
    std::size_t queue_bytes = 0;
    bool overflow = false;
    std::string rx_accum;
    Json state;
    std::string token;
    std::int64_t refresh_at = 0;

    Impl(std::function<Json()> p, std::string u, const std::string &org, const std::string &thread,
         Notify refresh, StatusCb status_cb)
        : provider(std::move(p)), user(std::move(u)), refresh_history(std::move(refresh)),
          on_status(std::move(status_cb)), state(realtime_detail::begin(user, org, thread)) {
        if (!provider || !refresh_history || !realtime_detail::safe_id(user) ||
            !realtime_detail::safe_id(org))
            throw std::invalid_argument("Invalid realtime subscriber");
        wake_sem = xSemaphoreCreateBinary();
        done_sem = xSemaphoreCreateBinary();
    }

    ~Impl() {
        stopping.store(true);
        if (wake_sem)
            xSemaphoreGive(wake_sem);
        if (done_sem && task_handle)
            xSemaphoreTake(done_sem, pdMS_TO_TICKS(15000));
        if (wake_sem)
            vSemaphoreDelete(wake_sem);
        if (done_sem)
            vSemaphoreDelete(done_sem);
    }

    static std::int64_t now_ms() {
        return static_cast<std::int64_t>(std::time(nullptr)) * 1000LL;
    }

    void set_connected(bool connected) {
        if (on_status && !stopping.load())
            on_status(connected);
    }

    void obtain_token() {
        auto request = realtime_detail::token_request_body(provider(), user);
        if (stopping.load())
            return;
        Http http(&stopping);
        const auto response = http.request(
            "POST",
            "https://rest.ably.io/keys/" + Http::encode(request["keyName"].get<std::string>()) +
                "/requestToken",
            request.dump(), {}, {{"Content-Type", "application/json"}, {"X-Ably-Version", "1.2"}});
        if (response.status < 200 || response.status >= 300)
            throw std::runtime_error("Ably token exchange failed");
        auto details = response.json();
        auto next = realtime_detail::text(details, "token");
        const auto expires = realtime_detail::number(details, "expires");
        const auto now = now_ms();
        if (next.empty() || next.size() > 16384 || expires <= now + 1000)
            throw std::runtime_error("Invalid or expired Ably token");
        const auto identity = realtime_detail::text(details, "clientId");
        if (!identity.empty() && identity != user)
            throw std::runtime_error("Ably identity mismatch");
        token = std::move(next);
        refresh_at = expires - std::min<std::int64_t>(30000, (expires - now) / 5);
    }

    void push_frame(bool closed, std::string data) {
        std::lock_guard<std::mutex> lock(queue_mutex);
        if (data.size() > 256U * 1024U || queue.size() >= 64 ||
            queue_bytes + data.size() > 512U * 1024U) {
            overflow = true;
        } else {
            queue_bytes += data.size();
            queue.push_back({closed, std::move(data)});
        }
        if (wake_sem)
            xSemaphoreGive(wake_sem);
    }

    static void ws_event_handler(void *arg, esp_event_base_t, int32_t event_id, void *event_data) {
        auto *self = static_cast<Impl *>(arg);
        if (self->stopping.load())
            return;
        auto *d = static_cast<esp_websocket_event_data_t *>(event_data);
        if (event_id == WEBSOCKET_EVENT_DATA && d && d->data_ptr) {
            if (d->op_code == 0x08) { // close frame
                self->push_frame(true, {});
                return;
            }
            if (d->op_code != 0x01 && d->op_code != 0x00) // text or continuation
                return;
            if (d->payload_offset == 0)
                self->rx_accum.clear();
            if (self->rx_accum.size() + static_cast<std::size_t>(d->data_len) <= 256U * 1024U)
                self->rx_accum.append(d->data_ptr, static_cast<std::size_t>(d->data_len));
            if (d->payload_offset + d->data_len >= d->payload_len && !self->rx_accum.empty()) {
                self->push_frame(false, std::move(self->rx_accum));
                self->rx_accum.clear();
            }
        } else if (event_id == WEBSOCKET_EVENT_DISCONNECTED || event_id == WEBSOCKET_EVENT_ERROR ||
                   event_id == WEBSOCKET_EVENT_CLOSED) {
            self->push_frame(true, {});
        }
    }

    bool send(esp_websocket_client_handle_t ws, const Json &j) {
        if (stopping.load() || !esp_websocket_client_is_connected(ws))
            return false;
        const std::string payload = j.dump();
        return esp_websocket_client_send_text(ws, payload.data(), static_cast<int>(payload.size()),
                                              pdMS_TO_TICKS(5000)) >= 0;
    }

    bool wait_ms(int ms) {
        if (stopping.load())
            return true;
        xSemaphoreTake(wake_sem, pdMS_TO_TICKS(ms));
        return stopping.load();
    }

    bool run_connection(esp_websocket_client_handle_t ws) {
        auto last_rx = Clock::now();
        auto deadline = last_rx + std::chrono::seconds(15);
        auto auth_deadline = Clock::time_point::max();
        auto ping_deadline = Clock::time_point::max();
        std::int64_t max_idle_ms = 15000;
        bool auth_pending = false;

        while (!stopping.load()) {
            std::deque<Frame> batch;
            {
                std::lock_guard<std::mutex> lock(queue_mutex);
                if (overflow)
                    return false;
                batch.swap(queue);
                queue_bytes = 0;
            }
            if (batch.empty()) {
                xSemaphoreTake(wake_sem, pdMS_TO_TICKS(150));
                std::lock_guard<std::mutex> lock(queue_mutex);
                if (overflow)
                    return false;
                batch.swap(queue);
                queue_bytes = 0;
            }

            bool auth_requested = false;
            for (const auto &frame : batch) {
                if (stopping.load() || frame.closed)
                    return false;
                const auto parsed = Json::parse(frame.data, nullptr, false);
                if (parsed.is_discarded() || (!parsed.is_object() && !parsed.is_array()))
                    return false;
                const auto messages = parsed.is_array() ? parsed : Json::array({parsed});
                for (const auto &message : messages) {
                    if (!message.is_object())
                        return false;
                    last_rx = Clock::now();
                    const auto action = realtime_detail::number(message, "action", -1);
                    if (action == 0 && realtime_detail::text(message, "id") == "okou-idle")
                        ping_deadline = Clock::time_point::max();
                    if (action == 4) {
                        if (!state.at("transport").get<bool>())
                            deadline = Clock::now() + std::chrono::seconds(15);
                        auth_pending = false;
                        auth_deadline = Clock::time_point::max();
                        if (message.contains("connectionDetails") &&
                            message["connectionDetails"].is_object()) {
                            const auto idle = realtime_detail::number(message["connectionDetails"],
                                                                      "maxIdleInterval", 15000);
                            if (idle >= 0 && idle <= 120000)
                                max_idle_ms = idle;
                        }
                    }
                    const auto effects = realtime_detail::step(state, message);
                    if (state.at("attached").get<bool>())
                        set_connected(true);
                    for (const auto &cmd : effects["send"])
                        if (!send(ws, cmd))
                            return false;
                    if (effects["refresh"].get<bool>() && !stopping.load())
                        refresh_history();
                    if (effects["fatal"].get<bool>()) {
                        stopping.store(true);
                        return false;
                    }
                    if (effects["reconnect"].get<bool>()) {
                        if (effects["auth"].get<bool>())
                            token.clear();
                        return false;
                    }
                    auth_requested = auth_requested || effects["auth"].get<bool>();
                }
            }

            const auto now = Clock::now();
            if ((!state.at("attached").get<bool>() && now > deadline) || now > auth_deadline ||
                now > ping_deadline ||
                (max_idle_ms > 0 && now - last_rx > std::chrono::milliseconds(max_idle_ms + 10000)))
                return false;

            if (!auth_pending && state.at("transport").get<bool>() &&
                (auth_requested || now_ms() >= refresh_at)) {
                obtain_token();
                if (!send(ws, {{"action", 17}, {"auth", {{"accessToken", token}}}}))
                    return false;
                auth_pending = true;
                auth_deadline = Clock::now() + std::chrono::seconds(15);
            }
            if (state.at("transport").get<bool>() && ping_deadline == Clock::time_point::max() &&
                now - last_rx > std::chrono::seconds(10)) {
                if (!send(ws, {{"action", 0}, {"id", "okou-idle"}}))
                    return false;
                ping_deadline = Clock::now() + std::chrono::seconds(10);
            }
        }
        return false;
    }

    void run() noexcept {
        unsigned failures = 0;
        while (!stopping.load()) {
            const auto attempt_started = Clock::now();
            try {
                if (token.empty() || now_ms() >= refresh_at)
                    obtain_token();
                if (stopping.load())
                    break;
                {
                    std::lock_guard<std::mutex> lock(queue_mutex);
                    queue.clear();
                    queue_bytes = 0;
                    overflow = false;
                }
                rx_accum.clear();
                realtime_detail::lost(state);
                std::string url = "wss://realtime.ably.io/"
                                  "?v=6&format=json&echo=false&heartbeats=true&clientId=" +
                                  Http::encode(user) + "&accessToken=" + Http::encode(token);
                const auto key = realtime_detail::text(state, "key");
                if (!key.empty())
                    url += "&resume=" + Http::encode(key);

                esp_websocket_client_config_t ws_cfg = {};
                ws_cfg.uri = url.c_str();
                ws_cfg.crt_bundle_attach = esp_crt_bundle_attach;
                ws_cfg.disable_auto_reconnect = true;
                ws_cfg.buffer_size = 8192;
                ws_cfg.network_timeout_ms = 10000;
                ws_cfg.task_stack = 8192;

                esp_websocket_client_handle_t ws = esp_websocket_client_init(&ws_cfg);
                if (!ws)
                    throw std::runtime_error("WebSocket init failed");
                esp_websocket_register_events(ws, WEBSOCKET_EVENT_ANY, ws_event_handler, this);
                if (esp_websocket_client_start(ws) == ESP_OK) {
                    try {
                        run_connection(ws);
                    } catch (...) {
                    }
                    esp_websocket_client_stop(ws);
                }
                esp_websocket_client_destroy(ws);
                realtime_detail::lost(state);
                set_connected(false);
            } catch (...) {
                ESP_LOGW(TAG, "Realtime session retry scheduled");
                set_connected(false);
            }
            if (stopping.load())
                break;
            if (Clock::now() - attempt_started >= std::chrono::seconds(30))
                failures = 0;
            else
                failures = std::min(failures + 1, 6U);
            const int base_ms = 1000 << failures;
            const int cap_ms = std::min(base_ms, 60000);
            const int jitter = static_cast<int>(esp_random() % static_cast<std::uint32_t>(cap_ms / 2 + 1));
            wait_ms(cap_ms / 2 + jitter);
        }
        set_connected(false);
        if (done_sem)
            xSemaphoreGive(done_sem);
    }

    static void task_entry(void *arg) {
        static_cast<Impl *>(arg)->run();
        vTaskDelete(nullptr);
    }
};

Realtime::Realtime(std::function<Json()> token_provider, std::string user_id, std::string org_id,
                   std::string thread_id, Notify refresh_history, StatusCb on_status)
    : impl_(std::make_unique<Impl>(std::move(token_provider), std::move(user_id), std::move(org_id),
                                   std::move(thread_id), std::move(refresh_history),
                                   std::move(on_status))) {
    xTaskCreateWithCaps(Impl::task_entry, "okou_rt", 12288, impl_.get(), 4, &impl_->task_handle,
                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

Realtime::~Realtime() = default;

} // namespace okou
