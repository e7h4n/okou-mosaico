// SPDX-License-Identifier: MIT
#include "http_client.hpp"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace okou {
namespace {

constexpr char TAG[] = "okou_http";

struct HeaderCollector {
    std::map<std::string, std::string> *headers = nullptr;
};

esp_err_t on_http_event(esp_http_client_event_t *evt) {
    if (evt->event_id == HTTP_EVENT_ON_HEADER && evt->user_data && evt->header_key &&
        evt->header_value) {
        auto *collector = static_cast<HeaderCollector *>(evt->user_data);
        std::string key(evt->header_key);
        std::transform(key.begin(), key.end(), key.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        (*collector->headers)[key] = std::string(evt->header_value);
    }
    return ESP_OK;
}

esp_http_client_method_t parse_method(const std::string &method) {
    if (method == "GET")
        return HTTP_METHOD_GET;
    if (method == "POST")
        return HTTP_METHOD_POST;
    if (method == "PUT")
        return HTTP_METHOD_PUT;
    if (method == "DELETE")
        return HTTP_METHOD_DELETE;
    if (method == "PATCH")
        return HTTP_METHOD_PATCH;
    return HTTP_METHOD_GET;
}

} // namespace

Http::Http(std::atomic_bool *cancelled) : cancelled_(cancelled) {}

std::string Http::encode(const std::string &value) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 3 / 2 + 8);
    for (unsigned char c : value) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0F]);
        }
    }
    return out;
}

HttpResponse Http::request(const std::string &method, const std::string &url,
                           std::string_view body, const std::string &bearer,
                           const std::map<std::string, std::string> &headers,
                           std::size_t body_limit) {
    if (cancelled_ && cancelled_->load())
        throw HttpError(0, "Request cancelled", false, ESP_ERR_TIMEOUT);
    if (url.rfind("https://", 0) != 0)
        throw HttpError(0, "HTTPS required", false, ESP_ERR_INVALID_ARG);

    HttpResponse resp;
    HeaderCollector collector{&resp.headers};

    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.method = parse_method(method);
    cfg.timeout_ms = 30000;
    cfg.buffer_size = 4096;
    cfg.buffer_size_tx = 4096;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.disable_auto_redirect = true;
    cfg.event_handler = on_http_event;
    cfg.user_data = &collector;
    cfg.user_agent = "okou-mosaico/" OKOU_MOSAICO_VERSION_STR;

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client)
        throw HttpError(0, "HTTP client allocation failed", false, ESP_ERR_NO_MEM);

    struct Guard {
        esp_http_client_handle_t h;
        ~Guard() {
            esp_http_client_close(h);
            esp_http_client_cleanup(h);
        }
    } guard{client};

    if (!bearer.empty()) {
        std::string auth = "Bearer " + bearer;
        esp_http_client_set_header(client, "Authorization", auth.c_str());
    }
    for (const auto &kv : headers) {
        esp_http_client_set_header(client, kv.first.c_str(), kv.second.c_str());
    }

    const int write_len = static_cast<int>(body.size());
    esp_err_t err = esp_http_client_open(client, write_len);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "HTTP open failed: err=%d", static_cast<int>(err));
        throw HttpError(0, "Network unavailable", false, static_cast<int>(err));
    }

    std::size_t written = 0;
    while (written < body.size()) {
        if (cancelled_ && cancelled_->load())
            throw HttpError(0, "Request cancelled", written > 0, ESP_ERR_TIMEOUT);
        const std::size_t chunk = std::min<std::size_t>(16384U, body.size() - written);
        const int n = esp_http_client_write(client, body.data() + written, static_cast<int>(chunk));
        if (n < 0) {
            ESP_LOGW(TAG, "HTTP write failed after %u bytes", static_cast<unsigned>(written));
            throw HttpError(0, "Upload interrupted", written > 0, ESP_FAIL);
        }
        written += static_cast<std::size_t>(n);
    }

    const int64_t content_len = esp_http_client_fetch_headers(client);
    if (content_len < 0) {
        ESP_LOGW(TAG, "HTTP fetch_headers failed");
        throw HttpError(0, "Response timeout or network error", written > 0, ESP_FAIL);
    }
    if (content_len > 0 && static_cast<std::size_t>(content_len) > body_limit) {
        throw HttpError(0, "Response exceeds size limit", false, ESP_ERR_NO_MEM);
    }
    if (content_len > 0) {
        resp.body.reserve(static_cast<std::size_t>(content_len));
    }

    resp.status = esp_http_client_get_status_code(client);

    char chunk_buf[4096];
    for (;;) {
        if (cancelled_ && cancelled_->load())
            throw HttpError(resp.status, "Request cancelled", true, ESP_ERR_TIMEOUT);
        const int n = esp_http_client_read(client, chunk_buf, sizeof(chunk_buf));
        if (n < 0) {
            throw HttpError(resp.status, "Response read interrupted", true, ESP_FAIL);
        }
        if (n == 0) {
            if (esp_http_client_is_complete_data_received(client))
                break;
            if (esp_http_client_get_errno(client) == EAGAIN)
                continue;
            break;
        }
        if (resp.body.size() + static_cast<std::size_t>(n) > body_limit) {
            throw HttpError(resp.status, "Response exceeds size limit", false, ESP_ERR_NO_MEM);
        }
        resp.body.append(chunk_buf, static_cast<std::size_t>(n));
    }

    return resp;
}

} // namespace okou
