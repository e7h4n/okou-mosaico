// SPDX-License-Identifier: MIT
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifndef OKOU_API_ORIGIN_STR
#define OKOU_API_ORIGIN_STR "https://api.okou.ai"
#endif

#ifndef OKOU_OAUTH_CLIENT_ID_STR
#define OKOU_OAUTH_CLIENT_ID_STR "wiB7Kvft2hb1eVZ9"
#endif

#ifndef OKOU_MOSAICO_VERSION_STR
#define OKOU_MOSAICO_VERSION_STR "0.1.0"
#endif

namespace okou {

using Json = nlohmann::json;

struct Config {
    std::string api_origin = OKOU_API_ORIGIN_STR;
    std::string oauth_issuer;
    std::string oauth_client_id = OKOU_OAUTH_CLIENT_ID_STR;
    std::string oauth_resource = std::string(OKOU_API_ORIGIN_STR) + "/mcp";
    std::string data_dir = "/data";
};

struct HttpResponse {
    long status = 0;
    std::string body;
    std::map<std::string, std::string> headers;

    Json json() const {
        return Json::parse(body);
    }
};

class HttpError : public std::runtime_error {
  public:
    long status;
    bool uncertain;
    int transport_err;
    std::string oauth_error;

    HttpError(long status_code, std::string message, bool is_uncertain = false, int err = 0,
              std::string_view oauth_err = "none")
        : std::runtime_error(std::move(message)), status(status_code), uncertain(is_uncertain),
          transport_err(err), oauth_error(oauth_err) {}
};

struct Tokens {
    std::string access_token;
    std::string refresh_token;
    std::string user_id;
    std::string org_id;
    std::int64_t expires_at = 0;
};

struct DeviceCode {
    std::string device_code;
    std::string user_code;
    std::string verification_uri;
    std::string verification_uri_complete;
    int interval = 5;
    int expires_in = 600;
};

enum class PollState { pending, slow_down, authorized, denied, expired };

struct PollResult {
    PollState state = PollState::pending;
    Tokens tokens;
};

struct Message {
    std::string id;
    std::string role;
    std::string text;
    bool terminal = false;
    std::string local_sent_at{};
    std::string run_id{};
};

struct SendResult {
    std::string client_event_id;
    bool uncertain = false;
};

struct BatteryStatus {
    int percent = -1;
    bool charging = false;
};

inline constexpr std::uint32_t voice_sample_rate = 16000U;
inline constexpr std::chrono::seconds min_voice_duration{1};
inline constexpr std::size_t min_voice_samples =
    static_cast<std::size_t>(voice_sample_rate) *
    static_cast<std::size_t>(min_voice_duration.count());
inline constexpr std::size_t max_voice_seconds = 180U; // 3 min = ~5.76 MB in 16 MB PSRAM
inline constexpr std::size_t max_voice_samples =
    static_cast<std::size_t>(voice_sample_rate) * max_voice_seconds;

constexpr bool voice_recording_too_short(std::size_t samples) noexcept {
    return samples < min_voice_samples;
}

} // namespace okou
