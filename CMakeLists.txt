cmake_minimum_required(VERSION 3.25)
project(project-alpha VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ── macOS SDK detection ───────────────────────────────────────────────────────
# cmake 4.x does not auto-detect CMAKE_OSX_SYSROOT when using Homebrew LLVM clang.
# Without it, try_compile tests (e.g. FindThreads) fail silently. Detect it early
# so it propagates into all downstream find_package / try_compile calls.
if(APPLE AND NOT CMAKE_OSX_SYSROOT)
    execute_process(
        COMMAND xcrun --show-sdk-path
        OUTPUT_VARIABLE _sdk_path
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    set(CMAKE_OSX_SYSROOT "${_sdk_path}" CACHE PATH "macOS SDK root" FORCE)
    message(STATUS "Set CMAKE_OSX_SYSROOT = ${_sdk_path}")
endif()

# ── Dependencies (via vcpkg) ──────────────────────────────────────────────────
# Run cmake with: -DCMAKE_TOOLCHAIN_FILE=/path/to/vcpkg/scripts/buildsystems/vcpkg.cmake

find_package(CURL              REQUIRED)
find_package(simdjson   CONFIG REQUIRED)
find_package(unofficial-sqlite3 CONFIG REQUIRED)
find_package(spdlog     CONFIG REQUIRED)
find_package(tomlplusplus CONFIG REQUIRED)
find_package(OpenSSL           REQUIRED)

# ── Compiler flags ───────────────────────────────────────────────────────────
# -D_LIBCPP_DISABLE_AVAILABILITY: suppresses Apple/LLVM libc++ availability guards
# so C++20/23 APIs (from_chars for floats, chrono, etc.) are usable on macOS 15.
add_compile_options(
    -Wall -Wextra -Wpedantic -Wno-unused-parameter
    -D_LIBCPP_DISABLE_AVAILABILITY
    $<$<CONFIG:Release>:-O3>
    $<$<CONFIG:Release>:-march=native>
    $<$<CONFIG:Release>:-DNDEBUG>
    $<$<CONFIG:Debug>:-O0>
    $<$<CONFIG:Debug>:-g3>
    $<$<CONFIG:Debug>:-fsanitize=address,undefined>
)
add_link_options($<$<CONFIG:Debug>:-fsanitize=address,undefined>)

# When building with Homebrew LLVM clang, link against LLVM's own libc++ to avoid
# ABI mismatch (Apple's runtime is missing newer libc++ symbols from LLVM 22 headers).
if (APPLE AND CMAKE_CXX_COMPILER MATCHES "/opt/homebrew")
    add_link_options(
        -L/opt/homebrew/opt/llvm/lib/c++
        -Wl,-rpath,/opt/homebrew/opt/llvm/lib/c++
    )
endif()

# ── Core library (all reusable components) ────────────────────────────────────
add_library(alpha-core STATIC
    src/http/curl_http_client.cpp
    src/zerodha/auth/kite/kite_auth_flow.cpp
    src/zerodha/auth/kite/kite_session_provider.cpp
    src/zerodha/kite_api_base.cpp
    src/zerodha/fetcher/kite_fetcher.cpp
    src/zerodha/registry/instruments_fetcher.cpp
    src/zerodha/registry/token_registry.cpp
    src/zerodha/spot/index_registry.cpp
    src/zerodha/spot/spot_fetcher.cpp
    src/utils/sha256.cpp
    src/truedata/truedata_parser.cpp
    # ── backtest ─────────────────────────────────────────────────────────────
    src/backtest/data/spot_loader.cpp
    src/backtest/data/truedata_chain_loader.cpp
    src/backtest/data/vix_loader.cpp
    src/backtest/engine/expiry_calendar.cpp
    src/backtest/engine/bar_merger.cpp
    src/backtest/engine/backtest_runner.cpp
    src/backtest/metrics/tax_calculator.cpp
    src/backtest/metrics/metrics_calculator.cpp
    src/backtest/output/results_writer.cpp
    src/backtest/strategy/iron_butterfly.cpp
)

target_include_directories(alpha-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_link_libraries(alpha-core
    PUBLIC
        CURL::libcurl
        simdjson::simdjson
        OpenSSL::Crypto
        spdlog::spdlog
        tomlplusplus::tomlplusplus
        unofficial::sqlite3::sqlite3
)

# ── Binaries ─────────────────────────────────────────────────────────────────
add_executable(alpha-ingest src/main.cpp)
target_link_libraries(alpha-ingest PRIVATE alpha-core)

# ── Tests (uncomment when adding tests) ──────────────────────────────────────
# enable_testing()
# add_subdirectory(tests)
