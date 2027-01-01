#
# FreeDV - HF Digital Voice for Radio Amateurs
#
# CMake configuration contributed by Richard Shaw (KF5OIM)
# Please report questions, comments, problems, or patches to the freetel
# mailing list: https://lists.sourceforge.net/lists/listinfo/freetel-codec2
#
cmake_minimum_required(VERSION 3.16)

# Avoid warning about DOWNLOAD_EXTRACT_TIMESTAMP in CMake 3.24.
if (CMAKE_VERSION VERSION_GREATER_EQUAL "3.24.0")
	cmake_policy(SET CMP0135 NEW)
endif()

set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum OS X deployment version")

set(PROJECT_NAME FreeDV)
set(PROJECT_VERSION 3.1.0)
set(PROJECT_DESCRIPTION "HF Digital Voice for Radio Amateurs")
set(PROJECT_HOMEPAGE_URL "https://freedv.org")

# Makes FreeDV overridden CMake platform available for ARM MinGW builds.
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake/")

# NOTE: APPLE/WIN32/UNIX aren't reliably set until after the first
# project()/enable_language() call, so the platform-specific language
# list can't be chosen via if(APPLE) beforehand -- when cross-compiling
# for Windows from a macOS host, APPLE would (incorrectly) reflect the
# host platform at that point rather than the CMAKE_SYSTEM_NAME from the
# toolchain file. Always declare C/CXX first, then add OBJCXX afterward
# once APPLE reflects the actual target.
project(
    ${PROJECT_NAME}
    VERSION ${PROJECT_VERSION}
    DESCRIPTION ${PROJECT_DESCRIPTION}
    HOMEPAGE_URL ${PROJECT_HOMEPAGE_URL}
    LANGUAGES C CXX
)

if(APPLE)
    enable_language(OBJCXX)

    # Workaround for Xcode 15 bug preventing FreeDV binaries from starting
    # on older versions of macOS. See https://developer.apple.com/documentation/xcode-release-notes/xcode-15-release-notes#Linking.
    if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 15.0.0.0)
        add_link_options("-Wl,-ld_classic")
    endif(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 15.0.0.0)
endif(APPLE)

if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # Extra runtime libraries Ubuntu's gcc-mingw-w64 toolchain needs (see
    # cross-compile/freedv-mingw-gcc-x86_64.cmake for why each is there)
    # must be appended here, in CMakeLists.txt after project(), rather
    # than in the toolchain file itself: CMake's Windows-GNU platform
    # file unconditionally (re)populates CMAKE_C_STANDARD_LIBRARIES /
    # CMAKE_CXX_STANDARD_LIBRARIES (e.g. with "-lkernel32 -luser32 ...")
    # during language enablement, which happens *after* the toolchain
    # file runs and clobbers whatever it set there. Setting it here
    # instead appends to the now-already-populated platform default.
    #
    # This also propagates correctly to plain add_subdirectory()/
    # FetchContent-based subprojects (a nested project() call for an
    # already-enabled language doesn't re-trigger platform-default
    # population), but NOT to genuinely separate nested `cmake`
    # invocations like ExternalProject_Add(build_rade ...) in
    # freedv-backend's BuildRADE.cmake -- that one explicitly forwards
    # these same two variables via its own CMAKE_ARGS instead.
    set(CMAKE_C_STANDARD_LIBRARIES "${CMAKE_C_STANDARD_LIBRARIES} -lssp")
    set(CMAKE_CXX_STANDARD_LIBRARIES "${CMAKE_CXX_STANDARD_LIBRARIES} -lssp")
endif()

if(NOT DEFINED LINUX)
    string(FIND ${CMAKE_SYSTEM_NAME} "Linux" LINUX_LOC)
    if((${LINUX_LOC} GREATER 0) OR (${LINUX_LOC} EQUAL 0))
        set(LINUX ON)
    else((${LINUX_LOC} GREATER 0) OR (${LINUX_LOC} EQUAL 0))
        set(LINUX OFF)
    endif((${LINUX_LOC} GREATER 0) OR (${LINUX_LOC} EQUAL 0))
endif(NOT DEFINED LINUX)

# Adds a tag to the end of the version string. Leave empty
# for official release builds.
if(NOT DEFINED FREEDV_VERSION_TAG)
set(FREEDV_VERSION_TAG "dev")

# Uncomment the below definition to cause the build to expire
# six months from the day it was built. This should be commented
# for official releases.
add_definitions(-DUNOFFICIAL_RELEASE)
endif(NOT DEFINED FREEDV_VERSION_TAG)

# Prevent in-source builds to protect automake/autoconf config.
# If an in-source build is attempted, you will still need to clean up a few
# files manually.
set(CMAKE_DISABLE_SOURCE_CHANGES ON)
set(CMAKE_DISABLE_IN_SOURCE_BUILD ON)
if("${CMAKE_SOURCE_DIR}" STREQUAL "${CMAKE_BINARY_DIR}")
  message(FATAL_ERROR "In-source builds in ${CMAKE_BINARY_DIR} are not "
   "allowed, please remove ./CMakeCache.txt and ./CMakeFiles/, create a "
   "separate build directory and run cmake from there.")
endif("${CMAKE_SOURCE_DIR}" STREQUAL "${CMAKE_BINARY_DIR}")

# Set local module path.
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

# Build universal ARM64 and x86_64 binaries on Mac.
if(BUILD_OSX_UNIVERSAL)
set(CMAKE_OSX_ARCHITECTURES "x86_64;arm64")
endif(BUILD_OSX_UNIVERSAL)

# Return the date (yyyy-mm-dd)
string(TIMESTAMP DATE_RESULT "%Y-%m-%d" UTC)
message(STATUS "Compilation date = XX${DATE_RESULT}XX")
# Written to a generated source file rather than passed as a compile
# definition: a definition would change every compile command each day,
# forcing a full rebuild (wxWidgets included) and defeating ccache.
# configure_file() only rewrites the file when the date changes.
configure_file(cmake/build_date.cpp.in ${CMAKE_BINARY_DIR}/generated/build_date.cpp @ONLY)

# Generate custom CTest config
configure_file(cmake/CTestCustom.cmake ${CMAKE_BINARY_DIR})

# Set default build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "RelWithDebInfo")
    message(STATUS "Build type not specified, defaulting to ${CMAKE_BUILD_TYPE}")
endif(NOT CMAKE_BUILD_TYPE)

# Work around for not using a svn working copy.
#add_definitions(-D_NO_AUTOTOOLS_)

#
# Find the git hash if this is a working copy.
#
include(cmake/CheckGit.cmake)
include(cmake/CheckLibraryUsable.cmake)
CheckGitSetup()

# Set default build flags.
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -g")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -g")
if(APPLE)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -stdlib=libc++")
    set(CMAKE_OBJCXX_FLAGS "${CMAKE_OBJCXX_FLAGS} -g")
endif(APPLE)

# Clang otherwise embeds header timestamps in precompiled headers, which
# makes every fresh checkout produce a different PCH and miss in ccache.
if(CMAKE_C_COMPILER_ID MATCHES "Clang" AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options("SHELL:-Xclang -fno-pch-timestamp")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

#
# Setup cmake options
#
set(CMAKE_VERBOSE_MAKEFILE TRUE CACHE BOOL "Verbose makefile.")
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE CACHE BOOL "Enable IDE features.")
set(USE_STATIC_DEPS FALSE CACHE BOOL
    "Download and build static libraries instead of system libraries.")
set(USE_STATIC_PORTAUDIO FALSE CACHE BOOL
    "Download and build static portaudio instead of the system library.")
set(USE_STATIC_SNDFILE FALSE CACHE BOOL
    "Download and build static sndfile instead of the system library.")
set(USE_STATIC_SPEEXDSP FALSE CACHE BOOL
    "Download and build static speex instead of the system library.")
set(BOOTSTRAP_WXWIDGETS FALSE CACHE BOOL
    "Download and build static wxWidgets instead of the system library.")
set(USE_NATIVE_AUDIO TRUE CACHE BOOL
    "Use native audio code instead of PortAudio for audio I/O. Defaults to true.")
option(FREEDV_SYSTEM_DEPS
    "Only use installed libraries, and download nothing (for distribution packages)" OFF)

# Where FreeDV would otherwise download and build a library itself: with
# FREEDV_SYSTEM_DEPS, an error instead.
macro(freedv_require_system_dep what hint)
    if(FREEDV_SYSTEM_DEPS)
        message(FATAL_ERROR "FREEDV_SYSTEM_DEPS is set, but no usable installed ${what} was found: ${hint}")
    endif()
endmacro()
set(SIGN_WINDOWS_BINARIES FALSE CACHE BOOL
    "Enable signing of Windows binaries. See CODE_SIGNING.md for info.")
set(ENABLE_ASAN FALSE CACHE BOOL
    "Instruments the build with AddressSanitizer for memory checks.")
set(ENABLE_RTSAN FALSE CACHE BOOL
    "Instruments the build with RealtimeSanitizer for RT safety checks.")
set(ENABLE_TSAN FALSE CACHE BOOL
    "Instruments the build with ThreadSanitizer for thread checks.")
set(ENABLE_UBSAN FALSE CACHE BOOL
    "Instruments the build with UndefinedBehaviorSanitizer for undefined behavior checks.")
if (LINUX)
set(STATIC_LIBGCC FALSE CACHE BOOL
    "Staticly links libgcc and libstdc++ (Linux only)")
endif (LINUX)
set(ENABLE_LTO FALSE CACHE BOOL
    "Enable Link Time Optimization (LTO)")
set(PGO_INSTRUMENT CACHE BOOL
    "Instrument for Profile Guided Optimization (PGO) (Clang only)")
set(PGO_USE_PROFILE CACHE STRING
    "Use profile data generated by PGO_INSTRUMENT to optimize binary (Clang only)")

if(ENABLE_LTO)
include(CheckIPOSupported)
check_ipo_supported(RESULT result)
if(result)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)
endif(result)
endif(ENABLE_LTO)

if(PGO_INSTRUMENT AND PGO_USE_PROFILE)
    message(FATAL_ERROR "Cannot set both PGO_INSTRUMENT and PGO_USE_PROFILE.")
elseif(PGO_INSTRUMENT)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fprofile-generate -ftemporal-profile")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fprofile-generate -ftemporal-profile")
    set(CMAKE_OBJCXX_FLAGS "${CMAKE_OBJCXX_FLAGS} -fprofile-generate -ftemporal-profile")
elseif(PGO_USE_PROFILE)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wno-profile-instr-unprofiled -fprofile-use=${PGO_USE_PROFILE}")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-profile-instr-unprofiled -fprofile-use=${PGO_USE_PROFILE}")
    set(CMAKE_OBJCXX_FLAGS "${CMAKE_OBJCXX_FLAGS} -Wno-profile-instr-unprofiled -fprofile-use=${PGO_USE_PROFILE}")
    if(BUILD_OSX_UNIVERSAL)
        # The profile is made with an ARM build only. Some functions compile
        # differently for x86_64, so the x86_64 half doesn't find their
        # profile ("function control flow change detected (hash mismatch)",
        # an error with -Werror) and builds them without it, as it does
        # functions the profile never reached. (Some of wxWidgets' do on
        # arm64 too, built universal rather than for arm64 alone.) Not
        # -Xarch_x86_64 only: the precompiled headers are built for each
        # architecture apart, and on arm64 it'd be an unused argument.
        set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wno-backend-plugin")
        set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-backend-plugin")
        set(CMAKE_OBJCXX_FLAGS "${CMAKE_OBJCXX_FLAGS} -Wno-backend-plugin")
    endif(BUILD_OSX_UNIVERSAL)
endif(PGO_INSTRUMENT AND PGO_USE_PROFILE)
 
if(ENABLE_ASAN)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fsanitize=address")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fsanitize=address")
    set(CMAKE_OBJCXX_FLAGS "${CMAKE_OBJCXX_FLAGS} -fsanitize=address")
endif(ENABLE_ASAN)

if(ENABLE_RTSAN)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fsanitize=realtime")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fsanitize=realtime")
    set(CMAKE_OBJCXX_FLAGS "${CMAKE_OBJCXX_FLAGS} -fsanitize=realtime")
endif(ENABLE_RTSAN)

if(ENABLE_TSAN)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fsanitize=thread")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fsanitize=thread")
    set(CMAKE_OBJCXX_FLAGS "${CMAKE_OBJCXX_FLAGS} -fsanitize=thread")
endif(ENABLE_TSAN)

if(ENABLE_UBSAN)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fsanitize=undefined")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fsanitize=undefined")
    set(CMAKE_OBJCXX_FLAGS "${CMAKE_OBJCXX_FLAGS} -fsanitize=undefined")
endif(ENABLE_UBSAN)

if(ENABLE_UBSAN OR ENABLE_TSAN OR ENABLE_ASAN OR ENABLE_RTSAN)
set(SANITIZERS_ENABLED TRUE)
else(ENABLE_UBSAN OR ENABLE_TSAN OR ENABLE_ASAN OR ENABLE_RTSAN)
set(SANITIZERS_ENABLED FALSE)
endif(ENABLE_UBSAN OR ENABLE_TSAN OR ENABLE_ASAN OR ENABLE_RTSAN)

# Sets how a test passes. Without sanitizers, it passes when its output
# matches the optional pass regex (or, if none is given, when it exits
# successfully). With them, the builds are too slow for the tests' own
# checks to mean much, so a test passes as long as no sanitizer reported
# anything: what it exits with is ignored, though it still fails if it
# crashes or times out. Must be called from the directory that added the test.
function(freedv_set_test_pass_criteria testName)
    set(passRegex "${ARGN}")
    if(SANITIZERS_ENABLED)
        set_tests_properties(${testName} PROPERTIES
            PASS_REGULAR_EXPRESSION ".*"
            FAIL_REGULAR_EXPRESSION "WARNING: ThreadSanitizer|ERROR: ThreadSanitizer|FATAL: ThreadSanitizer|ERROR: AddressSanitizer|ERROR: LeakSanitizer|ERROR: RealtimeSanitizer|UndefinedBehaviorSanitizer|runtime error:")
    elseif(passRegex)
        set_tests_properties(${testName} PROPERTIES PASS_REGULAR_EXPRESSION "${passRegex}")
    endif()
endfunction()

if(SIGN_WINDOWS_BINARIES)
    if(NOT WIN32 AND NOT MINGW)
        message(FATAL_ERROR "Signing only makes sense for Windows builds.")
    endif(NOT WIN32 AND NOT MINGW)

    if(NOT DEFINED PKCS11_KEY_FILE OR NOT DEFINED PKCS11_CERTIFICATE_FILE OR NOT DEFINED INTERMEDIATE_CERT_FILE)
        message(FATAL_ERROR "Must provide key and certificate files.")
    endif(NOT DEFINED PKCS11_KEY_FILE OR NOT DEFINED PKCS11_CERTIFICATE_FILE OR NOT DEFINED INTERMEDIATE_CERT_FILE)

    # Default PKCS#11 engine if not provided.
    if(NOT DEFINED PKCS11_ENGINE)
        # XXX -- assuming Ubuntu on amd64
        set(PKCS11_ENGINE /usr/lib/x86_64-linux-gnu/engines-3/pkcs11.so)
    endif(NOT DEFINED PKCS11_ENGINE)
  
    # Default PKCS#11 module if not provided.
    if(NOT DEFINED PKCS11_MODULE)
        # XXX -- we're assuming Ubuntu amd64 and SafeNet here.
        set(PKCS11_MODULE /usr/lib/libeToken.so)
    endif(NOT DEFINED PKCS11_MODULE)

    # Default timestamping server
    if(NOT DEFINED TIMESTAMP_SERVER)
        set(TIMESTAMP_SERVER http://timestamp.digicert.com/)    
    endif(NOT DEFINED TIMESTAMP_SERVER)

    # Default hash algorithm
    if(NOT DEFINED SIGN_HASH)
        set(SIGN_HASH sha256)
    endif(NOT DEFINED SIGN_HASH)

    # Look for osslsigncode    
    find_program(
        OSSLSIGNCODE_BIN
        osslsigncode
        REQUIRED)

    # Generate command to execute for signing binaries.
    file(READ ${PKCS11_KEY_FILE} PKCS11_KEY_TMP)
    file(READ ${PKCS11_CERTIFICATE_FILE} PKCS11_CERTIFICATE_TMP)
    string(REPLACE "\n" "" PKCS11_KEY "${PKCS11_KEY_TMP}")
    string(REPLACE "\n" "" PKCS11_CERTIFICATE "${PKCS11_CERTIFICATE_TMP}")

    if (DEFINED PKCS11_SECONDARY_KEY_FILE)
        file(READ ${PKCS11_SECONDARY_KEY_FILE} PKCS11_SECONDARY_KEY_TMP)
        string(REPLACE "\n" "" PKCS11_SECONDARY_KEY "${PKCS11_SECONDARY_KEY_TMP}")
    endif (DEFINED PKCS11_SECONDARY_KEY_FILE)
 
    if (DEFINED PKCS11_SECONDARY_CERTIFICATE_FILE)
        file(READ ${PKCS11_SECONDARY_CERTIFICATE_FILE} PKCS11_SECONDARY_CERTIFICATE_TMP)
        string(REPLACE "\n" "" PKCS11_SECONDARY_CERTIFICATE "${PKCS11_SECONDARY_CERTIFICATE_TMP}")
    endif (DEFINED PKCS11_SECONDARY_CERTIFICATE_FILE)
 
endif(SIGN_WINDOWS_BINARIES)

if(USE_STATIC_DEPS)
    set(USE_STATIC_PORTAUDIO TRUE FORCE)
    set(USE_STATIC_SNDFILE TRUE FORCE)
    set(USE_STATIC_SPEEXDSP TRUE FORCE)
endif(USE_STATIC_DEPS)

#
# Find DBus (Linux only)--this is so that we can use
# rtkit to request real-time scheduling for our audio 
# threads.
if (LINUX)
    message(STATUS "Looking for DBus...")
    find_package(DBus)
    if (DBus_FOUND)
        message(STATUS "Found DBus, will attempt to use rtkit for real-time threading")
    endif (DBus_FOUND)
endif (LINUX)

#
# Find wxWidgets
#
set(DARK_MODE_DISABLE "false")
if(NOT BOOTSTRAP_WXWIDGETS)
    message(STATUS "Looking for wxWidgets...")
    if(WXCONFIG)
        message(STATUS "wx-config: ${WXCONFIG}")
        set(wxWidgets_CONFIG_EXECUTABLE ${WXCONFIG})
    endif(WXCONFIG)
    if(WXRC)
        message(STATUS "wxrc: ${WXRC}")
        set(wxWidgets_wxrc_EXECUTABLE ${WXRC})
    endif(WXRC)
    set(WX_VERSION_MIN 3.0.0)
    set(WX_31_VERSION_MIN 3.1.3)
    find_package(wxWidgets COMPONENTS core base aui html net adv propgrid)
    if(NOT wxWidgets_FOUND)
        set(BOOTSTRAP_WXWIDGETS TRUE)
    else()
        execute_process(COMMAND sh "${wxWidgets_CONFIG_EXECUTABLE}" --version
            OUTPUT_VARIABLE WX_VERSION)
        string(STRIP ${WX_VERSION} WX_VERSION)
        if(WX_VERSION VERSION_EQUAL ${WX_VERSION_MIN}
           OR WX_VERSION VERSION_GREATER ${WX_VERSION_MIN})
            message(STATUS "wxWidgets version: ${WX_VERSION}")
            if(WIN32 OR APPLE)
                message(WARNING 
                    "On Windows and macOS, FreeDV patches wxWidgets to ensure consistent UI behavior across platforms."
                    "It is highly recommended to allow FreeDV to build its own wxWidgets with these patches by setting "
                    "-DBOOTSTRAP_WXWIDGETS=TRUE instead of using any version of wxWidgets already on the system. "
                    "Alternatively, you can apply the patch in cmake/wxWidgets-Direct2D-color-font.patch to the wxWidgets "
                    "source tree and build it yourself.")
            endif(WIN32 OR APPLE)
        else()
            set(BOOTSTRAP_WXWIDGETS TRUE)
        endif()
    endif()
endif()

if(BOOTSTRAP_WXWIDGETS)
    message(STATUS "Adding wxWidgets build target...")
    freedv_require_system_dep("wxWidgets (3.0 or later)" "install its development package, or point WXCONFIG at its wx-config.")
    include(cmake/BuildWxWidgets.cmake)
    include(cmake/ReleaseBuildOfDependency.cmake)
    freedv_release_build_of_dependency("${wxwidgets_SOURCE_DIR}")
else()
    if(APPLE)
        if(WX_VERSION VERSION_EQUAL ${WX_31_VERSION_MIN}
           OR WX_VERSION VERSION_GREATER ${WX_31_VERSION_MIN})
            set(DARK_MODE_DISABLE "false")
        else()
            set(DARK_MODE_DISABLE "true")
       endif()
    endif(APPLE)
endif()

#
# Various hacks and work arounds for building under MinGW.
#
if(MINGW)
    message(STATUS "System is MinGW.")
    # Default to static build of portaudio until I can figure out why the
    # shared DLL doesn't work.
    set(USE_STATIC_PORTAUDIO TRUE)
    # Setup HOST variables.
    include(cmake/MinGW.cmake)

    # This sets up the exe icon for windows under mingw.
    set(RES_FILES "${CMAKE_BINARY_DIR}/freedv.rc")
    set(CMAKE_RC_COMPILER_INIT windres)
    enable_language(RC)
    set(CMAKE_RC_COMPILE_OBJECT
        "<CMAKE_RC_COMPILER> --include-dir ${CMAKE_BINARY_DIR}/_deps/wxwidgets-src/include <FLAGS> -O coff <DEFINES> -i <SOURCE> -o <OBJECT>")
    include(InstallRequiredSystemLibraries)
endif(MINGW)

# Math library is automatic on MinGW
if(UNIX)
    set(CMAKE_REQUIRED_INCLUDES math.h)
    set(CMAKE_REQUIRED_LIBRARIES m)
endif(UNIX)

# Find some standard headers and functions.
include(CheckIncludeFiles)
check_include_files("byteswap.h"   HAVE_BYTESWAP_H)
check_include_files("limits.h"     HAVE_LIMITS_H)
check_include_files("stddef.h"     HAVE_STDDEF_H)
check_include_files("stdlib.h"     HAVE_STDLIB_H)
check_include_files("string.h"     HAVE_STRING_H)
check_include_files("strings.h"    HAVE_STRINGS_H)
check_include_files("ltdl.h"       HAVE_LTDL_H)
check_include_files("inttypes.h"   HAVE_INTTYPES_H)
check_include_files("sys/stat.h"   HAVE_SYS_STAT_H)
check_include_files("sys/types.h"  HAVE_SYS_TYPES_H)

include(CheckTypeSize)
check_type_size("int" SIZEOF_INT)

include(CheckFunctionExists)
check_function_exists(floor HAVE_FLOOR)
check_function_exists(memset HAVE_MEMSET)
check_function_exists(pow HAVE_POW)
check_function_exists(sqrt HAVE_SQRT)
check_function_exists(fseeko HAVE_FSEEKO)
check_function_exists(fmemopen HAVE_FMEMOPEN)
check_function_exists(strcasecmp HAVE_STRCASECMP)
check_function_exists(vsnprintf HAVE_VSNPRINTF)

include(CheckSymbolExists)
check_symbol_exists("_fseeki64" "stdio.h" HAVE__FSEEKI64)

# main.h requires patching to find config.h as it current looks in the
# source directory and the generated file goes in the binary directory.
configure_file ("${PROJECT_SOURCE_DIR}/cmake/config.h.in"
                "${PROJECT_BINARY_DIR}/config.h" )
include_directories(${PROJECT_BINARY_DIR})

# Config file for bundled sox sources
configure_file("${PROJECT_SOURCE_DIR}/cmake/soxconfig.h.in"
               "${PROJECT_BINARY_DIR}/soxconfig.h")

# Pthread Library
# Actually not needed if compiling with c++11 or higher...
find_package(Threads REQUIRED)
message(STATUS "Threads library flags: ${CMAKE_THREAD_LIBS_INIT}")

#
# Build freedv-backend
# 
include(cmake/BuildFreeDVBackend.cmake)

# freedv-backend builds LibreSSL itself where there's no OpenSSL to use (or
# when told to with USE_STATIC_LIBRESSL).
include(FetchContent)
FetchContent_GetProperties(LibreSSL)
if(libressl_POPULATED)
    include(cmake/ReleaseBuildOfDependency.cmake)
    freedv_release_build_of_dependency("${libressl_SOURCE_DIR}")
endif()

if (NOT USE_NATIVE_AUDIO AND LINUX)
    message(WARNING "Use of PortAudio on Linux has been deprecated and may be explicitly disallowed in a future release. It is highly recommended that you use FreeDV's built-in PulseAudio support instead as this generally gives better results, especially on distributions that now use pipewire for audio.")
endif(NOT USE_NATIVE_AUDIO AND LINUX)

if (USE_NATIVE_AUDIO)
    if (APPLE OR LINUX OR WIN32)
        add_definitions(-DAUDIO_ENGINE_NATIVE_ENABLE)
        set(NATIVE_AUDIO_AVAILABLE TRUE)
    else (APPLE OR LINUX OR WIN32)
        message(WARNING "No native audio API support for platforms other than Linux, macOS and Windows. Using PortAudio instead.")
    endif(APPLE OR LINUX OR WIN32)
endif(USE_NATIVE_AUDIO)

#
# Find or build portaudio/PulseAudio Library
#
if(NOT USE_STATIC_PORTAUDIO AND NOT NATIVE_AUDIO_AVAILABLE)
    message(STATUS "Looking for portaudio...")
    find_package(portaudio-2.0)
    if(PORTAUDIO_FOUND)
        message(STATUS "  portaudio library: ${PORTAUDIO_LIBRARIES}")
        message(STATUS "  portaudio headers: ${PORTAUDIO_INCLUDE_DIRS}")
        if(pkgcfg_lib_PORTAUDIO_portaudio)
        set(PORTAUDIO_LINK_LIBS ${pkgcfg_lib_PORTAUDIO_portaudio})
        else(pkgcfg_lib_PORTAUDIO_portaudio)
        set(PORTAUDIO_LINK_LIBS ${PORTAUDIO_LIBRARIES})
        endif(pkgcfg_lib_PORTAUDIO_portaudio)
        CheckLibraryUsable(PORTAUDIO_USABLE
            SYMBOL Pa_Initialize HEADER portaudio.h
            LIBRARIES ${PORTAUDIO_LINK_LIBS} INCLUDE_DIRS ${PORTAUDIO_INCLUDE_DIRS})
    endif(PORTAUDIO_FOUND)
    if(PORTAUDIO_USABLE)
        list(APPEND FREEDV_LINK_LIBS ${PORTAUDIO_LINK_LIBS})
        include_directories(${PORTAUDIO_INCLUDE_DIRS})
        if(NOT ${PORTAUDIO_VERSION} EQUAL 19 AND NOT MINGW)
            message(WARNING "Portaudio versions other than 19 are known to have issues. You have been warned!")
        endif()
    else(PORTAUDIO_USABLE)
        message(STATUS "Will attempt static build of portaudio.")
        freedv_require_system_dep("PortAudio" "install its development package (or use native audio, -DUSE_NATIVE_AUDIO=ON).")
        include(cmake/Buildportaudio-2.0.cmake)
    endif(PORTAUDIO_USABLE)
elseif(USE_NATIVE_AUDIO AND LINUX)
    message(STATUS "Finding PulseAudio...")
    find_package(PulseAudio REQUIRED)
    if(PULSEAUDIO_FOUND)
        message(STATUS "  PulseAudio library: ${PULSEAUDIO_LIBRARY}")
        message(STATUS "  PulseAudio headers: ${PULSEAUDIO_INCLUDE_DIR}")
        list(APPEND FREEDV_LINK_LIBS ${PULSEAUDIO_LIBRARY})
        include_directories(${PULSEAUDIO_INCLUDE_DIR})
    else()
        message(FATAL_ERROR "PulseAudio library not found.
On Linux systems try installing:
    pulseaudio-libs-devel  (RPM based systems)
    libpulse-dev           (DEB based systems)
")
     endif()
elseif(USE_NATIVE_AUDIO AND APPLE)
    message(STATUS "Using FreeDV-developed Core Audio implementation for macOS")
elseif(USE_NATIVE_AUDIO AND WIN32)
    message(STATUS "Using FreeDV-developed WASAPI implementation for Windows")
elseif(NOT NATIVE_AUDIO_AVAILABLE)
    message(STATUS "Will attempt static build of portaudio.")
    freedv_require_system_dep("PortAudio" "install its development package (or use native audio, -DUSE_NATIVE_AUDIO=ON).")
    include(cmake/Buildportaudio-2.0.cmake)
else()
    message(FATAL_ERROR "Cannot enable both native audio and PortAudio at the same time.")
endif()

#
# Hamlib library
#
message(STATUS "Looking for hamlib...")
find_path(HAMLIB_INCLUDE_DIR hamlib/rig.h)
find_library(HAMLIB_LIBRARY hamlib PATH_SUFFIXES hamlib)
message(STATUS "  Hamlib library: ${HAMLIB_LIBRARY}")
message(STATUS "  Hamlib headers: ${HAMLIB_INCLUDE_DIR}")
if(HAMLIB_LIBRARY AND HAMLIB_INCLUDE_DIR)
    CheckLibraryUsable(HAMLIB_USABLE
        SYMBOL rig_init HEADER hamlib/rig.h
        LIBRARIES ${HAMLIB_LIBRARY} INCLUDE_DIRS ${HAMLIB_INCLUDE_DIR})
endif(HAMLIB_LIBRARY AND HAMLIB_INCLUDE_DIR)
if(HAMLIB_USABLE)
    message(STATUS "Hamlib library found.")
    include_directories(${HAMLIB_INCLUDE_DIR})
    list(APPEND FREEDV_LINK_LIBS ${HAMLIB_LIBRARY})

    # Special-case to determine whether the user is using Hamlib >=4.6.
    # In 4.6, RIGCAPS_NO_CONST is no longer defined and causes compiler 
    # errors during build without special logic to handle this. This may
    # also be true in 4.7 as the test script below prints 4.7~git on Fedora
    # 42 as of 2025-06-15.
    if (NOT CMAKE_CROSSCOMPILING)
        if (CMAKE_VERSION VERSION_LESS 3.25)
            set(_HAMLIB_TRY_RUN_BINDIR "${CMAKE_CURRENT_BINARY_DIR}/HamlibTryRun")
            message(STATUS "Using old try_run syntax for CMake ${CMAKE_VERSION}")
        else()
            set(_HAMLIB_TRY_RUN_BINDIR "SOURCES")
            message(STATUS "Using new try_run syntax for CMake ${CMAKE_VERSION}")
        endif(CMAKE_VERSION VERSION_LESS 3.25)
        try_run(HAMLIB_RUN_RESULT HAMLIB_COMPILE_RESULT
            ${_HAMLIB_TRY_RUN_BINDIR} ${CMAKE_SOURCE_DIR}/cmake/hamlib-test.c
            CMAKE_FLAGS -DINCLUDE_DIRECTORIES=${HAMLIB_INCLUDE_DIR}
            LINK_LIBRARIES ${HAMLIB_LIBRARY}
            RUN_OUTPUT_VARIABLE HAMLIB_VERSION)
        if (NOT HAMLIB_COMPILE_RESULT OR NOT HAMLIB_RUN_RESULT OR NOT HAMLIB_VERSION)
            message(FATAL_ERROR "Could not determine Hamlib version.")
        else()
            if (NOT HAMLIB_VERSION STRLESS "Hamlib 4.6")
                message(STATUS "Enabling Hamlib 4.6 compile workaround.")
                add_definitions(-DHAMLIB_CONST_WORKAROUND)
            else()
                message(STATUS "Found ${HAMLIB_VERSION} - NOT enabling Hamlib 4.6 compile workaround.")
            endif (NOT HAMLIB_VERSION STRLESS "Hamlib 4.6")
            if (NOT HAMLIB_VERSION STRLESS "Hamlib 4.5")
                message(STATUS "Hamlib: Using rigerror2() for friendlier errors")
                add_definitions(-DHAMLIB_USE_FRIENDLY_ERRORS)
            endif (NOT HAMLIB_VERSION STRLESS "Hamlib 4.5")
        endif (NOT HAMLIB_COMPILE_RESULT OR NOT HAMLIB_RUN_RESULT OR NOT HAMLIB_VERSION)
    endif (NOT CMAKE_CROSSCOMPILING)

    # Hamlib 4.7+ moves rig_state to hamlib/rig_state.h. Look for this file.
    find_file(
        HAMLIB_RIG_STATE_H
	"rig_state.h"
	PATHS "${HAMLIB_INCLUDE_DIR}/hamlib"
	NO_DEFAULT_PATH)
    if (NOT HAMLIB_RIG_STATE_H STREQUAL "HAMLIB_RIG_STATE_H-NOTFOUND")
        message(STATUS "Hamlib: rig state is in rig_state.h, not rig.h.")
        add_definitions(-DHAMLIB_USE_SEPARATE_RIG_STATE_H)
    endif (NOT HAMLIB_RIG_STATE_H STREQUAL "HAMLIB_RIG_STATE_H-NOTFOUND")
else(HAMLIB_USABLE)
    message(STATUS "Using own Hamlib build")
    freedv_require_system_dep("Hamlib" "install its development package.")
    include(cmake/BuildHamlib.cmake)
endif(HAMLIB_USABLE)

#
# hidapi, for CM108 GPIO PTT (not needed on Linux)
#
if(APPLE OR WIN32)
    include(cmake/BuildHidapi.cmake)
endif(APPLE OR WIN32)

# r8brain-free-src (header-only, bundled in src/3rdparty/r8brain)

#
# sndfile Library
#
if(NOT USE_STATIC_SNDFILE)
    message(STATUS "Looking for sndfile...")
    find_library(LIBSNDFILE sndfile)
    find_path(LIBSNDFILE_INCLUDE_DIR sndfile.h)
    message(STATUS "  sndfile library: ${LIBSNDFILE}")
    message(STATUS "  sndfile headers: ${LIBSNDFILE_INCLUDE_DIR}")
    if(LIBSNDFILE AND LIBSNDFILE_INCLUDE_DIR)
        CheckLibraryUsable(LIBSNDFILE_USABLE
            SYMBOL sf_open HEADER sndfile.h
            LIBRARIES ${LIBSNDFILE} INCLUDE_DIRS ${LIBSNDFILE_INCLUDE_DIR})
    endif(LIBSNDFILE AND LIBSNDFILE_INCLUDE_DIR)

    if(LIBSNDFILE_USABLE)
        include_directories(${LIBSNDFILE_INCLUDE_DIR})

        # Some Linux distros don't include MP3 support for libsamplefile. 
        # Check for this, and if we don't have the needed config, disable 
        # MP3 support in the app.
        if (NOT CMAKE_CROSSCOMPILING)
            if (CMAKE_VERSION VERSION_LESS 3.25)
                set(_SNDFILE_TRY_RUN_BINDIR "${CMAKE_CURRENT_BINARY_DIR}/SndfileTryRun")
                message(STATUS "Using old try_run syntax for CMake ${CMAKE_VERSION}")
            else()
                set(_SNDFILE_TRY_RUN_BINDIR "SOURCES")
                message(STATUS "Using new try_run syntax for CMake ${CMAKE_VERSION}")
            endif(CMAKE_VERSION VERSION_LESS 3.25)
            try_run(SAMPLEFILE_RUN_RESULT SAMPLEFILE_COMPILE_RESULT
                ${_SNDFILE_TRY_RUN_BINDIR} ${CMAKE_SOURCE_DIR}/cmake/sndfile-test.c
                CMAKE_FLAGS -DINCLUDE_DIRECTORIES=${LIBSNDFILE_INCLUDE_DIR}
                LINK_LIBRARIES ${LIBSNDFILE}
                RUN_OUTPUT_VARIABLE SNDFILE_MP3_ENABLED)
            if (NOT SAMPLEFILE_COMPILE_RESULT OR NOT SNDFILE_MP3_ENABLED)
                message(STATUS "No MP3 support in sndfile, disabling.")
                add_definitions(-DSNDFILE_NO_MP3_SUPPORT)
            endif (NOT SAMPLEFILE_COMPILE_RESULT OR NOT SNDFILE_MP3_ENABLED)
        endif (NOT CMAKE_CROSSCOMPILING)

        list(APPEND FREEDV_LINK_LIBS ${LIBSNDFILE})
    else(LIBSNDFILE_USABLE)
        message(STATUS "Will attempt static build of sndfile.")
        freedv_require_system_dep("libsndfile" "install its development package.")
        include(cmake/BuildSndfile.cmake)
    endif(LIBSNDFILE_USABLE)
else(NOT USE_STATIC_SNDFILE)
    message(STATUS "Will attempt static build of sndfile.")
    freedv_require_system_dep("libsndfile" "install its development package.")
    include(cmake/BuildSndfile.cmake)
endif(NOT USE_STATIC_SNDFILE)

if(wxWidgets_FOUND)
    include("${wxWidgets_USE_FILE}")
    list(APPEND FREEDV_LINK_LIBS ${wxWidgets_LIBRARIES})
endif(wxWidgets_FOUND)

#
# Find libdl for dlopen/dlclose
#
if(CMAKE_SYSTEM_NAME MATCHES "Linux")
    message("System is Linux")
    message(STATUS "Looking for dl library.")
    find_library(DL_LIBRARY dl)
    if(DL_LIBRARY)
        message(STATUS "  dl library: ${DL_LIBRARY}")
        list(APPEND FREEDV_LINK_LIBS ${DL_LIBRARY})
    else()
        message(FATAL_ERROR "dl library not found.
On Linux systems try installing:
    glibc-devel  (RPM based systems)
    glibc-dev (DEB based systems)"
        )
    endif()
endif()

# Timing statistics for the TX and RX threads, logged after Stop (see
# TxRxThread.cpp). They cost time on every block, so they're off by default.
option(ENABLE_PROCESSING_STATS "Log TX/RX processing time statistics after Stop." OFF)
if(ENABLE_PROCESSING_STATS)
    add_compile_definitions(ENABLE_PROCESSING_STATS)
endif(ENABLE_PROCESSING_STATS)

# Enable CTest tests for freedv-gui
option(UNITTEST "Build unittest binaries." OFF)
if(UNITTEST)
enable_testing()
endif(UNITTEST)

#
# Translations (needs to come before src so the app bundle can include them)
#
add_subdirectory(po)

#
# Freedv
#
add_subdirectory(src)

# Icons and desktop file
add_subdirectory(contrib)

message(STATUS "Build type will be: ${CMAKE_BUILD_TYPE}")

# CPack configuration for Windows and Linux.
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "HF Digital Voice for Radio Amateurs")
set(CPACK_PACKAGE_VENDOR "CMake")
#set(CPACK_PACKAGE_DESCRIPTION_FILE "${CMAKE_CURRENT_SOURCE_DIR}/README")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/COPYING")
set(CPACK_PACKAGE_VERSION_MAJOR ${FreeDV_VERSION_MAJOR})
set(CPACK_PACKAGE_VERSION_MINOR ${FreeDV_VERSION_MINOR})
# CPack expects a patch level version so set it here and override if we
# are actually setting one.
set(CPACK_PACKAGE_VERSION_PATCH 0)
if(FreeDV_VERSION_PATCH)
    set(CPACK_PACKAGE_VERSION_PATCH ${FreeDV_VERSION_PATCH})
endif()
if(FreeDV_VERSION_TWEAK)
    set(CPACK_PACKAGE_VERSION_PATCH "${CPACK_PACKAGE_VERSION_PATCH}.${FreeDV_VERSION_TWEAK}")
    set(CPACK_VER_TWEAK "${CPACK_PACKAGE_VERSION_PATCH}")
else(FreeDV_VERSION_TWEAK)
    set(CPACK_VER_TWEAK "${CPACK_PACKAGE_VERSION_PATCH}.0")
endif(FreeDV_VERSION_TWEAK)
    
if(FREEDV_VERSION_TAG)
    if(GIT_HASH)
        set(CPACK_PACKAGE_VERSION_PATCH "${CPACK_PACKAGE_VERSION_PATCH}-${FREEDV_VERSION_TAG}-${DATE_RESULT}-${GIT_HASH}")
    else(GIT_HASH)
        set(CPACK_PACKAGE_VERSION_PATCH "${CPACK_PACKAGE_VERSION_PATCH}-${FREEDV_VERSION_TAG}-${DATE_RESULT}")
    endif(GIT_HASH)
    message(STATUS "package name = ${CPACK_PACKAGE_VERSION_PATCH}")
endif()

# Ensures that sample wav files are installed along with the application
install(
    DIRECTORY wav
    DESTINATION share/freedv-gui
    FILES_MATCHING PATTERN "*.wav")

# Install documentation for the current version: in the usual place for
# documentation on Linux etc., and alongside FreeDV's other files elsewhere
# (the Windows installer links to it there).
if(UNIX AND NOT APPLE)
    include(GNUInstallDirs)
    set(FREEDV_DOC_DIR ${CMAKE_INSTALL_DATAROOTDIR}/doc/freedv-gui)
else()
    set(FREEDV_DOC_DIR share/freedv-gui)
endif()
install(
    FILES USER_MANUAL.pdf USER_MANUAL.html USER_MANUAL.md
    DESTINATION ${FREEDV_DOC_DIR}
)    

if(WIN32 AND FREEDV_USING_LLVM_MINGW)
    # Install pdb files. Only llvm-mingw's lld produces one (via
    # -Wl,--pdb= in the toolchain file); gcc-mingw-w64 emits DWARF debug
    # info embedded in the binary instead, so there's nothing to install.
    install(
        FILES ${CMAKE_CURRENT_BINARY_DIR}/src/freedv.pdb
        DESTINATION bin
    )
endif(WIN32 AND FREEDV_USING_LLVM_MINGW)

if(WIN32)
    #
    # Cpack NSIS configuration for Windows.
    #

    # Detect if we're doing a 32-bit or 64-bit windows build.
    if(${CMAKE_SIZEOF_VOID_P} EQUAL 8)
        set(CMAKE_CL_64 TRUE)
        set(CPACK_NSIS_INSTALL_ROOT "$PROGRAMFILES64")
    endif()
    if(NOT ${CMAKE_BUILD_TYPE} STREQUAL "Debug")
        set(CPACK_STRIP_FILES TRUE)
    endif()
    configure_file(cmake/GetDependencies.cmake.in cmake/GetDependencies.cmake
        @ONLY
    )
    install(SCRIPT ${CMAKE_BINARY_DIR}/cmake/GetDependencies.cmake)

    # There is a bug in NSI that does not handle full unix paths properly. Make
    # sure there is at least one set of four (4) backlasshes.
    #set(CPACK_PACKAGE_ICON "${CMake_SOURCE_DIR}/Utilities/Release\\\\InstallIcon.bmp")
    set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\\\freedv.exe")
    set(CPACK_NSIS_DISPLAY_NAME "${CPACK_PACKAGE_INSTALL_DIRECTORY}")
    set(CPACK_NSIS_PACKAGE_NAME "FreeDV")
    set(CPACK_PACKAGE_EXECUTABLES freedv;FreeDV)
    set(CPACK_NSIS_URL_INFO_ABOUT "http://freedv.org")
    set(CPACK_NSIS_MODIFY_PATH OFF)
    set(CPACK_NSIS_MENU_LINKS
        "http://freedv.org" "FreeDV Homepage")
    set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS "${CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS}\r\nDeleteRegKey HKLM 'SOFTWARE\\\\CODEC2-Project\\\\FreeDV'")
    set(CPACK_NSIS_MENU_LINKS "share/freedv-gui/USER_MANUAL.pdf" "FreeDV User Manual")

    set(CPACK_WIN_VERSION "${CPACK_PACKAGE_VERSION_MAJOR}.${CPACK_PACKAGE_VERSION_MINOR}.${CPACK_VER_TWEAK}")

    string(TIMESTAMP COPYRIGHT_YEAR "%Y")
    set(CPACK_NSIS_DEFINES
        "${CPACK_NSIS_DEFINES}
VIProductVersion \\\"${CPACK_WIN_VERSION}\\\"
VIFileVersion \\\"${CPACK_WIN_VERSION}\\\"
VIAddVersionKey \\\"ProductName\\\" \\\"FreeDV\\\"
VIAddVersionKey \\\"ProductVersion\\\" \\\"${CPACK_WIN_VERSION}\\\"
VIAddVersionKey \\\"Company\\\" \\\"FreeDV\\\"
VIAddVersionKey \\\"LegalCopyright\\\" \\\"Copyright (c) ${COPYRIGHT_YEAR} FreeDV\\\"
VIAddVersionKey \\\"FileDescription\\\" \\\"FreeDV - ${PROJECT_DESCRIPTION}\\\"
VIAddVersionKey \\\"FileVersion\\\" \\\"${CPACK_WIN_VERSION}\\\"
VIAddVersionKey \\\"GitHash\\\" \\\"${GIT_HASH}\\\"
    ")

    # Ensures that we don't need to constantly update the rc file on every new release.
    string(REPLACE "." "," VERSION_AS_RC ${CPACK_WIN_VERSION})
    configure_file(${CMAKE_SOURCE_DIR}/contrib/freedv.rc.in ${CMAKE_BINARY_DIR}/freedv.rc)

    # Already inside the if(WIN32) packaging block above, so this applies
    # to any MinGW flavor cross-compiling for Windows, not just llvm-mingw.
    set(CPACK_PACKAGE_FILE_NAME "FreeDV-${CPACK_PACKAGE_VERSION_MAJOR}.${CPACK_PACKAGE_VERSION_MINOR}.${CPACK_PACKAGE_VERSION_PATCH}-windows-${CMAKE_SYSTEM_PROCESSOR}")

    if(SIGN_WINDOWS_BINARIES)
        # Add finalize command for NSIS so the installer/uninstaller can be
        # signed too.
        set(CPACK_NSIS_FINALIZE_CMD "mv %1 %1.tmp; ${OSSLSIGNCODE_BIN} sign -pkcs11engine ${PKCS11_ENGINE} -pkcs11module ${PKCS11_MODULE} -pkcs11cert \\\"${PKCS11_CERTIFICATE}\\\" -key \\\"${PKCS11_KEY}\\\" -h ${SIGN_HASH} -comm -ts ${TIMESTAMP_SERVER} -ac ${INTERMEDIATE_CERT_FILE} -n \\\"FreeDV - ${PROJECT_DESCRIPTION}\\\" -i \\\"https://freedv.org/\\\" -in %1.tmp -out %1")
        if (PKCS11_SECONDARY_CERTIFICATE)
            set(CPACK_NSIS_FINALIZE_CMD "${CPACK_NSIS_FINALIZE_CMD}; mv %1 %1.tmp; ${OSSLSIGNCODE_BIN} sign -nest -pkcs11engine ${PKCS11_ENGINE} -pkcs11module ${PKCS11_MODULE} -pkcs11cert \\\"${PKCS11_SECONDARY_CERTIFICATE}\\\" -key \\\"${PKCS11_SECONDARY_KEY}\\\" -h ${SIGN_HASH} -comm -ts ${TIMESTAMP_SERVER} -ac ${INTERMEDIATE_CERT_FILE} -n \\\"FreeDV - ${PROJECT_DESCRIPTION}\\\" -i \\\"https://freedv.org/\\\" -in %1.tmp -out %1")
        endif (PKCS11_SECONDARY_CERTIFICATE)
        message(STATUS "Windows installer finalize command: ${CPACK_NSIS_FINALIZE_CMD}")
    endif(SIGN_WINDOWS_BINARIES)

    include(CPack)
elseif(UNIX AND NOT APPLE)
    # Linux packaging
    SET(CPACK_GENERATOR "DEB")
    SET(CPACK_DEBIAN_PACKAGE_MAINTAINER "Mooneer Salem <mooneer@gmail.com>") #required
    if(USE_NATIVE_AUDIO)
    SET(CPACK_DEBIAN_PACKAGE_DEPENDS "codec2 (>= 1.1.1), libspeexdsp1 (>= 1.2~rc1.2-1+b2), libwxgtk3.0-gtk3-0v5  (>= 3.0.4+dfsg-3), libpulse0 (>= 14.2-2), libhamlib2 (>= 3.3-10build1), libasound2 (>= 1.1.8-1), libao4 (>= 1.2.2+20180113-1), libgsm1 (>= 1.0.18-2), libsndfile1 (>= 1.0.28-6)")
    else(USE_NATIVE_AUDIO)
    SET(CPACK_DEBIAN_PACKAGE_DEPENDS "codec2 (>= 1.1.1), libspeexdsp1 (>= 1.2~rc1.2-1+b2), libwxgtk3.0-gtk3-0v5  (>= 3.0.4+dfsg-3), libportaudio2 (>= 19.6.0-1build1), libhamlib2 (>= 3.3-10build1), libasound2 (>= 1.1.8-1), libao4 (>= 1.2.2+20180113-1), libgsm1 (>= 1.0.18-2), libsndfile1 (>= 1.0.28-6)")
    endif(USE_NATIVE_AUDIO)

    SET(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    include(CPack)

endif(WIN32)

if(UNITTEST AND WIN32)
    # The unit tests can't be run where they're cross-compiled, so provide a
    # way of gathering them and the DLLs they need for running elsewhere:
    # "make collect_unit_tests" fills the unit_tests folder of the build.
    get_property(_unit_test_targets GLOBAL PROPERTY FREEDV_UNIT_TEST_TARGETS)
    set(_unit_test_files)
    foreach(_target ${_unit_test_targets})
        list(APPEND _unit_test_files "$<TARGET_FILE:${_target}>")
    endforeach()

    set(FREEDV_UNIT_TEST_LIST_FILE ${CMAKE_BINARY_DIR}/unit_tests.txt)
    set(FREEDV_UNIT_TEST_OUTPUT_DIR ${CMAKE_BINARY_DIR}/unit_tests)
    file(GENERATE OUTPUT ${FREEDV_UNIT_TEST_LIST_FILE} CONTENT "$<JOIN:${_unit_test_files},\n>\n")

    configure_file(cmake/CollectUnitTests.cmake.in cmake/CollectUnitTests.cmake @ONLY)
    add_custom_target(collect_unit_tests
        COMMAND ${CMAKE_COMMAND} -P ${CMAKE_BINARY_DIR}/cmake/CollectUnitTests.cmake
        DEPENDS unit_tests)
endif(UNITTEST AND WIN32)

if(UNITTEST)
# The below tests are currently Linux/macOS-only. A PowerShell version of fullduplex_* 
# for Windows is implemented in tests/TestFreeDVFullDuplex.ps1.
macro(DefineAudioTest utName)
    add_test(NAME fullduplex_${utName} 
             COMMAND sh -c "${CMAKE_CURRENT_SOURCE_DIR}/test/test_zeros.sh txrx ${utName}") 
    freedv_set_test_pass_criteria(fullduplex_${utName} "Got 1 sync changes")
endmacro()

DefineAudioTest(RADEV2)

# The -txfile/-txoutfile and -rxfile/-rxoutfile unit-test options.
add_test(NAME ut_file_recording
         COMMAND sh -c "${CMAKE_CURRENT_SOURCE_DIR}/test/test_ut_recording.sh")
freedv_set_test_pass_criteria(ut_file_recording "PASS: file input and output")

add_test(NAME rade_loss
         COMMAND sh -c "${CMAKE_CURRENT_SOURCE_DIR}/test/test_rade_loss.sh")

# (With sanitizers, this only checks that none of them reported anything:
# see freedv_set_test_pass_criteria().)
freedv_set_test_pass_criteria(rade_loss "PASS")

add_test(NAME rade_reporting_clean COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/test_rade_reporting.sh)
freedv_set_test_pass_criteria(rade_reporting_clean "Reporting callsign ZZ0ZZZ @ SNR")

add_test(NAME rade_reporting_awgn COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/test_rade_reporting.sh awgn)
freedv_set_test_pass_criteria(rade_reporting_awgn "Reporting callsign ZZ0ZZZ @ SNR")

add_test(NAME rade_reporting_mpp COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/test_rade_reporting.sh mpp)
freedv_set_test_pass_criteria(rade_reporting_mpp "Reporting callsign ZZ0ZZZ @ SNR")

# These four drive FreeDV end to end through virtual audio, and the Linux and
# macOS test steps run them without a ctest --timeout, so a stuck FreeDV, sox
# or parecord runs to the job's limit instead of failing the test. 900s is
# ~6x what they take (rade_loss 160s, the reporting ones 135-150s). Killed
# with SIGTERM, which the scripts clean up after; see TIMEOUT_SIGNAL_NAME.
set_tests_properties(rade_loss rade_reporting_clean rade_reporting_awgn rade_reporting_mpp
                     PROPERTIES TIMEOUT 900)

# The icon files for each platform: that they hold FreeDV's icon, in the sizes
# each looks for, and have been remade since contrib/icon last changed (see
# contrib/icon/update-icons.sh). The same everywhere, so not run on Windows.
if(NOT WIN32)
add_test(NAME icon_files
         COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/test_icon_files.py ${CMAKE_CURRENT_SOURCE_DIR})
set_tests_properties(icon_files PROPERTIES PASS_REGULAR_EXPRESSION "Icon files OK")
endif(NOT WIN32)

# The RADE verification report (test/rade_verification_report.py, which
# test/rade_verification_report.sh and test/RadeVerificationReport.ps1 run):
# what it makes of both loss tests' logs, and the report it writes. Needs no
# audio devices. Windows CI runs the script itself, through the .ps1.
if(NOT WIN32)
add_test(NAME rade_verification_report
         COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/test_rade_verification_report.py)
set_tests_properties(rade_verification_report PROPERTIES PASS_REGULAR_EXPRESSION "rade_verification_report tests OK")
endif(NOT WIN32)

# The icon that macOS shows for FreeDV.app (in the Finder, the Dock and so on)
# on the version of macOS it's run on. CI also runs this on older versions of
# macOS than it builds on (see .github/workflows/cmake-macos.yml).
if(APPLE)
add_test(NAME macos_app_icon
         COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/test_macos_app_icon.sh ${CMAKE_BINARY_DIR}/src/FreeDV.app)
set_tests_properties(macos_app_icon PROPERTIES PASS_REGULAR_EXPRESSION "PASS")
endif(APPLE)

# GUI tests: Python scripts that drive FreeDV's user interface (see test/gui).
# These are labeled so that they can be run (ctest -L gui) or skipped
# (ctest -LE gui) as a group. On macOS, they need four loopback audio devices
# (see test/gui/freedvtest/audio.py), and skip (exit code 77) what can't be
# done there. They take over the screen, keyboard focus and mouse pointer
# while they run. In sanitizer builds, as with the other tests, only a
# sanitizer's report in FreeDV's output fails them (the scripts show that
# output whenever there's one in it).
if(LINUX OR APPLE)
foreach(scenario first_run second_run receive_only odd_starting_points cancel auto_select radio_control tci tci_connection_test tci_audio cm108 hamlib_start reporting invalid_grid_square saved_invalid_grid_square invalid_callsign saved_invalid_callsign import import_more)
    add_test(NAME gui_setup_wizard_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_setup_wizard.py ${scenario})
    set_tests_properties(gui_setup_wizard_${scenario} PROPERTIES LABELS gui SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_setup_wizard_${scenario})
endforeach(scenario)

# These also need a window manager to be running and, other than live_view
# (which is skipped if the public FreeDV Reporter server can't be reached), the
# Python packages listed in test/gui/freedvtest/reporter.py.
foreach(scenario live_view stations sorting sorted_updates updates_while_sorted display_options damaged_layout sort_every_column centre_frequency_column tied_and_missing_times band_filter column_filters numeric_filters idle_filter columns status_message status_message_flags text_filters saved_filters selection qsy qsy_with_radio row_actions selected_row_then_removed turn_off off_at_start settings_while_running force_receive_only new_callsign refused_callsign window window_position connection_burst frequency_in_khz sideband sideband_follow sideband_manual sideband_analog sideband_follow_analog centre_frequency_analog)
    add_test(NAME gui_reporter_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_reporter.py ${scenario})
    set_tests_properties(gui_reporter_${scenario} PROPERTIES LABELS gui SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_reporter_${scenario})
endforeach(scenario)

# GTK only: it's GTK_THEME that turns the window dark here, which does
# nothing on macOS.
if(LINUX)
    add_test(NAME gui_reporter_dark_appearance
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_reporter.py dark_appearance)
    set_tests_properties(gui_reporter_dark_appearance PROPERTIES LABELS gui SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_reporter_dark_appearance)
endif(LINUX)

foreach(scenario buttons audio audio_tests radio radio_combined ptt_test tci tci_audio rig_control frequency_list frequency_list_from_main_window frequency_units_with_box_focused reporting voice_keyer display centre_frequency_display modem_and_debugging invalid_numbers invalid_grid_square saved_invalid_grid_square invalid_callsign saved_invalid_callsign out_of_range_config ptt_key_names auto_start while_running opened_while_running)
    add_test(NAME gui_settings_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_settings.py ${scenario})
    set_tests_properties(gui_settings_${scenario} PROPERTIES LABELS gui SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_settings_${scenario})
endforeach(scenario)

# These measure what FreeDV plays and records, so they're kept from running
# alongside anything else.
foreach(scenario transmit ptt_key ptt_key_elsewhere tx_level receive analog play_file play_file_loop voice_keyer voice_keyer_reply voice_keyer_files voice_keyer_re_record voice_keyer_re_record_same_file recording recording_options unwritable_files monitor_volume mouse_controls tune_level_per_band frequency_units time_out_timer voice_keyer_time_out ptt_key_time_out menus help_and_restore default_config config_migration_failure exit_menu reporting_without_callsign band_names appearance_change tab_layout heard_list window_geometry receive_reports receive_not_a_callsign callsign_change_while_transmitting test_tone duplex_while_running audio_while_running exit_while_tuning old_settings bad_command_line invalid_frequency restart_cycles stop_while_playing_file flapping_transmit stop_while_recording voice_keyer_recording_stop voice_keyer_recording_while_running exit_during_on_off udp_reporting_while_running window_icon window_position)
    add_test(NAME gui_main_window_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_main_window.py ${scenario})
    set_tests_properties(gui_main_window_${scenario} PROPERTIES LABELS gui RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_main_window_${scenario})
endforeach(scenario)

# The reporter scenario needs what the FreeDV Reporter tests do.
foreach(scenario manual frequency_in_khz centre_frequency callsign_list reporter selected_khz no_udp)
    add_test(NAME gui_log_qso_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_log_qso.py ${scenario})
    set_tests_properties(gui_log_qso_${scenario} PROPERTIES LABELS gui SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_log_qso_${scenario})
endforeach(scenario)

foreach(scenario controls out_of_range volume equalizer equalizer_receive_only noise_suppression default_config one_sound_card)
    add_test(NAME gui_filter_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_filter.py ${scenario})
    set_tests_properties(gui_filter_${scenario} PROPERTIES LABELS gui RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_filter_${scenario})
endforeach(scenario)

# These need a C compiler when run, for what stands in for a serial port's
# control lines (see test/gui/freedvtest/serial.py).
foreach(scenario rts polarity ptt_input errors settings_ptt_test settings_ptt_test_while_running)
    add_test(NAME gui_serial_ptt_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_serial_ptt.py ${scenario})
    set_tests_properties(gui_serial_ptt_${scenario} PROPERTIES LABELS gui SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_serial_ptt_${scenario})
endforeach(scenario)

# These stand in for CM108 sound interfaces as Linux's hidraw driver presents
# them (see test/gui/freedvtest/cm108.py), so they only run on Linux.
if(LINUX)
foreach(scenario keying gpio moved errors settings settings_ptt_test settings_ptt_test_while_running)
    add_test(NAME gui_cm108_ptt_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_cm108_ptt.py ${scenario})
    set_tests_properties(gui_cm108_ptt_${scenario} PROPERTIES LABELS gui SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_cm108_ptt_${scenario})
endforeach(scenario)
endif(LINUX)

# device_removed and sound_server_restarted run a sound server of their own
# (PipeWire), and are skipped if they can't.
foreach(scenario missing_device low_sample_rate no_devices partly_configured receive_only device_moved receive_only_device_moved
         device_removed sound_server_restarted sound_server_gone_while_starting
         sound_card_gone_while_starting sound_server_gone_while_opening_streams)
    add_test(NAME gui_audio_errors_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_audio_errors.py ${scenario})
    set_tests_properties(gui_audio_errors_${scenario} PROPERTIES LABELS gui RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_audio_errors_${scenario})
endforeach(scenario)

foreach(scenario tuning tuned_away drawing waterfall_colours spectrum_averaging sized_plots translated_layout)
    add_test(NAME gui_plots_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_plots.py ${scenario})
    set_tests_properties(gui_plots_${scenario} PROPERTIES LABELS gui RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_plots_${scenario})
endforeach(scenario)

foreach(scenario meter agc agc_off saved_gain)
    add_test(NAME gui_level_meter_agc_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_level_meter_agc.py ${scenario})
    set_tests_properties(gui_level_meter_agc_${scenario} PROPERTIES LABELS gui RUN_SERIAL TRUE)
endforeach(scenario)

# These use Hamlib's rigctld as the radio, and are skipped without it.
foreach(scenario control frequency_only save_restore_frequency mode_display analog_sideband editing_frequency unreachable serial_ptt ptt_test ptt_test_while_running missing_port receive_after_transmit lost settings_while_running)
    add_test(NAME gui_rig_control_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_rig_control.py ${scenario})
    set_tests_properties(gui_rig_control_${scenario} PROPERTIES LABELS gui SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_rig_control_${scenario})
endforeach(scenario)

# These use a TCI server of the test's own (test/gui/freedvtest/tci.py) as the radio.
foreach(scenario control frequency_only unreachable lost ptt_test ptt_test_while_running ptt_test_refused connection_test connection_test_abandoned connection_test_while_running settings_while_running)
    add_test(NAME gui_tci_${scenario}
             COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_tci.py ${scenario})
    set_tests_properties(gui_tci_${scenario} PROPERTIES LABELS gui SKIP_RETURN_CODE 77)
    freedv_set_test_pass_criteria(gui_tci_${scenario})
endforeach(scenario)

# How FreeDV's test agent answers what it can't carry out (src/test_agent.cpp).
add_test(NAME gui_agent_errors
         COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/test/gui/test_agent.py errors)
set_tests_properties(gui_agent_errors PROPERTIES LABELS gui SKIP_RETURN_CODE 77)
freedv_set_test_pass_criteria(gui_agent_errors)
endif(LINUX OR APPLE)

# Small libraries the GUI tests load into FreeDV (see test/gui/freedvtest),
# put in test/gui. It's FreeDV that the sanitizers are there to check, so these
# aren't built with them.
function(freedv_add_test_shim name)
    add_library(freedvtest_${name} SHARED test/gui/freedvtest/${name}.c)
    set_target_properties(freedvtest_${name} PROPERTIES
        PREFIX ""
        SUFFIX ".so"
        OUTPUT_NAME ${name}
        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test/gui)
    target_compile_options(freedvtest_${name} PRIVATE -fno-sanitize=all)
    target_link_options(freedvtest_${name} PRIVATE -fno-sanitize=all)
    target_link_libraries(freedvtest_${name} PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
endfunction()

if(LINUX OR APPLE)
    freedv_add_test_shim(serial_shim)
endif(LINUX OR APPLE)
if(LINUX)
    freedv_add_test_shim(pulse_shim)
endif(LINUX)

# By default, CTest kills a test that runs past its timeout with SIGKILL, which
# nothing can clean up after: FreeDV, its helpers (sox, parecord, rigctld...)
# and the virtual audio cables would
# be left for the next test. The test scripts clean up on SIGTERM instead
# (test/virtual_audio_common.sh, test/gui/freedvtest), so send that, and allow
# them time to do it before SIGKILL. (CMake 3.27 and later; earlier versions
# ignore these properties. Windows has no such signals.)
if(NOT WIN32)
    get_property(FREEDV_TESTS DIRECTORY PROPERTY TESTS)
    if(FREEDV_TESTS)
        set_tests_properties(${FREEDV_TESTS} PROPERTIES
            TIMEOUT_SIGNAL_NAME SIGTERM
            TIMEOUT_SIGNAL_GRACE_PERIOD 15)
    endif(FREEDV_TESTS)
endif(NOT WIN32)

endif(UNITTEST)
