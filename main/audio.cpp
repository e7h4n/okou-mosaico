// SPDX-License-Identifier: MIT
// ES8311 16 kHz mono PCM16 microphone capture for ESP-Mosaico.
#include "audio.hpp"
#include "bsp/esp_mosaico.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "okou_config.hpp"
#include <atomic>
#include <cstring>
#include <stdexcept>

namespace okou {
namespace {

constexpr char TAG[] = "okou_audio";
esp_codec_dev_handle_t g_mic_handle = nullptr;

esp_codec_dev_handle_t ensure_mic() {
    if (!g_mic_handle) {
        g_mic_handle = bsp_audio_codec_microphone_init();
        if (!g_mic_handle)
            throw std::runtime_error("ES8311 microphone init failed");
    }
    return g_mic_handle;
}

} // namespace

struct AudioCapture::Impl {
    std::atomic_bool running{false};
    std::atomic_bool cancelled{false};
    RecordingWaveform *waveform = nullptr;
    std::int16_t *pcm_buf = nullptr;
    std::size_t pcm_len = 0;
    SemaphoreHandle_t done_sem = nullptr;
    TaskHandle_t task_handle = nullptr;

    Impl() {
        done_sem = xSemaphoreCreateBinary();
    }

    ~Impl() {
        stop_internal(true);
        if (done_sem)
            vSemaphoreDelete(done_sem);
        if (pcm_buf) {
            heap_caps_free(pcm_buf);
            pcm_buf = nullptr;
        }
    }

    void stop_internal(bool discard) {
        if (discard)
            cancelled.store(true);
        running.store(false);
        if (task_handle && done_sem) {
            xSemaphoreTake(done_sem, pdMS_TO_TICKS(3000));
            task_handle = nullptr;
        }
    }

    void run() {
        esp_codec_dev_handle_t mic = nullptr;
        try {
            mic = ensure_mic();
        } catch (...) {
            running.store(false);
            if (done_sem)
                xSemaphoreGive(done_sem);
            return;
        }

        esp_codec_dev_sample_info_t info = {};
        info.sample_rate = voice_sample_rate;
        info.bits_per_sample = 16;
        info.channel = 1;
        info.channel_mask = 0;

        if (esp_codec_dev_open(mic, &info) != ESP_CODEC_DEV_OK) {
            ESP_LOGE(TAG, "Failed to open ES8311 mic at 16 kHz mono");
            running.store(false);
            if (done_sem)
                xSemaphoreGive(done_sem);
            return;
        }
        (void)esp_codec_dev_set_in_gain(mic, 36.0f);

        std::int16_t chunk[256]; // 16 ms at 16 kHz mono
        while (running.load() && !cancelled.load() && pcm_len < max_voice_samples) {
            if (esp_codec_dev_read(mic, chunk, sizeof(chunk)) == ESP_CODEC_DEV_OK) {
                const std::size_t room = max_voice_samples - pcm_len;
                const std::size_t take = std::min<std::size_t>(256U, room);
                if (pcm_buf && take > 0) {
                    std::memcpy(pcm_buf + pcm_len, chunk, take * sizeof(std::int16_t));
                    pcm_len += take;
                }
                if (waveform)
                    waveform->append(chunk, take);
            } else {
                vTaskDelay(pdMS_TO_TICKS(5));
            }
        }
        (void)esp_codec_dev_close(mic);
        running.store(false);
        if (done_sem)
            xSemaphoreGive(done_sem);
    }

    static void task_entry(void *arg) {
        static_cast<Impl *>(arg)->run();
        vTaskDelete(nullptr);
    }
};

AudioCapture::AudioCapture() : impl_(std::make_unique<Impl>()) {}
AudioCapture::~AudioCapture() = default;

void AudioCapture::start(RecordingWaveform &waveform) {
    impl_->stop_internal(true);
    if (!impl_->pcm_buf) {
        impl_->pcm_buf = static_cast<std::int16_t *>(
            heap_caps_malloc(max_voice_samples * sizeof(std::int16_t),
                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!impl_->pcm_buf)
            throw std::runtime_error("Cannot allocate PSRAM voice buffer");
    }
    impl_->pcm_len = 0;
    impl_->waveform = &waveform;
    impl_->cancelled.store(false);
    impl_->running.store(true);
    xSemaphoreTake(impl_->done_sem, 0);
    if (xTaskCreateWithCaps(Impl::task_entry, "okou_mic", 6144, impl_.get(), 6, &impl_->task_handle,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        impl_->running.store(false);
        throw std::runtime_error("Cannot start microphone task");
    }
}

std::vector<std::int16_t> AudioCapture::finish() {
    impl_->stop_internal(false);
    std::vector<std::int16_t> out;
    if (!impl_->cancelled.load() && impl_->pcm_buf && impl_->pcm_len > 0) {
        out.assign(impl_->pcm_buf, impl_->pcm_buf + impl_->pcm_len);
    }
    impl_->pcm_len = 0;
    return out;
}

void AudioCapture::cancel() {
    impl_->stop_internal(true);
    impl_->pcm_len = 0;
}

} // namespace okou
