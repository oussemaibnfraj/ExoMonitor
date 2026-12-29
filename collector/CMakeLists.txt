cmake_minimum_required(VERSION 3.16)
project(ExoMonitor LANGUAGES CXX)

add_library(sensors src/sensor_file.cpp src/tha.cpp src/light.cpp src/pir.cpp src/alerts.cpp)
target_include_directories(sensors PUBLIC include)
target_compile_features(sensors PUBLIC cxx_std_17)

add_executable(exo-read src/main.cpp)
target_link_libraries(exo-read PRIVATE sensors)

find_package(SQLite3 3.37 REQUIRED) # STRICT tables
set(migration "${CMAKE_CURRENT_SOURCE_DIR}/../db/migrations/001_initial.sql")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${migration}")
file(READ "${migration}" INITIAL_SCHEMA)
set(alert_migration "${CMAKE_CURRENT_SOURCE_DIR}/../db/migrations/002_alerts.sql")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${alert_migration}")
file(READ "${alert_migration}" ALERT_SCHEMA)
configure_file(src/schema.hpp.in schema.hpp @ONLY)
add_library(storage src/storage.cpp)
target_include_directories(storage PUBLIC "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(storage PUBLIC sensors SQLite::SQLite3)
add_executable(exo-collector src/collector.cpp)
target_link_libraries(exo-collector PRIVATE storage)

include(CTest)
if(BUILD_TESTING)
    add_executable(alert-tests tests/alert_tests.cpp)
    target_link_libraries(alert-tests PRIVATE sensors)
    add_test(NAME alert-rules COMMAND alert-tests)

    add_executable(storage-tests tests/storage_tests.cpp)
    target_link_libraries(storage-tests PRIVATE storage)
    add_test(NAME storage-writes COMMAND storage-tests)

    add_executable(tha-tests tests/tha_tests.cpp)
    target_link_libraries(tha-tests PRIVATE sensors)
    add_test(NAME tha-reader COMMAND tha-tests)
    add_executable(light-tests tests/light_tests.cpp)
    target_link_libraries(light-tests PRIVATE sensors)
    add_test(NAME light-reader COMMAND light-tests)
    add_executable(pir-tests tests/pir_tests.cpp)
    target_link_libraries(pir-tests PRIVATE sensors)
    add_test(NAME pir-counter COMMAND pir-tests)
    set_tests_properties(tha-reader light-reader PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures")

    add_executable(schedule-tests tests/schedule_tests.cpp)
    target_compile_features(schedule-tests PRIVATE cxx_std_17)
    target_include_directories(schedule-tests PRIVATE include)
    add_test(NAME sampling-schedule COMMAND schedule-tests)

    if(UNIX)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            add_test(NAME alert-recovery COMMAND ${Python3_EXECUTABLE}
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/alerts.py" $<TARGET_FILE:exo-collector>)
            set_tests_properties(alert-recovery PROPERTIES TIMEOUT 25)
            add_test(NAME collector-recovery COMMAND ${Python3_EXECUTABLE}
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/recovery.py" $<TARGET_FILE:exo-collector>)
            set_tests_properties(collector-recovery PROPERTIES TIMEOUT 45)
        endif()
    endif()
endif()
