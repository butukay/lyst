cmake_minimum_required(VERSION 3.16)
project(lyst VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(LYST_ENABLE_LTO "Enable Link-Time Optimization for Release builds" ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
pkg_check_modules(GTK_LAYER_SHELL REQUIRED IMPORTED_TARGET gtk-layer-shell-0)
pkg_check_modules(GIO_UNIX REQUIRED IMPORTED_TARGET gio-unix-2.0)
pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
pkg_check_modules(GDK_PIXBUF REQUIRED IMPORTED_TARGET gdk-pixbuf-2.0)
pkg_check_modules(PANGO REQUIRED IMPORTED_TARGET pango)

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

# Zero-GUI, zero-GLib core library used by both the tiny `lyst` CLI and `lystd`.
add_library(lyst_common STATIC
    src/common/calc.cpp
    src/common/json.cpp
    src/common/toml.cpp
    src/common/shlex.cpp
    src/common/utf8.cpp
    src/common/config.cpp
    src/common/ipc.cpp
)
target_include_directories(lyst_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(lyst_common PRIVATE ${LYST_COMPILE_FLAGS})

# Tiny native CLI client — links ONLY libc/libstdc++ (no GTK, no GLib, no Cairo).
add_executable(lyst src/cli/main.cpp)
target_link_libraries(lyst PRIVATE lyst_common)
target_compile_options(lyst PRIVATE ${LYST_COMPILE_FLAGS})
target_link_options(lyst PRIVATE ${LYST_LINK_FLAGS})

# Resident daemon library (shared between `lystd` and unit tests).
add_library(lyst_daemon_lib STATIC
    src/daemon/catalog.cpp
    src/daemon/icons.cpp
    src/daemon/super_tap.cpp
    src/daemon/sway_ipc.cpp
    src/daemon/theme.cpp
    src/daemon/ui.cpp
    src/daemon/server.cpp
)
target_include_directories(lyst_daemon_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(lyst_daemon_lib PUBLIC
    lyst_common
    PkgConfig::GTK3
    PkgConfig::GTK_LAYER_SHELL
    PkgConfig::GIO_UNIX
    PkgConfig::CAIRO
    PkgConfig::GDK_PIXBUF
    PkgConfig::PANGO
)
target_compile_options(lyst_daemon_lib PRIVATE ${LYST_COMPILE_FLAGS})

# Resident Wayland/GTK3 daemon executable.
add_executable(lystd src/daemon/main.cpp)
target_link_libraries(lystd PRIVATE lyst_daemon_lib)
target_compile_options(lystd PRIVATE ${LYST_COMPILE_FLAGS})
target_link_options(lystd PRIVATE ${LYST_LINK_FLAGS})

if(LYST_ENABLE_LTO AND CMAKE_BUILD_TYPE STREQUAL "Release")
    include(CheckIPOSupported)
    check_ipo_supported(RESULT lto_supported OUTPUT lto_error)
    if(lto_supported)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS lyst lystd RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY assets/icons DESTINATION ${CMAKE_INSTALL_DATADIR}/lyst)
install(FILES assets/lyst.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
