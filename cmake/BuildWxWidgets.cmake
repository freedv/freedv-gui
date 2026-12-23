set(WXWIDGETS_VERSION "3.4.0")

# Ensure that the wxWidgets library is staticly built.
set(wxBUILD_SHARED OFF CACHE BOOL "Build wx libraries as shared libs" FORCE)
# Precompiled headers roughly halve the time needed to build wxWidgets.
set(wxBUILD_PRECOMP ON CACHE STRING "Use precompiled headers" FORCE)
set(wxBUILD_MONOLITHIC OFF CACHE BOOL "Build a single library" FORCE)

if(USE_WXQT)
    set(wxBUILD_TOOLKIT "qt" CACHE STRING "Toolkit used by wxWidgets" FORCE)
endif(USE_WXQT)

# wxWidgets features to enable/disable.
set(wxUSE_STL OFF CACHE STRING "use C++ STL classes" FORCE)
set(wxUSE_REGEX "builtin" CACHE STRING "enable support for wxRegEx class" FORCE)

if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # Ubuntu's gcc-mingw-w64 13.2.0 package ships a prebuilt libstdc++.a
    # whose explicit instantiation of std::basic_streambuf<char>::seekpos
    # (and friends) uses std::fpos<int>, while the currently-installed
    # mingw-w64 headers (this is what wxWidgets itself compiles against)
    # define std::fpos<_Mbstatet> with _Mbstatet as a struct, not int --
    # a real ABI/version skew between the gcc-mingw-w64 and
    # mingw-w64-x86-64-dev packages, not anything specific to this
    # project. It surfaces as "undefined reference to
    # std::basic_streambuf<char, ...>::seekpos(std::fpos<_Mbstatet>, ...)"
    # when linking, because wxTextCtrlBase/wxComboCtrlTextCtrl/
    # wxPrintPageTextCtrl (see wxUSE_STD_IOSTREAM in <wx/textctrl.h>)
    # inherit from std::streambuf to redirect C++ iostreams through a
    # text control -- a feature FreeDV doesn't use. Disabling it avoids
    # the mismatched vtable reference entirely.
    set(wxUSE_STD_IOSTREAM OFF CACHE BOOL "redirect iostreams through wxTextCtrl" FORCE)
endif()

if (NOT LINUX)
# Clang will not build the built-in zlib on Linux, so use the system one
# instead on that platform.
set(wxUSE_ZLIB "builtin" CACHE STRING "Use built-in zlib" FORCE)
endif (NOT LINUX)

set(wxUSE_EXPAT "builtin" CACHE STRING "Use built-in expat" FORCE)
set(wxUSE_LIBJPEG "builtin" CACHE STRING "use libjpeg (JPEG file format)" FORCE)
set(wxUSE_LIBPNG "builtin" CACHE STRING "use libpng (PNG image format)" FORCE)
set(wxUSE_LIBTIFF "builtin" CACHE STRING "use libtiff (TIFF file format)" FORCE)
set(wxUSE_NANOSVG OFF CACHE STRING "use NanoSVG for rasterizing SVG" FORCE)
set(wxUSE_LIBLZMA OFF CACHE STRING "use liblzma for LZMA compression" FORCE)
set(wxUSE_LIBSDL OFF CACHE STRING "use SDL for audio on Unix" FORCE)
set(wxUSE_LIBMSPACK OFF CACHE STRING "use libmspack (CHM help files loading)" FORCE)
set(wxUSE_LIBICONV OFF CACHE STRING "disable use of libiconv" FORCE)

set(wxUSE_SOCKETS ON CACHE BOOL "Use sockets" FORCE)
set(wxUSE_IPV6 ON CACHE BOOL "Use IPv6 sockets" FORCE)

if(WIN32)
set(wxUSE_GRAPHICS_DIRECT2D ON CACHE BOOL "use Direct2D graphics context" FORCE)
set(wxUSE_WINSOCK2 ON CACHE BOOL "Use WinSock2" FORCE)
endif(WIN32)

include(FetchContent)

# The release tarball already bundles the third-party submodules and downloads
# much faster than a git clone. The patch is applied with patch(1) rather than
# git apply: without a .git directory of its own, git apply would operate on
# the enclosing repository (e.g. when building in freedv-gui/build) and
# silently skip every hunk.
set(WXWIDGETS_URL "https://github.com/wxWidgets/wxWidgets/releases/download/v${WXWIDGETS_VERSION}/wxWidgets-${WXWIDGETS_VERSION}.tar.bz2")
set(WXWIDGETS_SHA256 "e23668b201f7be4379db70006e307414657a1739300c3720f5915947533031f9")

if (CMAKE_VERSION VERSION_GREATER_EQUAL "3.28.0")
    FetchContent_Declare(
        wxWidgets
        URL            ${WXWIDGETS_URL}
        URL_HASH       SHA256=${WXWIDGETS_SHA256}
        PATCH_COMMAND  patch -p1 -i ${CMAKE_SOURCE_DIR}/cmake/wxWidgets-Direct2D-color-font.patch
        EXCLUDE_FROM_ALL
    )

    FetchContent_MakeAvailable(wxWidgets)
else()
    FetchContent_Declare(
        wxWidgets
        URL            ${WXWIDGETS_URL}
        URL_HASH       SHA256=${WXWIDGETS_SHA256}
        PATCH_COMMAND  patch -p1 -i ${CMAKE_SOURCE_DIR}/cmake/wxWidgets-Direct2D-color-font.patch
    )
    FetchContent_GetProperties(wxWidgets)
    if(NOT wxwidgets_POPULATED)
        FetchContent_Populate(wxWidgets)
        add_subdirectory(${wxwidgets_SOURCE_DIR} ${wxwidgets_BINARY_DIR} EXCLUDE_FROM_ALL)
    endif()
endif()

# Override some CXX flags to prevent wxWidgets build failures
if(APPLE)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=gnu++14")
endif(APPLE)

# Get required wxWidgets include paths and build definitions. 
# target_link_libraries() will actually do the linking.
get_target_property(WXBUILD_BUILD_DEFS wx::core COMPILE_DEFINITIONS)
get_target_property(WXBUILD_INCLUDES wx::core INTERFACE_INCLUDE_DIRECTORIES)
list(REMOVE_ITEM WXBUILD_BUILD_DEFS "WXBUILDING")
