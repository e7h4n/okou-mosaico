// SPDX-License-Identifier: MIT
#pragma once
#include "http_client.hpp"
#include "okou_config.hpp"

namespace okou {

class OAuth {
  public:
    OAuth(Config config, Http &http);
    DeviceCode begin();
    PollResult poll(const DeviceCode &code);
    Tokens refresh(const Tokens &previous);
    Tokens load() const;
    void save(const Tokens &tokens) const;
    void logout(const Tokens &tokens);

  private:
    Config config_;
    Http &http_;
    Json metadata_;

    void discover();
    Tokens parse_tokens(const Json &body, const Tokens &previous = {}) const;
};

} // namespace okou
