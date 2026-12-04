cmake_minimum_required(VERSION 3.21)
project(NearlineChat VERSION 0.5.0 LANGUAGES CXX)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Network Multimedia QuickDialogs2)
qt_standard_project_setup(REQUIRES 6.8)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(nearline-network STATIC src/peerhub.cpp src/peerhub.h
    src/relayclient.cpp src/relayclient.h src/roomhub.cpp src/roomhub.h
    src/deviceprotocol.cpp src/deviceprotocol.h src/privatehost.h)
target_link_libraries(nearline-network PUBLIC Qt6::Core Qt6::Network)
target_include_directories(nearline-network PUBLIC src)
target_compile_features(nearline-network PUBLIC cxx_std_17)

qt_add_executable(NearlineChat MANUAL_FINALIZATION src/main.cpp src/preferences.h src/attachments.cpp src/attachments.h
    src/voiceclient.cpp src/voiceclient.h src/notices.cpp src/notices.h src/invites.cpp src/invites.h
    src/devicehost.cpp src/devicehost.h src/thirdparty/qrcodegen/qrcodegen.cpp)
target_link_libraries(NearlineChat PRIVATE nearline-network Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2
    Qt6::Multimedia Qt6::QuickDialogs2)
set_target_properties(NearlineChat PROPERTIES WIN32_EXECUTABLE ON MACOSX_BUNDLE ON)
if(WIN32)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
    target_link_libraries(NearlineChat PRIVATE Qt6::Widgets)
    enable_language(RC)
    configure_file(packaging/windows/nearline.rc.in nearline.rc @ONLY)
    target_sources(NearlineChat PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/nearline.rc")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/nearline.rc" PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/nearline.ico")
endif()
file(GLOB_RECURSE nearline_qml CONFIGURE_DEPENDS
    RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "qml/*.qml" "qml/*.js" "qml/*.svg" "qml/*.png" "qml/qmldir")
qt_add_resources(NearlineChat nearline_qml PREFIX "/nearline" FILES ${nearline_qml})

if(MSVC)
    target_compile_options(NearlineChat PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
    target_compile_options(nearline-network PRIVATE /utf-8)
endif()

if(ANDROID)
    include(android/Setup.cmake)
endif()
qt_finalize_executable(NearlineChat)

include(CTest)
if(BUILD_TESTING AND NOT ANDROID)
    add_executable(NearlineDeviceProtocolTest tests/deviceprotocol_test.cpp)
    target_link_libraries(NearlineDeviceProtocolTest PRIVATE nearline-network)
    if(MSVC)
        target_compile_options(NearlineDeviceProtocolTest PRIVATE /utf-8)
    endif()
    add_test(NAME nearline-device-protocol COMMAND NearlineDeviceProtocolTest)
    set_tests_properties(nearline-device-protocol PROPERTIES TIMEOUT 65)
    add_executable(NearlineDeviceHostTest tests/devicehost_test.cpp src/devicehost.cpp src/devicehost.h)
    target_link_libraries(NearlineDeviceHostTest PRIVATE nearline-network)
    if(MSVC)
        target_compile_options(NearlineDeviceHostTest PRIVATE /utf-8)
    endif()
    add_test(NAME nearline-device-host-reconnect COMMAND NearlineDeviceHostTest)
    set_tests_properties(nearline-device-host-reconnect PROPERTIES TIMEOUT 65 SKIP_RETURN_CODE 77)
    add_executable(NearlinePeerTest tests/peerhub_test.cpp)
    target_link_libraries(NearlinePeerTest PRIVATE nearline-network)
    if(MSVC)
        target_compile_options(NearlinePeerTest PRIVATE /utf-8)
    endif()
    add_test(NAME nearline-peer-exchange COMMAND NearlinePeerTest)
    add_test(NAME nearline-qml-window COMMAND NearlineChat --smoke)
    set_tests_properties(nearline-qml-window PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 15)
    set_tests_properties(nearline-peer-exchange PROPERTIES TIMEOUT 20)
    add_executable(NearlineInvitesTest tests/invites_test.cpp src/invites.h src/invites.cpp
        src/thirdparty/qrcodegen/qrcodegen.cpp)
    target_include_directories(NearlineInvitesTest PRIVATE src)
    target_link_libraries(NearlineInvitesTest PRIVATE Qt6::Core Qt6::Gui Qt6::Network)
    if(MSVC)
        target_compile_options(NearlineInvitesTest PRIVATE /utf-8)
    endif()
    add_test(NAME nearline-qr-invite COMMAND NearlineInvitesTest)
    find_package(Python3 3.10 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_executable(NearlineRelayTest tests/relayclient_test.cpp)
        target_link_libraries(NearlineRelayTest PRIVATE nearline-network)
        if(MSVC)
            target_compile_options(NearlineRelayTest PRIVATE /utf-8)
        endif()
        add_test(NAME nearline-relay-client COMMAND NearlineRelayTest
            "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/relay/nearline_relay.py")
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/roomhub_test.cpp")
            add_executable(NearlineRoomTest tests/roomhub_test.cpp)
            target_link_libraries(NearlineRoomTest PRIVATE nearline-network)
            if(MSVC)
                target_compile_options(NearlineRoomTest PRIVATE /utf-8)
            endif()
            add_test(NAME nearline-multiple-rooms COMMAND NearlineRoomTest
                "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/relay/nearline_relay.py")
            set_tests_properties(nearline-multiple-rooms PROPERTIES
                TIMEOUT 65 ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        endif()
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/voiceclient_test.cpp")
            add_executable(NearlineVoiceTest tests/voiceclient_test.cpp src/voiceclient.cpp src/voiceclient.h)
            target_link_libraries(NearlineVoiceTest PRIVATE nearline-network Qt6::Gui Qt6::Multimedia)
            if(MSVC)
                target_compile_options(NearlineVoiceTest PRIVATE /utf-8)
            endif()
            add_test(NAME nearline-voice-calls COMMAND NearlineVoiceTest
                "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/relay/nearline_relay.py")
            set_tests_properties(nearline-voice-calls PROPERTIES
                TIMEOUT 65 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PYTHONDONTWRITEBYTECODE=1")
        endif()
        add_test(NAME nearline-relay-server COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/relay/test_relay.py")
        set_tests_properties(nearline-relay-client
            PROPERTIES TIMEOUT 100 ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        set_tests_properties(nearline-relay-server
            PROPERTIES TIMEOUT 60 ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
    endif()

endif()
