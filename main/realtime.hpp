// SPDX-License-Identifier: MIT
#pragma once
#include "okou_config.hpp"
#include <functional>
#include <memory>
#include <string>

namespace okou {

class Realtime {
  public:
    using Notify = std::function<void()>;
    using StatusCb = std::function<void(bool connected)>;

    Realtime(std::function<Json()> token_provider, std::string user_id, std::string org_id,
             std::string thread_id, Notify refresh_history, StatusCb on_status = {});
    ~Realtime();
    Realtime(const Realtime &) = delete;
    Realtime &operator=(const Realtime &) = delete;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace okou
