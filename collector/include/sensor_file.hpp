#pragma once

#include <optional>
#include <string>

enum class ReadError { unreadable, malformed };

std::optional<ReadError> read_record(const std::string& path, std::string& record);
