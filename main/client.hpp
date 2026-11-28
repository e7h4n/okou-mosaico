// SPDX-License-Identifier: MIT
#pragma once
#include "http_client.hpp"
#include "okou_config.hpp"
#include <string>
#include <vector>

namespace okou {

class Client {
  public:
    Client(Config config, Http &http, Tokens tokens);
    void set_tokens(Tokens tokens);
    std::string fixed_thread_id();
    std::vector<Message> history(const std::string &thread_id);
    bool has_pending_send(const std::string &thread_id) const;
    std::string upload_voice(const std::vector<std::int16_t> &pcm);
    SendResult send_voice(const std::string &thread_id, const std::string &file_id);
    Json realtime_token();
    static std::string uuid();

  private:
    Config config_;
    Http &http_;
    Tokens tokens_;
    std::string history_thread_;
    std::vector<Json> history_rows_;

    Json tool(const std::string &name, Json arguments);
    Json history_snapshot(const std::string &url);
};

} // namespace okou
