# The connection to a TCI server, shared by TCI rig control and TCI audio
# (in fdv_audio).
add_library(fdv_tci STATIC
    tci/TciProbe.cpp
    tci/TciSession.cpp
    tci/TciStream.cpp
    tci/TciText.cpp
    tci/TciWebSocket.cpp
)

target_include_directories(fdv_tci PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_BINARY_DIR}/..)

# websocketpp (header only) comes with freedv-backend. Its copy in
# src/3rdparty is the one to use (as freedv-backend itself does), so it has to
# come before fdv_util's include folder, which has another.
target_include_directories(fdv_tci BEFORE PRIVATE ${freedv_backend_SOURCE_DIR}/src/3rdparty)

# On Windows, websocketpp pulls in <windows.h> (and with it WinCrypt) before
# TcpConnectionHandler.h includes LibreSSL, whose headers then undefine
# WinCrypt's clashing names with a #warning that -Werror turns into an error.
# Nothing here uses WinCrypt, so that's as wanted.
if(WIN32)
    target_compile_definitions(fdv_tci PRIVATE LIBRESSL_DISABLE_OVERRIDE_WINCRYPT_DEFINES_WARNING)
endif(WIN32)

target_link_libraries(fdv_tci PUBLIC FreeDVBackend::fdv_util)
target_compile_options(fdv_tci PRIVATE ${WARNINGS_AS_ERRORS_FLAGS})

add_library(fdv_rig_control STATIC
    HamlibRigController.cpp
    SerialPortRigController.cpp
    SerialPortInRigController.cpp
    SerialPortOutRigController.cpp
    tci/TciRigController.cpp
    cm108/Cm108PttController.cpp
)

# CM108 PTT: Linux's hidraw driver is used directly; elsewhere, hidapi.
if(CMAKE_SYSTEM_NAME MATCHES "Linux")
    target_sources(fdv_rig_control PRIVATE cm108/HidDevicesLinux.cpp)
else()
    target_sources(fdv_rig_control PRIVATE cm108/HidDevicesHidapi.cpp)
    target_link_libraries(fdv_rig_control PRIVATE hidapi::hidapi)
endif()

target_include_directories(fdv_rig_control PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_BINARY_DIR}/..)

if(HAMLIB_ADD_DEPENDENCY)
add_dependencies(fdv_rig_control hamlib)
endif(HAMLIB_ADD_DEPENDENCY)

if(WIN32)
# Add OmniRig support on Windows
add_subdirectory(omnirig)
target_link_libraries(fdv_rig_control PUBLIC fdv_rig_control_omnirig)
endif(WIN32)

target_link_libraries(fdv_rig_control PUBLIC FreeDVBackend::fdv_util fdv_tci)
target_compile_options(fdv_rig_control PRIVATE ${WARNINGS_AS_ERRORS_FLAGS})

if(UNITTEST)
    # The gate is header-only: no controller, and no hamlib, in it.
    DefineFreeDVUnitTest(rig_control CallbackGateTest fdv_rig_control)

if(HAMLIB_ADD_DEPENDENCY)
    # Hamlib is being built as part of FreeDV.
    DefineFreeDVUnitTest(rig_control HamlibRigControllerTest fdv_rig_control hamlib)
else(HAMLIB_ADD_DEPENDENCY)
    DefineFreeDVUnitTest(rig_control HamlibRigControllerTest fdv_rig_control ${HAMLIB_LIBRARY})
endif(HAMLIB_ADD_DEPENDENCY)
target_include_directories(HamlibRigControllerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_BINARY_DIR}/..)

if(NOT WIN32)
    # Uses a pseudo-terminal in place of a serial port.
    DefineFreeDVUnitTest(rig_control SerialPortRigControllerTest fdv_rig_control)
    target_include_directories(SerialPortRigControllerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_BINARY_DIR}/..)

    # Uses a fake TCI server on the loopback interface.
    DefineFreeDVUnitTest(rig_control TciRigControllerTest fdv_rig_control)
    target_include_directories(TciRigControllerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_BINARY_DIR}/..)
    target_include_directories(TciRigControllerTest BEFORE PRIVATE ${freedv_backend_SOURCE_DIR}/src/3rdparty)

    DefineFreeDVUnitTest(rig_control TciProbeTest fdv_rig_control)
    target_include_directories(TciProbeTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_BINARY_DIR}/..)
    target_include_directories(TciProbeTest BEFORE PRIVATE ${freedv_backend_SOURCE_DIR}/src/3rdparty)

    DefineFreeDVUnitTest(rig_control TciAudioTest fdv_audio fdv_rig_control ${FREEDV_LINK_LIBS})
    FreeDVUnitTestUsesWxWidgets(TciAudioTest)
    target_include_directories(TciAudioTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_BINARY_DIR}/..)
    target_include_directories(TciAudioTest BEFORE PRIVATE ${freedv_backend_SOURCE_DIR}/src/3rdparty)
endif(NOT WIN32)

    # Uses a stand-in for the operating system's HID devices (and, on Linux,
    # a stand-in for /sys/class/hidraw and /dev).
    DefineFreeDVUnitTest(rig_control Cm108PttControllerTest fdv_rig_control)
    target_include_directories(Cm108PttControllerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_BINARY_DIR}/..)
endif(UNITTEST)
