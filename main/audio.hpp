// SPDX-License-Identifier: MIT
#pragma once
#include "recording_waveform.hpp"
#include <cstdint>
#include <memory>
#include <vector>

namespace okou {

class AudioCapture {
  public:
    AudioCapture();
    ~AudioCapture();
    AudioCapture(const AudioCapture &) = delete;
    AudioCapture &operator=(const AudioCapture &) = delete;

    void start(RecordingWaveform &waveform);
    std::vector<std::int16_t> finish();
    void cancel();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace okou
