// SPDX-License-Identifier: MIT
// Native Okou MCP client for ESP-Mosaico, following okou-zero's documented HTTP wire contracts.
#include "client.hpp"
#include "esp_log.h"
#include "gzip.hpp"
#include "esp_random.h"
#include "psa/crypto.h"
#include "storage.hpp"
#include "wav_encoder.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <functional>
#include <map>
#include <set>
#include <sstream>

namespace okou {
namespace {

constexpr char TAG[] = "okou_client";
constexpr std::size_t max_events = 4096;
constexpr std::size_t max_messages = 100;
// Matches the HTTP body limit that bounded snapshots before they were stored compressed.
constexpr std::size_t max_snapshot_bytes = 4U * 1024U * 1024U;

constexpr char mosaico_context[] =
    "The user sent this message from an Espressif ESP-Mosaico handheld. Its 480x480 rounded AMOLED "
    "screen displays Markdown on a touch-scrollable folded card fitting about 8-10 lines of text "
    "at a time. Lead with the answer and keep replies crisp and scannable. "
    "Markdown links show only their labels and cannot be opened on the handheld. When a link is "
    "needed, include it in the reply and tell the user to open this chat on their phone or "
    "computer to complete the action. "
    "Since this client only sends voice messages and the user expects transcription, run the "
    "supplied `okou transcribe` command first without announcing it.";

[[noreturn]] void invalid() {
    throw std::runtime_error("Invalid or oversized server protocol response");
}

std::string str(const Json &j, const char *key) {
    auto i = j.find(key);
    if (i == j.end() || i->is_null())
        return {};
    if (!i->is_string())
        invalid();
    return i->get<std::string>();
}

std::int64_t seq(const Json &j, const char *key) {
    if (!j.contains(key) || j[key].is_null())
        return 0;
    if (!j[key].is_number_integer())
        invalid();
    auto v = j[key].get<std::int64_t>();
    if (v < 0)
        invalid();
    return v;
}

bool flag(const Json &j, const char *key) {
    if (!j.contains(key))
        return false;
    if (!j[key].is_boolean())
        invalid();
    return j[key].get<bool>();
}

std::string clipped(std::string s, std::size_t maximum) {
    if (s.size() <= maximum)
        return s;
    auto n = maximum;
    while (n && (static_cast<unsigned char>(s[n]) & 192) == 128)
        --n;
    s.resize(n);
    return s;
}

std::string assistant_text(const std::string &content) {
    static const std::string review =
        "Action or unsupported content: review in Okou Web. This client cannot approve actions.";
    for (const char *marker : {"/permissions", "/connectors/", "/mail/drafts/", "/authorizations/",
                               "/ssh/", "/computer-use/"})
        if (content.find(marker) != std::string::npos)
            return clipped(content, 16384 - review.size() - 1) + "\n" + review;
    return clipped(content, 16384);
}

bool is_uuid(const std::string &s) {
    if (s.size() != 36)
        return false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[i] != '-')
                return false;
        } else if (!std::isxdigit(static_cast<unsigned char>(s[i])))
            return false;
    }
    return true;
}

std::int64_t days_from_civil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return static_cast<std::int64_t>(era) * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

std::string local_sent_time(const std::string &stamp) {
    if (stamp.size() < 20 || stamp.size() > 40)
        return {};
    int Y = 0, M = 0, D = 0, h = 0, m = 0, s = 0;
    if (std::sscanf(stamp.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &Y, &M, &D, &h, &m, &s) != 6)
        return {};
    if (M < 1 || M > 12 || D < 1 || D > 31 || h < 0 || h > 23 || m < 0 || m > 59 || s < 0 || s > 60)
        return {};
    std::int64_t utc_sec =
        days_from_civil(Y, static_cast<unsigned>(M), static_cast<unsigned>(D)) * 86400LL +
        h * 3600LL + m * 60LL + s;
    const auto tz_pos = stamp.find_first_of("Z+-", 19);
    if (tz_pos != std::string::npos && stamp[tz_pos] != 'Z') {
        int oh = 0, om = 0;
        if (std::sscanf(stamp.c_str() + tz_pos + 1, "%2d:%2d", &oh, &om) == 2 && oh <= 23 &&
            om <= 59) {
            const std::int64_t off = oh * 3600LL + om * 60LL;
            utc_sec -= (stamp[tz_pos] == '+' ? off : -off);
        }
    }
    const std::time_t instant = static_cast<std::time_t>(utc_sec);
    std::tm local{};
    char text[24]{};
    if (!localtime_r(&instant, &local) ||
        !std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &local))
        return {};
    return text;
}

Json visible_row(const Json &row) {
    Json safe = Json::object();
    for (const char *k : {"id", "chatThreadId", "seqId", "eventType", "runId", "revokesEventId"})
        if (row.contains(k))
            safe[k] = row[k];
    if (str(row, "eventType") == "output.message") {
        auto p = row.find("payload");
        if (p != row.end() && p->is_object())
            safe["payload"] = {{"content", assistant_text(str(*p, "content"))}};
        const auto stamp = row.find("createdAt");
        if (stamp != row.end() && stamp->is_string() &&
            stamp->get_ref<const std::string &>().size() <= 40)
            safe["createdAt"] = *stamp;
    }
    return safe;
}

void validate_thread(const std::string &id) {
    if (!is_uuid(id))
        throw std::runtime_error("Invalid thread identity");
}

void cursor(std::int64_t n, const std::string &id) {
    if ((n == 0 && !id.empty()) || (n > 0 && !is_uuid(id)))
        invalid();
}

class MissingToolResource final : public HttpError {
  public:
    MissingToolResource() : HttpError(404, "Resource unavailable") {}
};

Json parsed(const std::string &s) {
    try {
        return Json::parse(s);
    } catch (...) {
        invalid();
    }
}

void success(const HttpResponse &r) {
    if (r.status < 200 || r.status >= 300)
        throw HttpError(r.status, "HTTP request failed (" + std::to_string(r.status) + ")",
                        r.status >= 500);
}

std::string scoped_path(const Config &c, const Tokens &t, const std::string &prefix,
                        const std::string &key_suffix) {
    if (c.data_dir.empty() || t.user_id.empty() || t.org_id.empty())
        throw std::runtime_error("Private data directory and identity required");
    const std::string scope = c.api_origin + "\n" + t.user_id + "\n" + t.org_id + "\n" + key_suffix;
    unsigned char digest[32]{};
    std::size_t digest_len = 0;
    if (psa_crypto_init() != PSA_SUCCESS ||
        psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const uint8_t *>(scope.data()),
                         scope.size(), digest, sizeof(digest), &digest_len) != PSA_SUCCESS ||
        digest_len != sizeof(digest)) {
        throw std::runtime_error("SHA-256 hash failed");
    }
    static constexpr char hex[] = "0123456789abcdef";
    std::string key;
    key.reserve(32);
    for (int i = 0; i < 16; ++i) { // 128-bit hex prefix fits cleanly inside LittleFS filename limits
        key.push_back(hex[digest[i] >> 4]);
        key.push_back(hex[digest[i] & 0x0F]);
    }
    return c.data_dir + "/" + prefix + key + ".json";
}

std::string pending_path(const Config &c, const Tokens &t, const std::string &thread) {
    return scoped_path(c, t, "p-", thread);
}

Json load_pending(const std::string &path) {
    if (!storage::exists(path))
        return nullptr;
    auto j = storage::read_json(path);
    if (j.empty() || !is_uuid(str(j, "clientEventId")))
        invalid();
    return j;
}

struct History {
    std::vector<Json> rows;
    bool found = false;
};

History read_history(const std::string &thread, const std::function<Json(Json)> &page,
                     const std::function<Json(const std::string &)> &archive,
                     const std::string &looking, const std::vector<Json> &cached) {
    validate_thread(thread);
    for (int attempt = 0; attempt < 2; ++attempt) {
        History out;
        std::int64_t n = 0;
        std::string id;
        std::set<std::string> seen;
        std::size_t count = 0;
        if (attempt == 0 && !cached.empty()) {
            out.rows = cached;
            n = seq(cached.back(), "seqId");
            id = str(cached.back(), "id");
            for (const auto &row : cached)
                seen.insert(str(row, "id"));
        }
        auto consume = [&](const Json &row) {
            auto next = seq(row, "seqId");
            auto rid = str(row, "id");
            auto run = str(row, "runId");
            auto revoke = str(row, "revokesEventId");
            if (str(row, "eventType").size() > 128 || (!run.empty() && !is_uuid(run)) ||
                (!revoke.empty() && !is_uuid(revoke)))
                invalid();
            if (str(row, "chatThreadId") != thread || next <= n || !is_uuid(rid) ||
                !seen.insert(rid).second || ++count > max_events)
                invalid();
            n = next;
            id = rid;
            if (!looking.empty() && (rid == looking || revoke == looking) &&
                str(row, "eventType") == "input.prompt")
                out.found = true;
            out.rows.push_back(visible_row(row));
            if (out.rows.size() > max_messages)
                out.rows.erase(out.rows.begin());
        };
        try {
            Json args = {{"threadId", thread}, {"limit", 50}};
            auto next_page = [&] {
                if (n) {
                    args["sinceSeqId"] = n;
                    args["sinceEventId"] = id;
                }
                return page(args);
            };
            auto p = next_page();
            const auto &baseline = p.at("snapshot");
            if (n == 0 && !baseline.is_null()) {
                auto end = seq(baseline, "lastSeqId");
                auto eid = str(baseline, "lastEventId");
                cursor(end, eid);
                auto rows = archive(str(baseline, "url"));
                if (!rows.is_array())
                    invalid();
                for (const auto &row : rows)
                    consume(row);
                if (n != end || id != eid)
                    invalid();
            }
            for (std::size_t pages = 0; pages < max_events; ++pages) {
                auto rows = p.at("rows");
                if (!rows.is_array() || rows.size() > 50)
                    invalid();
                bool more = flag(p, "hasMore");
                if (more && rows.empty())
                    invalid();
                for (auto &row : rows) {
                    row["id"] = row.at("eventId");
                    row["chatThreadId"] = row.at("threadId");
                    consume(row);
                }
                auto c = p.at("cursor");
                cursor(seq(c, "lastSeqId"), str(c, "lastEventId"));
                if (seq(c, "lastSeqId") != n || str(c, "lastEventId") != id)
                    invalid();
                if (!more)
                    return out;
                p = next_page();
            }
            invalid();
        } catch (const HttpError &e) {
            if (e.status == 410 && attempt == 0)
                continue;
            throw;
        }
    }
    invalid();
}

std::vector<Message> present(const History &h) {
    std::set<std::string> revoked;
    std::map<std::string, std::string> input_origins;
    for (const auto &r : h.rows) {
        auto target = str(r, "revokesEventId");
        if (target.empty())
            continue;
        revoked.insert(target);
        if (str(r, "eventType").rfind("input.", 0) == 0) {
            auto prior = input_origins.find(target);
            input_origins.emplace(str(r, "id"),
                                  prior == input_origins.end() ? target : prior->second);
        }
    }
    std::vector<Message> out;
    std::map<std::string, std::vector<std::size_t>> runs;
    for (const auto &r : h.rows) {
        auto id = str(r, "id");
        auto type = str(r, "eventType");
        auto run = str(r, "runId");
        if (revoked.count(id))
            continue;
        auto p = r.value("payload", Json::object());
        if (!p.is_object())
            p = Json::object();
        Message m{id, "", "", false};
        m.run_id = run;
        if (type.rfind("input.", 0) == 0) {
            m.role = "user";
            if (auto origin = input_origins.find(id); origin != input_origins.end())
                m.id = origin->second;
        } else if (type == "output.message") {
            m.role = "assistant";
            m.local_sent_at = local_sent_time(str(r, "createdAt"));
            m.text = str(p, "content");
        } else if (type == "output.error") {
            m.role = "system";
            m.text = "Response error. Review in Okou Web.";
        } else if (type == "run.completed" || type == "run.failed" || type == "run.cancelled") {
            if (!run.empty() && runs.count(run)) {
                for (auto index : runs[run])
                    out[index].terminal = true;
                if (type != "run.completed")
                    out.push_back({id, "system",
                                   type == "run.failed" ? "Run failed" : "Run cancelled", true});
            }
            continue;
        } else if (type.find("approval") != std::string::npos ||
                   type.find("action") != std::string::npos ||
                   type.find("permission") != std::string::npos) {
            m.role = "system";
            m.text = "Action requires review in Okou Web. This client cannot approve it.";
        } else {
            continue;
        }
        if (m.role != "user" && m.text.empty())
            continue;
        m.text = clipped(std::move(m.text), 16384);
        if (!run.empty())
            runs[run].push_back(out.size());
        out.push_back(std::move(m));
    }
    return out;
}

} // namespace

Client::Client(Config config, Http &http, Tokens tokens)
    : config_(std::move(config)), http_(http), tokens_(std::move(tokens)) {}

void Client::set_tokens(Tokens tokens) {
    if (tokens.user_id != tokens_.user_id || tokens.org_id != tokens_.org_id) {
        history_thread_.clear();
        history_rows_.clear();
    }
    tokens_ = std::move(tokens);
}

Json Client::tool(const std::string &name, Json arguments) {
    constexpr char version[] = "2026-07-28";
    const auto id = uuid();
    const Json meta = {{"io.modelcontextprotocol/protocolVersion", version},
                       {"io.modelcontextprotocol/clientCapabilities", Json::object()},
                       {"io.modelcontextprotocol/clientInfo",
                        {{"name", "okou-mosaico"}, {"version", OKOU_MOSAICO_VERSION_STR}}}};
    const Json request = {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"method", "tools/call"},
        {"params", {{"name", name}, {"arguments", std::move(arguments)}, {"_meta", meta}}}};
    const auto r =
        http_.request("POST", config_.api_origin + "/mcp", request.dump(), tokens_.access_token,
                      {{"Accept", "application/json, text/event-stream"},
                       {"Content-Type", "application/json"},
                       {"MCP-Protocol-Version", version},
                       {"MCP-Method", "tools/call"},
                       {"MCP-Name", name}});
    success(r);
    auto decode = [&](const Json &reply) -> Json {
        if (str(reply, "jsonrpc") != "2.0" || str(reply, "id") != id || !reply.contains("result"))
            invalid();
        const auto &result = reply.at("result");
        if (!result.contains("structuredContent"))
            invalid();
        const auto &data = result.at("structuredContent");
        if (!data.is_object())
            invalid();
        if (result.value("isError", false)) {
            const auto code = str(data.value("error", Json::object()), "code");
            if (code == "NOT_FOUND")
                throw MissingToolResource();
            if (code == "CHAT_EVENTS_EXPIRED")
                throw HttpError(410, "History cursor expired");
            if (code == "CONFLICT")
                throw HttpError(409, "Conflicting input");
            if (code == "BAD_REQUEST" || code == "FORBIDDEN" || code == "UNAUTHORIZED")
                throw HttpError(code == "BAD_REQUEST" ? 400
                                : code == "FORBIDDEN" ? 403
                                                      : 401,
                                "Tool request rejected");
            throw HttpError(0, "MCP tool failed", true);
        }
        return data;
    };
    const auto ct = r.headers.find("content-type");
    if (ct != r.headers.end() && ct->second.rfind("text/event-stream", 0) == 0) {
        std::istringstream stream(r.body);
        std::string line, data;
        while (std::getline(stream, line)) {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.empty() && !data.empty()) {
                auto message = parsed(data);
                if (message.contains("id") && message["id"] == id)
                    return decode(message);
                data.clear();
            } else if (line.rfind("data:", 0) == 0) {
                data += line.substr(5) + "\n";
            }
        }
        invalid();
    }
    return decode(parsed(r.body));
}

Json Client::history_snapshot(const std::string &url) {
    if (url.rfind("https://", 0) != 0 || url.find('#') != std::string::npos ||
        url.find('@') != std::string::npos)
        throw std::runtime_error("Snapshot URL must use HTTPS");
    auto r = http_.request("GET", url);
    success(r);
    // Snapshots are stored as gzip NDJSON with Content-Encoding: gzip, and esp_http_client
    // does not decode content encodings.
    const auto encoding = r.headers.find("content-encoding");
    if (encoding != r.headers.end() && encoding->second == "gzip")
        r.body = gunzip(r.body, max_snapshot_bytes);
    if (!r.body.empty() && r.body.back() != '\n')
        invalid();
    Json rows = Json::array();
    std::istringstream lines(r.body);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.empty() || line == "\r")
            invalid();
        if (rows.size() >= max_events)
            invalid();
        rows.push_back(parsed(line));
    }
    return rows;
}

std::string Client::fixed_thread_id() {
    const auto path = scoped_path(config_, tokens_, "t-", "mosaico");
    const auto record = storage::read_json(path);
    auto id = str(record, "threadId");
    const bool ready = flag(record, "ready");
    const auto check_id = [&](const Json &body) {
        if (str(body, "threadId") != id)
            invalid();
    };
    if (is_uuid(id) && ready) {
        try {
            tool("get_chat_messages", {{"threadId", id}, {"limit", 1}});
            return id;
        } catch (const MissingToolResource &) {
        }
        id.clear();
    }
    if (!is_uuid(id)) {
        id = uuid();
        storage::write_json_atomic(path, {{"threadId", id}, {"ready", false}});
    }
    check_id(tool("create_chat_thread", {{"clientThreadId", id}, {"title", "ESP-Mosaico"}}));
    storage::write_json_atomic(path, {{"threadId", id}, {"ready", true}});
    ESP_LOGI(TAG, "Bound fixed ESP-Mosaico thread");
    return id;
}

std::vector<Message> Client::history(const std::string &thread) {
    auto path = pending_path(config_, tokens_, thread);
    auto pending = load_pending(path);
    if (!pending.is_null() && str(pending, "threadId") != thread)
        invalid();
    auto looking = pending.is_null() ? std::string() : str(pending, "clientEventId");
    auto result = read_history(
        thread, [&](Json args) { return tool("get_chat_messages", std::move(args)); },
        [&](const std::string &u) { return history_snapshot(u); }, looking,
        history_thread_ == thread ? history_rows_ : std::vector<Json>{});
    if (result.found)
        storage::remove_file(path);
    auto messages = present(result);
    history_thread_ = thread;
    history_rows_ = std::move(result.rows);
    return messages;
}

bool Client::has_pending_send(const std::string &thread_id) const {
    validate_thread(thread_id);
    auto pending = load_pending(pending_path(config_, tokens_, thread_id));
    if (!pending.is_null() && str(pending, "threadId") != thread_id)
        invalid();
    return !pending.is_null();
}

std::string Client::upload_voice(const std::vector<std::int16_t> &pcm) {
    if (pcm.empty() || pcm.size() > max_voice_samples)
        throw std::runtime_error("Recording out of bounds");
    auto audio = encode_wav_16k_mono(pcm);
    auto prepared =
        tool("prepare_voice_upload", {{"filename", "recording.wav"}, {"size", audio.size()}});
    auto id = str(prepared, "id");
    auto url = str(prepared, "uploadUrl");
    if (!is_uuid(id) || url.empty())
        invalid();
    auto headers =
        prepared.value("uploadHeaders", Json::object()).get<std::map<std::string, std::string>>();
    headers["Content-Type"] = "audio/wav";
    std::string_view bytes(reinterpret_cast<const char *>(audio.data()), audio.size());
    success(http_.request("PUT", url, bytes, "", headers));
    if (str(tool("complete_voice_upload", {{"id", id}}), "id") != id)
        invalid();
    return id;
}

SendResult Client::send_voice(const std::string &thread_id, const std::string &file_id) {
    if (!is_uuid(file_id))
        throw std::runtime_error("Invalid voice clip identity");
    validate_thread(thread_id);
    auto path = pending_path(config_, tokens_, thread_id);
    auto pending = load_pending(path);
    if (!pending.is_null())
        return {str(pending, "clientEventId"), true};
    auto id = uuid();
    const Json parts = Json::array({
        {{"type", "voice"}, {"clips", Json::array({{{"fileId", file_id}}})}},
        {{"type", "additional_info"}, {"text", mosaico_context}},
    });
    Json body = {{"threadId", thread_id},
                 {"clientEventId", id},
                 {"userMessage", {{"version", 1}, {"parts", parts}}}};
    storage::write_json_exclusive(path, {{"clientEventId", id}, {"threadId", thread_id}});
    try {
        auto result = tool("send_chat_message", body);
        if (str(result, "threadId") != thread_id || str(result, "eventId") != id)
            return {id, true};
        storage::remove_file(path);
        return {id, false};
    } catch (const HttpError &e) {
        if (e.status >= 400 && e.status < 500 && e.status != 408 && e.status != 409 &&
            !e.uncertain) {
            storage::remove_file(path);
            throw;
        }
        return {id, true};
    } catch (...) {
        return {id, true};
    }
}

Json Client::realtime_token() {
    auto t = tool("get_chat_realtime_token", Json::object());
    for (const char *k : {"keyName", "nonce", "mac", "capability", "clientId"})
        if (str(t, k).empty())
            invalid();
    if (!t.contains("timestamp") || !t["timestamp"].is_number_integer() ||
        seq(t, "timestamp") == 0 || str(t, "clientId") != tokens_.user_id)
        invalid();
    if (t.contains("ttl") && (!t["ttl"].is_number_integer() || seq(t, "ttl") == 0))
        invalid();
    return t;
}

std::string Client::uuid() {
    unsigned char bytes[16];
    esp_fill_random(bytes, sizeof(bytes));
    bytes[6] = (bytes[6] & 0x0FU) | 0x40U;
    bytes[8] = (bytes[8] & 0x3FU) | 0x80U;
    static constexpr char h[] = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10)
            out.push_back('-');
        out.push_back(h[bytes[i] >> 4]);
        out.push_back(h[bytes[i] & 0x0F]);
    }
    return out;
}

} // namespace okou
