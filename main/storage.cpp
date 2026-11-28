// SPDX-License-Identifier: MIT
#include "storage.hpp"
#include "esp_littlefs.h"
#include "esp_log.h"
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <mutex>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace okou::storage {
namespace {

constexpr char TAG[] = "okou_storage";
std::mutex g_storage_mutex;
bool g_mounted = false;

} // namespace

void mount_data_partition() {
    std::lock_guard<std::mutex> lock(g_storage_mutex);
    if (g_mounted)
        return;
    const esp_vfs_littlefs_conf_t conf = {
        .base_path = "/data",
        .partition_label = "data",
        .partition = nullptr,
        .format_if_mount_failed = true,
        .read_only = false,
        .dont_mount = false,
        .grow_on_mount = true,
    };
    const esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to mount /data LittleFS: %s", esp_err_to_name(err));
        throw std::runtime_error("Failed to mount /data LittleFS");
    }
    size_t total = 0, used = 0;
    if (esp_littlefs_info("data", &total, &used) == ESP_OK) {
        ESP_LOGI(TAG, "Mounted /data LittleFS (%u / %u bytes used)",
                 static_cast<unsigned>(used), static_cast<unsigned>(total));
    }
    g_mounted = true;
}

bool exists(const std::string &path) {
    struct stat st {};
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

Json read_json(const std::string &path) {
    std::lock_guard<std::mutex> lock(g_storage_mutex);
    int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        if (errno == ENOENT)
            return Json::object();
        throw std::runtime_error("Cannot open private file");
    }
    std::string raw;
    char buf[512];
    ssize_t n = 0;
    while ((n = ::read(fd, buf, sizeof(buf))) > 0) {
        if (raw.size() + static_cast<std::size_t>(n) > 65536U) {
            ::close(fd);
            throw std::runtime_error("Private file too large");
        }
        raw.append(buf, static_cast<std::size_t>(n));
    }
    ::close(fd);
    if (n < 0 || raw.empty())
        return Json::object();
    try {
        auto j = Json::parse(raw);
        return j.is_object() ? j : Json::object();
    } catch (...) {
        return Json::object();
    }
}

void write_json_atomic(const std::string &path, const Json &value) {
    std::lock_guard<std::mutex> lock(g_storage_mutex);
    const std::string tmp = path + ".tmp";
    const std::string data = value.dump();
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        throw std::runtime_error("Cannot open temporary file for atomic write");
    std::size_t pos = 0;
    while (pos < data.size()) {
        const ssize_t n = ::write(fd, data.data() + pos, data.size() - pos);
        if (n <= 0) {
            ::close(fd);
            ::unlink(tmp.c_str());
            throw std::runtime_error("Write failed");
        }
        pos += static_cast<std::size_t>(n);
    }
    ::fsync(fd);
    ::close(fd);
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        ::unlink(tmp.c_str());
        throw std::runtime_error("Atomic rename failed");
    }
}

void write_json_exclusive(const std::string &path, const Json &value) {
    std::lock_guard<std::mutex> lock(g_storage_mutex);
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
        throw std::runtime_error("Cannot reserve pending send record");
    const std::string data = value.dump();
    std::size_t pos = 0;
    while (pos < data.size()) {
        const ssize_t n = ::write(fd, data.data() + pos, data.size() - pos);
        if (n <= 0) {
            ::close(fd);
            ::unlink(path.c_str());
            throw std::runtime_error("Cannot persist pending send record");
        }
        pos += static_cast<std::size_t>(n);
    }
    ::fsync(fd);
    ::close(fd);
}

void remove_file(const std::string &path) {
    std::lock_guard<std::mutex> lock(g_storage_mutex);
    ::unlink(path.c_str());
}

} // namespace okou::storage
