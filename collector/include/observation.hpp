#pragma once

#include <chrono>

using ReadTime = std::chrono::time_point<std::chrono::system_clock, std::chrono::milliseconds>;

// Timestamp the completed read, including failed attempts and cached driver data.
template<class T>
struct Observation {
    T result;
    ReadTime observed_at = std::chrono::floor<std::chrono::milliseconds>(
        std::chrono::system_clock::now());
};
