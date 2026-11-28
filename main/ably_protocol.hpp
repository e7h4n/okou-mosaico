// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>

namespace okou::realtime_detail {

using Json = nlohmann::json;

std::string text(const Json &j, const char *key);
std::int64_t number(const Json &j, const char *key, std::int64_t fallback = 0);
bool safe_id(const std::string &id);
Json begin(const std::string &user, const std::string &org, const std::string &thread);
void lost(Json &state);
Json step(Json &state, const Json &message);
Json token_request_body(const Json &request, const std::string &user);

} // namespace okou::realtime_detail
