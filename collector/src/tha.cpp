#include "tha.hpp"

#include <array>
#include <charconv>
#include <sstream>

Result parse_tha(const std::string& record) {
    std::istringstream input(record);
    std::array<int, 7> fields{};
    std::string token;
    for (int& field : fields) {
        if (!(input >> token)) return ReadError::malformed;
        const auto end = token.data() + token.size();
        const auto result = std::from_chars(token.data(), end, field);
        if (result.ec != std::errc{} || result.ptr != end) return ReadError::malformed;
    }
    if (input >> token) return ReadError::malformed;

    const auto [factor, t, t_cal, rh, rh_cal, voc, index] = fields;
    return Reading{factor, t / 100.0, t_cal / 100.0, rh / 100.0, rh_cal / 100.0, voc, index};
}

Result read_tha(const std::string& path) {
    std::string record;
    if (auto error = read_record(path, record)) return *error;
    return parse_tha(record);
}
