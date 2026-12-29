#include "sensor_file.hpp"

#include <fstream>

std::optional<ReadError> read_record(const std::string& path, std::string& record) {
    std::ifstream file(path);
    if (!file) return ReadError::unreadable;
    std::getline(file, record);
    if (file.bad()) return ReadError::unreadable;
    if (file.peek() != std::char_traits<char>::eof()) return ReadError::malformed;
    return std::nullopt;
}
