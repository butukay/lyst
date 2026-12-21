cmake_minimum_required(VERSION 3.16)
project(lyst VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(LYST_COMPILE_FLAGS
    -Wall
    -Wextra
    -Wpedantic
    -ffunction-sections
    -fdata-sections
    -fno-rtti
)

set(LYST_LINK_FLAGS
    -Wl,--gc-sections
    -Wl,--as-needed
)

add_library(lyst_common STATIC
    src/common/json.cpp
    src/common/toml.cpp
    src/common/shlex.cpp
    src/common/utf8.cpp
    src/common/config.cpp
    src/common/ipc.cpp
)
target_include_directories(lyst_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(lyst_common PRIVATE ${LYST_COMPILE_FLAGS})

add_executable(lyst src/cli/main.cpp)
target_link_libraries(lyst PRIVATE lyst_common)
target_compile_options(lyst PRIVATE ${LYST_COMPILE_FLAGS})
target_link_options(lyst PRIVATE ${LYST_LINK_FLAGS})
