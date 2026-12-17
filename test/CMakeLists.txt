# The host tests, a CMake project of their own: python test/run_tests.py builds
# and runs them. The CMakeLists.txt at the top of the repository is the one for
# your application, and has nothing of the tests.
cmake_minimum_required(VERSION 3.16)
project(max31865_tests LANGUAGES C)
enable_testing()

# max31865 as the tests build it. The stub main.h stands in for your project's,
# and the osal in fake/ for the real one. max31865 reaches the RTOS only through
# osal_pause(), which the test file makes a sleep to the next tick, as with an
# RTOS, or nothing, as bare metal, so there is no build per RTOS: those are
# osal's tests to run. max31865 has no settings, so there is one build.
add_library(max31865 STATIC ../src/max31865.c)
target_include_directories(max31865 PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/stub
    ${CMAKE_CURRENT_SOURCE_DIR}/fake)
target_compile_features(max31865 PUBLIC c_std_11)

# Unity is vendored in test/unity. It is third party code, so it is built as its
# own target and is deliberately left out of this project's -Werror.
add_library(unity STATIC unity/unity.c)
target_include_directories(unity PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/unity)

# The test file has a chip, an SPI and a pin of its own.
add_executable(test_max31865 test_max31865.c)
target_link_libraries(test_max31865 PRIVATE max31865 unity)
if(NOT WIN32)
    target_link_libraries(test_max31865 PRIVATE m)
endif()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    set(MAX31865_WARNINGS -Wall -Wextra -Wpedantic -Werror -Wundef -Wformat -Wformat-security)
    target_compile_options(max31865 PRIVATE ${MAX31865_WARNINGS})
    target_compile_options(test_max31865 PRIVATE ${MAX31865_WARNINGS})
endif()

add_test(NAME max31865 COMMAND test_max31865)
