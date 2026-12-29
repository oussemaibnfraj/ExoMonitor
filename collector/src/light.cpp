#include "light.hpp"

#include <charconv>
#include <sstream>

LightResult parse_light(const std::string& record) {
    std::istringstream input(record);
    std::string token;
    if (!(input >> token)) return ReadError::malformed;

    unsigned int hundredths{};
    const auto end = token.data() + token.size();
    const auto result = std::from_chars(token.data(), end, hundredths);
    if (result.ec != std::errc{} || result.ptr != end || (input >> token)) {
        return ReadError::malformed;
    }
    return hundredths / 100.0;
}

LightResult read_light(const std::string& path) {
    std::string record;
    if (auto error = read_record(path, record)) return *error;
    return parse_light(record);
}
