add_library(fdv_gui_dialogs STATIC
    begin_recording.cpp
    Cm108DeviceList.cpp
    RigControlChoice.cpp
    dlg_filter.cpp
    dlg_options.cpp
    dlg_setup_wizard.cpp
    freedv_reporter.cpp
    log_entry.cpp
    monitor_volume_adj.cpp
    tci_server_test.cpp
    tot_warning.cpp)

target_include_directories(fdv_gui_dialogs PRIVATE ${CODEC2_INCLUDE_DIRS} ${CMAKE_CURRENT_SOURCE_DIR}/../.. ${CMAKE_CURRENT_BINARY_DIR}/../..)

target_link_libraries(fdv_gui_dialogs PUBLIC FreeDVBackend::samplerate fdv_gui_controls fdv_audio_pipeline_extra)

target_compile_options(fdv_gui_dialogs PRIVATE ${WARNINGS_AS_ERRORS_FLAGS})

if(HAMLIB_ADD_DEPENDENCY)
add_dependencies(fdv_gui_dialogs hamlib)
endif(HAMLIB_ADD_DEPENDENCY)

if(BOOTSTRAP_WXWIDGETS)
    add_dependencies(fdv_gui_dialogs wx::core wx::base wx::aui wx::html wx::net wx::adv wx::propgrid)
    target_compile_definitions(fdv_gui_dialogs PRIVATE ${WXBUILD_BUILD_DEFS})
    target_include_directories(fdv_gui_dialogs PRIVATE ${WXBUILD_INCLUDES})
endif(BOOTSTRAP_WXWIDGETS)
