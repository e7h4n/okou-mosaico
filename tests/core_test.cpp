// SPDX-License-Identifier: MIT
// Host unit tests for okou-mosaico pure C++17 core modules.
#include "ably_protocol.hpp"
#include "chat_navigation.hpp"
#include "gzip.hpp"
#include "okou_config.hpp"
#include "recording_waveform.hpp"
#include "wav_encoder.hpp"
#include <cassert>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <zlib.h>

namespace {

std::string gzip(const std::string &plain) {
    z_stream stream{};
    if (deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, 16 + MAX_WBITS, 8,
                     Z_DEFAULT_STRATEGY) != Z_OK)
        throw std::runtime_error("deflateInit2 failed");
    std::string out(deflateBound(&stream, plain.size()), '\0');
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(plain.data()));
    stream.avail_in = static_cast<uInt>(plain.size());
    stream.next_out = reinterpret_cast<Bytef *>(&out[0]);
    stream.avail_out = static_cast<uInt>(out.size());
    const int result = deflate(&stream, Z_FINISH);
    out.resize(stream.total_out);
    deflateEnd(&stream);
    if (result != Z_STREAM_END)
        throw std::runtime_error("deflate failed");
    return out;
}

bool gunzip_throws(const std::string &compressed, std::size_t limit) {
    try {
        (void)okou::gunzip(compressed, limit);
    } catch (const std::runtime_error &) {
        return true;
    }
    return false;
}

void test_gunzip() {
    std::string ndjson;
    for (int i = 1; i <= 300; ++i)
        ndjson += "{\"seqId\":" + std::to_string(i) + ",\"eventType\":\"output.message\"}\n";
    const auto packed = gzip(ndjson);
    assert(packed.size() > 2 && static_cast<unsigned char>(packed[0]) == 0x1f &&
           static_cast<unsigned char>(packed[1]) == 0x8b);
    assert(okou::gunzip(packed, ndjson.size()) == ndjson);
    assert(okou::gunzip(gzip(""), 0).empty());

    assert(gunzip_throws(packed, ndjson.size() - 1));
    assert(gunzip_throws(packed.substr(0, packed.size() - 4), ndjson.size()));
    assert(gunzip_throws(packed + "x", ndjson.size()));
    assert(gunzip_throws(ndjson, ndjson.size()));
    auto corrupt = packed;
    corrupt[corrupt.size() - 8] ^= 0x01; // CRC-32 trailer
    assert(gunzip_throws(corrupt, ndjson.size()));
}

void test_wav_encoder() {
    assert(okou::voice_recording_too_short(0));
    assert(okou::voice_recording_too_short(15999));
    assert(!okou::voice_recording_too_short(16000));

    std::vector<std::int16_t> pcm = {0, 1000, -1000, 32767, -32768};
    auto wav = okou::encode_wav_16k_mono(pcm);
    assert(wav.size() == 44 + pcm.size() * 2);
    assert(std::memcmp(wav.data(), "RIFF", 4) == 0);
    assert(std::memcmp(wav.data() + 8, "WAVE", 4) == 0);
    assert(std::memcmp(wav.data() + 12, "fmt ", 4) == 0);
    assert(std::memcmp(wav.data() + 36, "data", 4) == 0);
    const std::uint32_t sample_rate =
        wav[24] | (wav[25] << 8) | (wav[26] << 16) | (wav[27] << 24);
    assert(sample_rate == 16000U);
    const std::uint32_t data_bytes =
        wav[40] | (wav[41] << 8) | (wav[42] << 16) | (wav[43] << 24);
    assert(data_bytes == pcm.size() * 2);
}

void test_recording_waveform() {
    okou::RecordingWaveform wf;
    std::vector<std::int16_t> block(256, 0);
    block[0] = 12000;
    block[1] = -9000;
    wf.append(block.data(), block.size());
    auto snap = wf.snapshot();
    assert(snap.back().high == 12000);
    assert(snap.back().low == -9000);

    // Feed 120 blocks (> 96 bins) to exercise bin coalescing.
    for (int i = 0; i < 120; ++i) {
        block[0] = static_cast<std::int16_t>(100 * i);
        block[1] = static_cast<std::int16_t>(-100 * i);
        wf.append(block.data(), block.size());
    }
    auto ov = wf.overview();
    assert(ov.samples == 121U * 256U);
    assert(ov.peaks.back().high > 0);
    assert(ov.peaks.back().low < 0);

    wf.clear();
    assert(wf.overview().samples == 0);
}

void test_chat_navigation() {
    okou::ChatNavigation nav;
    nav.layout({"r1", "r2", "r3"});
    assert(nav.position() == 2); // follows newest reply
    nav.measure(500, 200);
    assert(nav.limit() == 300);

    nav.scroll(120);
    assert(nav.offset() == 120);

    // Step older resets offset and pins anchor to r2.
    nav.step_reply(false);
    assert(nav.position() == 1);
    assert(nav.offset() == 0);

    // New reply arrives while anchored on r2 -> stays on r2!
    nav.layout({"r1", "r2", "r3", "r4"});
    assert(nav.position() == 1);

    // Step forward to newest clears anchor.
    nav.step_reply(true);
    nav.step_reply(true);
    assert(nav.position() == 3);
    nav.layout({"r1", "r2", "r3", "r4", "r5"});
    assert(nav.position() == 4);
}

void test_ably_protocol() {
    using namespace okou::realtime_detail;
    auto state = begin("user_123", "org_456", "11111111-2222-3333-4444-555555555555");
    assert(state["channel"] == "user-org:user_123:org_456");

    // CONNECTED -> sends ATTACH with subscribe flag.
    auto fx1 = step(state, {{"action", 4}, {"connectionDetails", {{"connectionKey", "ck_abc"}}}});
    assert(state["key"] == "ck_abc");
    assert(fx1["send"].size() == 1);
    assert(fx1["send"][0]["action"] == 10);
    assert(fx1["send"][0]["channel"] == "user-org:user_123:org_456");

    // ATTACHED -> triggers initial catch-up refresh.
    auto fx2 = step(state, {{"action", 11},
                            {"channel", "user-org:user_123:org_456"},
                            {"channelSerial", "ser_1"},
                            {"flags", 0}});
    assert(fx2["refresh"] == true);
    assert(state["serial"] == "ser_1");

    // MESSAGE matching thread -> triggers refresh.
    auto fx3 = step(
        state,
        {{"action", 15},
         {"channel", "user-org:user_123:org_456"},
         {"channelSerial", "ser_2"},
         {"messages",
          Json::array({{{"name", "chatThreadMessageCreated:11111111-2222-3333-4444-555555555555"}}})}});
    assert(fx3["refresh"] == true);
    assert(state["serial"] == "ser_2");

    // MESSAGE for another thread -> ignored.
    auto fx4 = step(
        state,
        {{"action", 15},
         {"channel", "user-org:user_123:org_456"},
         {"messages", Json::array({{{"name", "chatThreadMessageCreated:other"}}})}});
    assert(fx4["refresh"] == false);

    // AUTH challenge -> requests token renewal.
    auto fx5 = step(state, {{"action", 17}});
    assert(fx5["auth"] == true);

    // Expired token error (40142) -> reconnect + auth, not fatal.
    auto fx6 = step(state, {{"action", 9}, {"error", {{"code", 40142}, {"statusCode", 401}}}});
    assert(fx6["reconnect"] == true);
    assert(fx6["auth"] == true);
    assert(fx6["fatal"] == false);

    // Valid TokenRequest passes; mismatched clientId throws.
    auto req = token_request_body({{"keyName", "app.key"},
                                   {"nonce", "n1"},
                                   {"mac", "m1"},
                                   {"timestamp", 1700000000000LL},
                                   {"clientId", "user_123"}},
                                  "user_123");
    assert(req["keyName"] == "app.key");

    bool threw = false;
    try {
        (void)token_request_body({{"keyName", "app.key"},
                                  {"nonce", "n1"},
                                  {"mac", "m1"},
                                  {"timestamp", 1700000000000LL},
                                  {"clientId", "user_other"}},
                                 "user_123");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    assert(threw);
}

} // namespace

int main() {
    test_wav_encoder();
    test_recording_waveform();
    test_chat_navigation();
    test_ably_protocol();
    test_gunzip();
    std::cout << "All okou-mosaico core unit tests passed.\n";
    return 0;
}
