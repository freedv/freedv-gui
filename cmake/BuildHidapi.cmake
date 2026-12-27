#
# hidapi, for keying a radio through a CM108-style USB sound interface's GPIO
# pins (see src/rig_control/cm108) on macOS and Windows. (On Linux, FreeDV
# writes to the interface's /dev/hidraw device itself, as Hamlib does, so
# there's no library to find.)
#
# With FREEDV_SYSTEM_DEPS, an installed hidapi; otherwise hidapi's source,
# built here as a static library.
#

if(FREEDV_SYSTEM_DEPS)
    find_package(hidapi 0.12 CONFIG REQUIRED)
    message(STATUS "Using installed hidapi ${hidapi_VERSION} (${hidapi_DIR})")
else()
    include(FetchContent)
    FetchContent_Declare(hidapi
        URL https://github.com/libusb/hidapi/archive/refs/tags/hidapi-0.16.0.tar.gz
        URL_HASH SHA256=bc599d295792fe515778f19ce86a49760b0ea5fc114e5258245d470609632bbf
        # The library alone: hidapi's own CMakeLists.txt also builds its test
        # programs.
        SOURCE_SUBDIR src
    )

    # In a function, so these only apply to hidapi.
    function(freedv_build_hidapi)
        set(BUILD_SHARED_LIBS OFF)
        set(HIDAPI_INSTALL_TARGETS OFF)
        set(HIDAPI_WITH_TESTS OFF)
        # Left out of compile_commands.json (CMake 3.20 and up), so that
        # clang-tidy, which CI runs on everything in it, checks our code
        # only and not hidapi's.
        set(CMAKE_EXPORT_COMPILE_COMMANDS OFF)
        FetchContent_MakeAvailable(hidapi)
    endfunction()
    freedv_build_hidapi()

    message(STATUS "Building hidapi 0.16.0 (static)")
endif()
