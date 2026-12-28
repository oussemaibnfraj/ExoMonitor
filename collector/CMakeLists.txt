cmake_minimum_required(VERSION 3.16)
project(ExoMonitor LANGUAGES CXX)

add_library(tha src/tha.cpp)
target_include_directories(tha PUBLIC include)
target_compile_features(tha PUBLIC cxx_std_17)

add_executable(exo-read src/main.cpp)
target_link_libraries(exo-read PRIVATE tha)

include(CTest)
if(BUILD_TESTING)
    add_executable(tha-tests tests/tha_tests.cpp)
    target_link_libraries(tha-tests PRIVATE tha)
    add_test(NAME tha-reader COMMAND tha-tests)
    set_tests_properties(tha-reader PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures")
endif()
