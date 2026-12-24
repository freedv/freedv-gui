#
# freedv-backend: an installed one (FREEDV_USE_SYSTEM_BACKEND), or else its
# source, built along with FreeDV (from GitHub at FREEDV_BACKEND_GIT_TAG, or
# from a local copy given with -DFETCHCONTENT_SOURCE_DIR_FREEDV_BACKEND=...).
# Either way, its libraries are the targets FreeDVBackend::fdv_util etc.
#
option(FREEDV_USE_SYSTEM_BACKEND
    "Use an installed freedv-backend (find_package(freedv-backend)) rather than building its source"
    ${FREEDV_SYSTEM_DEPS})
set(FREEDV_BACKEND_GIT_TAG "bcj-rade-v1-text" CACHE STRING
    "freedv-backend branch, tag or commit to build, when not using an installed one")

# Set when the backend built here also built librade (rather than using an
# installed one): its build directory, for finding and installing it.
set(rade_BINARY_DIR "")

if(FREEDV_USE_SYSTEM_BACKEND)
    find_package(freedv-backend 2 CONFIG REQUIRED)
    message(STATUS "Using installed freedv-backend ${freedv-backend_VERSION} (${freedv-backend_DIR})")
else()
    if(FREEDV_SYSTEM_DEPS)
        # Nothing may be downloaded: the source must be here already, and the
        # backend must use installed libraries too.
        if(NOT FETCHCONTENT_SOURCE_DIR_FREEDV_BACKEND)
            message(FATAL_ERROR
                "FREEDV_SYSTEM_DEPS is set, so freedv-backend can't be downloaded: "
                "use an installed one (-DFREEDV_USE_SYSTEM_BACKEND=ON) or give its source "
                "with -DFETCHCONTENT_SOURCE_DIR_FREEDV_BACKEND=/path/to/freedv-backend.")
        endif()
        set(FREEDV_BACKEND_SYSTEM_DEPS ON)
    endif()

    # Built here, the backend's libraries are static and end up inside FreeDV.
    # Shared ones would only exist in the build tree (they're never installed
    # from here), so an installed FreeDV couldn't start: a shared backend
    # belongs in its own package, used with FREEDV_USE_SYSTEM_BACKEND.
    if(FREEDV_BACKEND_SHARED)
        message(FATAL_ERROR
            "FREEDV_BACKEND_SHARED is only supported for a separately installed freedv-backend: "
            "build and install it on its own, then use -DFREEDV_USE_SYSTEM_BACKEND=ON.")
    endif()

    include(FetchContent)
    FetchContent_Declare(
        freedv_backend
        GIT_REPOSITORY https://github.com/barjac/freedv-backend
        GIT_TAG ${FREEDV_BACKEND_GIT_TAG}
    )
    FetchContent_MakeAvailable(freedv_backend)

    # rade::rade is librade, whether the backend built it or found an
    # installed one; it built it if it's in its build directory.
    get_target_property(_rade_location rade::rade IMPORTED_LOCATION)
    string(FIND "${_rade_location}" "${freedv_backend_BINARY_DIR}/" _rade_in_build)
    if(_rade_in_build EQUAL 0)
        set(rade_BINARY_DIR ${freedv_backend_BINARY_DIR}/rade_build)
    endif()
endif()

# A librade built here is a shared library in the build tree, so it has to be
# installed along with FreeDV for an installed FreeDV to start. (Windows and
# macOS packaging bundle it themselves.)
if(rade_BINARY_DIR AND UNIX AND NOT APPLE)
    include(GNUInstallDirs)
    install(DIRECTORY ${rade_BINARY_DIR}/src/
        DESTINATION ${CMAKE_INSTALL_LIBDIR}
        FILES_MATCHING PATTERN "librade.so*")
    set(FREEDV_INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
endif()
