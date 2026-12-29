cmake_minimum_required(VERSION 3.21)
project(cpp_udp_monitor LANGUAGES CXX)

include(cmake/Download.cmake)
set(DEPS_DIR "" CACHE PATH "Offline directory containing asio/include and nlohmann/json.hpp")
if(DEPS_DIR)
    set(asio_dir "${DEPS_DIR}/asio/include")
    set(json_dir "${DEPS_DIR}")
else()
    set(cache_dir "${CMAKE_CURRENT_BINARY_DIR}/deps")
    set(asio_dir "${cache_dir}/asio-asio-1-30-2/asio/include")
    set(json_dir "${cache_dir}")
    file(MAKE_DIRECTORY "${cache_dir}/nlohmann")
    download_checked(
        "https://codeload.github.com/chriskohlhoff/asio/tar.gz/refs/tags/asio-1-30-2"
        "${cache_dir}/asio.tar.gz"
        "755bd7f85a4b269c67ae0ea254907c078d408cce8e1a352ad2ed664d233780e8")
    if(NOT EXISTS "${asio_dir}/asio.hpp")
        file(ARCHIVE_EXTRACT INPUT "${cache_dir}/asio.tar.gz"
            DESTINATION "${cache_dir}"
            PATTERNS "asio-asio-1-30-2/asio/include/*")
    endif()
    download_checked(
        "https://raw.githubusercontent.com/nlohmann/json/v3.11.3/single_include/nlohmann/json.hpp"
        "${cache_dir}/nlohmann/json.hpp"
        "9bea4c8066ef4a1c206b2be5a36302f8926f7fdc6087af5d20b417d0cf103ea6")
endif()
if(NOT EXISTS "${asio_dir}/asio.hpp" OR NOT EXISTS "${json_dir}/nlohmann/json.hpp")
    message(FATAL_ERROR "Missing Asio or JSON headers. Check DEPS_DIR and the README.")
endif()

find_package(Threads REQUIRED)
add_executable(telemetry main.cpp)
target_compile_features(telemetry PRIVATE cxx_std_17)
set_target_properties(telemetry PROPERTIES CXX_EXTENSIONS OFF)
target_compile_definitions(telemetry PRIVATE ASIO_STANDALONE)
target_include_directories(telemetry SYSTEM PRIVATE "${asio_dir}" "${json_dir}")
target_link_libraries(telemetry PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(telemetry PRIVATE _WIN32_WINNT=0x0A00 NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(telemetry PRIVATE ws2_32 mswsock)
endif()
if(MSVC)
    target_compile_options(telemetry PRIVATE /utf-8 /bigobj /EHsc)
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 3.8 COMPONENTS Interpreter REQUIRED)
    add_test(NAME telemetry_integration COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/test_udp.py" "$<TARGET_FILE:telemetry>")
endif()
