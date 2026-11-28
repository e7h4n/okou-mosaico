// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace okou {

inline std::vector<std::uint8_t> encode_wav_16k_mono(const std::vector<std::int16_t> &pcm) {
    const std::uint32_t data_bytes = static_cast<std::uint32_t>(pcm.size() * sizeof(std::int16_t));
    const std::uint32_t riff_size = 36U + data_bytes;
    const std::uint32_t sample_rate = 16000U;
    const std::uint16_t channels = 1U;
    const std::uint16_t bits_per_sample = 16U;
    const std::uint32_t byte_rate = sample_rate * channels * (bits_per_sample / 8U);
    const std::uint16_t block_align = channels * (bits_per_sample / 8U);

    std::vector<std::uint8_t> out(44U + data_bytes);
    auto put32 = [&](std::size_t off, std::uint32_t v) {
        out[off + 0] = static_cast<std::uint8_t>(v & 0xFFU);
        out[off + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFFU);
        out[off + 2] = static_cast<std::uint8_t>((v >> 16) & 0xFFU);
        out[off + 3] = static_cast<std::uint8_t>((v >> 24) & 0xFFU);
    };
    auto put16 = [&](std::size_t off, std::uint16_t v) {
        out[off + 0] = static_cast<std::uint8_t>(v & 0xFFU);
        out[off + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFFU);
    };

    std::memcpy(out.data() + 0, "RIFF", 4);
    put32(4, riff_size);
    std::memcpy(out.data() + 8, "WAVE", 4);
    std::memcpy(out.data() + 12, "fmt ", 4);
    put32(16, 16U);
    put16(20, 1U); // PCM
    put16(22, channels);
    put32(24, sample_rate);
    put32(28, byte_rate);
    put16(32, block_align);
    put16(34, bits_per_sample);
    std::memcpy(out.data() + 36, "data", 4);
    put32(40, data_bytes);
    if (data_bytes > 0) {
        std::memcpy(out.data() + 44, pcm.data(), data_bytes);
    }
    return out;
}

} // namespace okou
