// SPDX-License-Identifier: MIT
// Independent implementation of Ably's published JSON wire protocol v6.
#include "ably_protocol.hpp"
#include <algorithm>
#include <climits>
#include <stdexcept>

namespace okou::realtime_detail {

std::string text(const Json &j, const char *key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

std::int64_t number(const Json &j, const char *key, std::int64_t fallback) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_number_integer())
        return fallback;
    if (it->is_number_unsigned() && it->get<std::uint64_t>() > static_cast<std::uint64_t>(INT64_MAX))
        return fallback;
    return it->get<std::int64_t>();
}

bool safe_id(const std::string &id) {
    return !id.empty() && id.size() <= 256 &&
           std::all_of(id.begin(), id.end(), [](unsigned char c) {
               return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                      c == '-' || c == '_';
           });
}

Json begin(const std::string &user, const std::string &org, const std::string &thread) {
    return {{"channel", "user-org:" + user + ":" + org},
            {"message_event", "chatThreadMessageCreated:" + thread},
            {"detail_event", "chatThreadDetailChanged:" + thread},
            {"attached", false},
            {"transport", false},
            {"key", ""},
            {"serial", ""}};
}

void lost(Json &state) {
    state["attached"] = false;
    state["transport"] = false;
}

Json step(Json &state, const Json &message) {
    Json result{{"send", Json::array()},
                {"refresh", false},
                {"reconnect", false},
                {"auth", false},
                {"fatal", false}};
    if (!message.is_object())
        return result;
    const auto action = number(message, "action", -1);
    const auto channel = text(message, "channel");
    const bool ours = channel == state.at("channel");
    if (action == 4) { // CONNECTED, including AUTH confirmation
        if (message.contains("connectionDetails")) {
            auto key = text(message["connectionDetails"], "connectionKey");
            if (!key.empty() && key.size() <= 4096)
                state["key"] = std::move(key);
        }
        if (!state.at("transport").get<bool>()) {
            state["transport"] = true;
            Json attach{{"action", 10}, {"channel", state["channel"]}, {"flags", 1 << 18}};
            if (state["serial"] != "")
                attach["channelSerial"] = state["serial"];
            result["send"].push_back(std::move(attach));
        }
    } else if (action == 11 && ours && state.at("transport").get<bool>()) { // ATTACHED
        result["refresh"] = !state["attached"].get<bool>() || !(number(message, "flags") & 4);
        state["attached"] = true;
    } else if (action == 15 && ours && state.at("attached").get<bool>()) { // MESSAGE
        if (message.contains("messages") && message["messages"].is_array()) {
            for (const auto &item : message["messages"]) {
                const auto name = text(item, "name");
                if (name == state["message_event"] || name == state["detail_event"]) {
                    result["refresh"] = true;
                    break;
                }
            }
        }
    } else if (action == 17) { // AUTH challenge
        result["auth"] = true;
    } else if (action == 6 || action == 8 || action == 9 || (action == 13 && ours)) {
        if (!channel.empty() && !ours)
            return result;
        std::int64_t code = 0, status = 0;
        if (message.contains("error") && message["error"].is_object()) {
            code = number(message["error"], "code");
            status = number(message["error"], "statusCode");
        }
        const bool token_error = code >= 40140 && code < 40150;
        result["auth"] = token_error;
        result["fatal"] =
            !token_error && (status == 401 || status == 403 || (code >= 40000 && code < 50000));
        result["reconnect"] = true;
        lost(state);
    }
    if (ours && state["attached"].get<bool>() && (action == 11 || action == 15)) {
        const auto serial = text(message, "channelSerial");
        if (!serial.empty() && serial.size() <= 4096)
            state["serial"] = serial;
    }
    return result;
}

Json token_request_body(const Json &request, const std::string &user) {
    if (!request.is_object())
        throw std::runtime_error("Invalid Ably TokenRequest");
    const auto key = text(request, "keyName");
    if (key.empty() || key.size() > 256 ||
        !std::all_of(key.begin(), key.end(), [](unsigned char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                   c == '.' || c == '-' || c == '_';
        }))
        throw std::runtime_error("Invalid Ably key name");
    for (const auto *field : {"mac", "nonce"})
        if (text(request, field).empty() || text(request, field).size() > 4096)
            throw std::runtime_error("Invalid Ably TokenRequest");
    if (number(request, "timestamp") <= 0)
        throw std::runtime_error("Invalid Ably timestamp");
    const auto client = text(request, "clientId");
    if (!client.empty() && client != user)
        throw std::runtime_error("Ably identity mismatch");
    Json body = Json::object();
    for (const auto *field :
         {"keyName", "ttl", "capability", "clientId", "timestamp", "nonce", "mac"})
        if (request.contains(field))
            body[field] = request[field];
    return body;
}

} // namespace okou::realtime_detail
