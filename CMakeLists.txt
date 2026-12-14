cmake_minimum_required(VERSION 3.16)
project(MultithreadedFileAnalyzer VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(ENABLE_TSAN "Build with ThreadSanitizer (Clang/GCC on Linux/macOS)" OFF)
option(ENABLE_ASAN "Build with AddressSanitizer (Clang/GCC)" OFF)

find_package(Threads REQUIRED)

add_library(file_analyzer_lib STATIC
    src/file_scanner.cpp
    src/file_processor.cpp
    src/thread_pool.cpp
    src/analyzer.cpp
    src/benchmark.cpp
)

target_include_directories(file_analyzer_lib
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(file_analyzer_lib
    PUBLIC
        Threads::Threads
)

if(MSVC)
    target_compile_options(file_analyzer_lib PRIVATE /W4 /permissive-)
else()
    target_compile_options(file_analyzer_lib PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(ENABLE_TSAN)
    target_compile_options(file_analyzer_lib PUBLIC -fsanitize=thread -g)
    target_link_options(file_analyzer_lib PUBLIC -fsanitize=thread)
endif()

if(ENABLE_ASAN)
    target_compile_options(file_analyzer_lib PUBLIC -fsanitize=address,undefined -g)
    target_link_options(file_analyzer_lib PUBLIC -fsanitize=address,undefined)
endif()

add_executable(file_analyzer
    src/main.cpp
)
target_link_libraries(file_analyzer PRIVATE file_analyzer_lib)

if(MSVC)
    target_compile_options(file_analyzer PRIVATE /W4 /permissive-)
else()
    target_compile_options(file_analyzer PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()

set(TEST_TARGETS
    test_word_count
    test_pattern_search
    test_file_scanner
    test_thread_pool
    test_analyzer
)

foreach(test_name IN LISTS TEST_TARGETS)
    add_executable(${test_name} tests/${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE file_analyzer_lib)
    if(MSVC)
        target_compile_options(${test_name} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${test_name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()

add_test(NAME cli_help COMMAND file_analyzer --help)

add_test(NAME cli_zero_threads COMMAND file_analyzer ${CMAKE_CURRENT_SOURCE_DIR} --mode multi --threads 0)
set_tests_properties(cli_zero_threads PROPERTIES WILL_FAIL TRUE)

add_test(NAME cli_invalid_args COMMAND file_analyzer ${CMAKE_CURRENT_SOURCE_DIR} --unknown-option)
set_tests_properties(cli_invalid_args PROPERTIES WILL_FAIL TRUE)

add_test(NAME cli_invalid_mode COMMAND file_analyzer ${CMAKE_CURRENT_SOURCE_DIR} --mode invalid)
set_tests_properties(cli_invalid_mode PROPERTIES WILL_FAIL TRUE)

add_test(NAME cli_missing_dir COMMAND file_analyzer ${CMAKE_CURRENT_BINARY_DIR}/nonexistent_dir_12345)
set_tests_properties(cli_missing_dir PROPERTIES WILL_FAIL TRUE)
