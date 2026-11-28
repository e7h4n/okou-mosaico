// SPDX-License-Identifier: MIT
#pragma once
#include "okou_config.hpp"
#include <string>

namespace okou::storage {

void mount_data_partition();
Json read_json(const std::string &path);
void write_json_atomic(const std::string &path, const Json &value);
void write_json_exclusive(const std::string &path, const Json &value);
void remove_file(const std::string &path);
bool exists(const std::string &path);

} // namespace okou::storage
