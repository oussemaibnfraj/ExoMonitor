#include "light.hpp"

#include <iostream>

int main() {
    if (read_light("synthetic-light.txt") != LightResult{123.45} ||
        parse_light(" 0\r\n") != LightResult{0.0} ||
        parse_light("12") != LightResult{0.12}) {
        std::cerr << "Incorrect lux conversion\n";
        return 1;
    }
    for (const auto* record : {"", " ", "-1", "1.2", "12lx", "12 34", "99999999999999"}) {
        if (parse_light(record) != LightResult{ReadError::malformed}) {
            std::cerr << "Accepted invalid light value: " << record << '\n';
            return 1;
        }
    }
    if (read_light("nonexistent/light") != LightResult{ReadError::unreadable}) return 1;
}
