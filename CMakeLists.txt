cmake_minimum_required(VERSION 3.16)

# For a CMake project that does not use libnima. In your CMakeLists.txt:
#
#   add_subdirectory(osal)
#   add_subdirectory(max31865)
#   target_link_libraries(${CMAKE_PROJECT_NAME} nimaltd::max31865)
#
# INTERFACE on purpose, the same kind of target libnima writes: max31865.c is
# compiled as part of your own target, so it finds main.h and the HAL with your
# include paths and defines. The host tests are a project of their own, in test/.

add_library(max31865_lib INTERFACE)
add_library(nimaltd::max31865 ALIAS max31865_lib)

target_sources(max31865_lib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src/max31865.c)
target_include_directories(max31865_lib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(max31865_lib INTERFACE c_std_11)

# max31865_read() waits through osal. Add it to the build as well, with
# add_subdirectory(osal), before or after this one.
target_link_libraries(max31865_lib INTERFACE nimaltd::osal)
