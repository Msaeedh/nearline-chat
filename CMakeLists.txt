cmake_minimum_required(VERSION 3.21)
project(NearlineChat VERSION 1.7.4 LANGUAGES CXX)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Network Multimedia QuickDialogs2 Sql)
qt_standard_project_setup(REQUIRES 6.8)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Offline QR decoding, pinned and vendored (ISC; see src/thirdparty/quirc/LICENSE).
enable_language(C)
add_library(nearline-quirc STATIC
    src/thirdparty/quirc/quirc.c src/thirdparty/quirc/identify.c
    src/thirdparty/quirc/decode.c src/thirdparty/quirc/version_db.c)
target_compile_features(nearline-quirc PRIVATE c_std_11)
set_target_properties(nearline-quirc PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(nearline-network STATIC src/peerhub.cpp src/peerhub.h
    src/chathistory.cpp src/chathistory.h src/linkedtextjournal.cpp src/linkedtextjournal.h src/accountidentityindex.cpp src/accountidentityindex.h src/accountmembershipevidence.cpp src/accountmembershipevidence.h
    src/linkedattachmentstore.cpp src/linkedattachmentstore.h
    src/accountbackup.cpp src/accountbackup.h
    src/relayclient.cpp src/relayclient.h src/roomhub.cpp src/roomhub.h
    src/deviceprotocol.cpp src/deviceprotocol.h src/privatehost.h
    src/transportsecurity.cpp src/transportsecurity.h
    src/localtransfers.cpp src/localtransfers.h)
target_link_libraries(nearline-network PUBLIC Qt6::Core Qt6::Network Qt6::Gui Qt6::Sql)
target_include_directories(nearline-network PUBLIC src)
target_compile_features(nearline-network PUBLIC cxx_std_17)

if(ANDROID)
    set(NEARLINE_ANDROID_OPENSSL_DIR "" CACHE PATH "Android OpenSSL 3 ABI-specific libraries")
    if(NOT EXISTS "${NEARLINE_ANDROID_OPENSSL_DIR}/include/openssl/evp.h")
        message(FATAL_ERROR "Build Android OpenSSL with headers using packaging/AndroidOpenSsl.sh")
    endif()
    target_include_directories(nearline-network PRIVATE "${NEARLINE_ANDROID_OPENSSL_DIR}/include")
    target_link_libraries(nearline-network PUBLIC "${NEARLINE_ANDROID_OPENSSL_DIR}/libcrypto_3.so")
else()
    find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)
    target_link_libraries(nearline-network PUBLIC OpenSSL::Crypto)
endif()

qt_add_executable(NearlineChat MANUAL_FINALIZATION src/main.cpp src/deviceschedule.cpp src/deviceschedule.h
    src/windowstaskreminders.cpp src/windowstaskreminders.h
    src/linkedschedules.cpp src/linkedschedules.h src/linkedscheduleinbox.cpp src/linkedscheduleoutbox.cpp src/preferences.h src/attachments.cpp src/attachments.h
    src/accountclient.cpp src/accountclient.h
    src/localpairing.cpp src/localpairing.h src/localtasksync.cpp src/localtasksync.h
    src/linkedclipboard.cpp src/linkedclipboard.h
    src/devicesessionwire.cpp src/devicesessionwire.h src/devicecompanion.cpp src/devicecompanion.h src/devicecontrol_windows.cpp src/devicecontrol_windows.h src/taskstore.cpp src/taskstore.h
    src/playbackcapture_windows.cpp src/playbackcapture_windows.h
    src/linkedstoragehost.cpp src/linkedstoragehost.h
    src/voiceclient.cpp src/voiceclient.h src/microphoneaccess.cpp src/microphoneaccess.h src/notices.cpp src/notices.h src/invites.cpp src/invites.h
    src/devicehost.cpp src/devicehost.h src/thirdparty/qrcodegen/qrcodegen.cpp
    src/presenterhost.cpp src/presenterhost.h src/presenterpdf.cpp src/presenterpdf.h src/presentersession.h
    src/presenterlink.cpp src/presenterlink.h src/presenterstaging.cpp src/presenterstaging.h
    src/windowsdriversetup.cpp src/windowsdriversetup.h
    src/systemmicwindows.cpp src/systemmicwindows.h src/systemmicformat.h)
target_link_libraries(NearlineChat PRIVATE nearline-network nearline-quirc Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2
    Qt6::Multimedia Qt6::QuickDialogs2)
target_compile_definitions(NearlineChat PRIVATE NEARLINE_APP_VERSION="${PROJECT_VERSION}")
if(ANDROID)
    target_link_libraries(NearlineChat PRIVATE ${CMAKE_DL_LIBS})
endif()
option(NEARLINE_EXPLORER_EXPERIMENT "Enable the test-only phone storage protocol" OFF)
if((ANDROID OR WIN32) AND NEARLINE_EXPLORER_EXPERIMENT)
    target_compile_definitions(NearlineChat PRIVATE NEARLINE_EXPLORER_EXPERIMENT)
endif()
set_target_properties(NearlineChat PROPERTIES WIN32_EXECUTABLE ON MACOSX_BUNDLE ON)
if(WIN32)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
    target_link_libraries(NearlineChat PRIVATE Qt6::Widgets User32 Gdi32 Wtsapi32 Ole32 Advapi32 Shell32 Uuid Wintrust Cfgmgr32 Dwmapi)
    if(MSVC)
        target_link_libraries(NearlineChat PRIVATE WindowsApp Propsys)
    endif()
    target_sources(NearlineChat PRIVATE src/linkedstorage_windows.cpp src/linkedstorage_windows.h
        src/windowcaption_windows.cpp src/windowcaption_windows.h src/windowcaption.h
        src/windowsvirtualfile.cpp src/windowsvirtualfile.h src/windowsvirtualstream.cpp src/windowsvirtualstream.h)
    enable_language(RC)
    configure_file(packaging/windows/nearline.rc.in nearline.rc @ONLY)
    target_sources(NearlineChat PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/nearline.rc")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/nearline.rc" PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/nearline.ico")
endif()
file(GLOB_RECURSE nearline_qml CONFIGURE_DEPENDS
    RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "qml/*.qml" "qml/*.json" "qml/*.js" "qml/*.svg" "qml/*.png" "qml/qmldir")
qt_add_resources(NearlineChat nearline_qml PREFIX "/nearline" FILES ${nearline_qml})

if(MSVC)
    target_compile_options(NearlineChat PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
    target_compile_options(nearline-network PRIVATE /utf-8)
endif()

if(ANDROID)
    include(android/Setup.cmake)
    # Qt dynamically discovers SQLite; declare the driver explicitly for APK deployment.
    target_link_libraries(NearlineChat PRIVATE Qt6::Sql)
    qt_import_plugins(NearlineChat INCLUDE Qt6::QSQLiteDriverPlugin)
elseif(IOS)
    include(ios/Setup.cmake)
    # The prebuilt FFmpeg archives are not usable in the x86_64 iOS simulator.
    # Apple-native media supports the camera and audio APIs used by Nearline.
    qt_import_plugins(NearlineChat INCLUDE Qt6::QDarwinMediaPlugin EXCLUDE Qt6::QFFmpegMediaPlugin)
endif()
if(IOS)
    enable_language(OBJCXX)
    target_sources(NearlineChat PRIVATE src/invite_share_ios.mm)
    set_source_files_properties(src/invite_share_ios.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(NearlineChat PRIVATE "-framework UIKit")
endif()
qt_finalize_executable(NearlineChat)

include(CTest)
if(BUILD_TESTING AND NOT ANDROID AND NOT IOS)
    add_executable(NearlineWindowCaptionTest tests/windowcaption_test.cpp)
    target_include_directories(NearlineWindowCaptionTest PRIVATE src)
    target_link_libraries(NearlineWindowCaptionTest PRIVATE Qt6::Gui)
    add_test(NAME nearline-window-caption-palette COMMAND NearlineWindowCaptionTest)

    add_executable(NearlineExplorerStorageProtocolTest tests/explorerstorageprotocol_test.cpp)
    target_include_directories(NearlineExplorerStorageProtocolTest PRIVATE src)
    target_link_libraries(NearlineExplorerStorageProtocolTest PRIVATE Qt6::Core)
    if(MSVC)
        target_compile_options(NearlineExplorerStorageProtocolTest PRIVATE /utf-8)
    endif()
    add_test(NAME nearline-explorer-storage-protocol COMMAND NearlineExplorerStorageProtocolTest)
    add_executable(NearlineDriverSetupTest tests/windowsdriversetup_test.cpp src/windowsdriversetup.cpp src/windowsdriversetup.h)
    target_include_directories(NearlineDriverSetupTest PRIVATE src)
    target_link_libraries(NearlineDriverSetupTest PRIVATE Qt6::Core Qt6::Network)
    if(WIN32)
        target_link_libraries(NearlineDriverSetupTest PRIVATE Shell32 Wintrust)
    endif()
    add_test(NAME nearline-driver-setup-gates COMMAND NearlineDriverSetupTest)
    add_executable(NearlinePresenterSessionTest tests/presentersession_test.cpp)
    target_include_directories(NearlinePresenterSessionTest PRIVATE src)
    add_test(NAME nearline-presenter-session COMMAND NearlinePresenterSessionTest)
    add_executable(NearlinePresenterStagingTest tests/presenter_staging_test.cpp src/presenterstaging.cpp)
    target_include_directories(NearlinePresenterStagingTest PRIVATE src)
    target_link_libraries(NearlinePresenterStagingTest PRIVATE Qt6::Core)
    add_test(NAME nearline-presenter-staging COMMAND NearlinePresenterStagingTest)
    add_executable(NearlinePresenterPhoneUiTest tests/presenter_phone_ui_test.cpp)
    target_link_libraries(NearlinePresenterPhoneUiTest PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::QuickDialogs2)
    qt_add_resources(NearlinePresenterPhoneUiTest nearline_presenter_phone_test_qml PREFIX "/nearline" FILES
        tests/PresenterPhoneFixture.qml qml/PresenterPhone.qml qml/NLButton.qml qml/NLComboBox.qml)
    add_test(NAME nearline-qml-presenter-phone COMMAND NearlinePresenterPhoneUiTest)
    set_tests_properties(nearline-qml-presenter-phone PROPERTIES TIMEOUT 20
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
    if(WIN32 AND MSVC)
        add_executable(NearlinePresenterPdfWindowsTest tests/presenterpdf_windows_test.cpp src/presenterpdf.cpp)
        target_include_directories(NearlinePresenterPdfWindowsTest PRIVATE src)
        target_link_libraries(NearlinePresenterPdfWindowsTest PRIVATE Qt6::Gui WindowsApp)
        add_test(NAME nearline-presenter-pdf-windows COMMAND NearlinePresenterPdfWindowsTest)
        set_tests_properties(nearline-presenter-pdf-windows PROPERTIES TIMEOUT 20)
    endif()

    add_executable(NearlineAndroidControlUiTest tests/android_control_qml_test.cpp)
    target_link_libraries(NearlineAndroidControlUiTest PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::QuickDialogs2)
    qt_add_resources(NearlineAndroidControlUiTest nearline_android_control_test_qml PREFIX "/nearline" FILES
        tests/AndroidControlFixture.qml qml/DeviceConnections.qml qml/ImportantToast.qml qml/DriverSetupPanel.qml qml/LinkedStorageBrowser.qml qml/FileDropTarget.qml qml/NearbyPairing.qml
        qml/PhoneTouchpad.qml qml/TouchpadGesture.qml qml/NLButton.qml qml/NLComboBox.qml qml/PresenterHost.qml qml/PresenterPhone.qml qml/wallpapers/dark.png)
    add_test(NAME nearline-qml-android-control COMMAND NearlineAndroidControlUiTest)
    set_tests_properties(nearline-qml-android-control PROPERTIES TIMEOUT 30
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

    add_executable(NearlineTaskEditorUiTest tests/private_task_editor_test.cpp)
    target_link_libraries(NearlineTaskEditorUiTest PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2)
    qt_add_resources(NearlineTaskEditorUiTest nearline_task_editor_test_qml PREFIX "/nearline" FILES
        tests/PrivateTaskEditorFixture.qml qml/PrivateTasks.qml qml/NLButton.qml qml/NLComboBox.qml)
    add_test(NAME nearline-qml-private-task-editor COMMAND NearlineTaskEditorUiTest)
    set_tests_properties(nearline-qml-private-task-editor PROPERTIES TIMEOUT 20
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

    add_executable(NearlineLinkedFolderCompareTest tests/linkedfoldercompare_test.cpp)
    target_include_directories(NearlineLinkedFolderCompareTest PRIVATE src)
    target_link_libraries(NearlineLinkedFolderCompareTest PRIVATE Qt6::Core)
    add_test(NAME nearline-linked-folder-compare COMMAND NearlineLinkedFolderCompareTest)

    add_executable(NearlineLinkedStorageBrowserQmlTest tests/linkedstoragebrowser_qml_test.cpp)
    target_link_libraries(NearlineLinkedStorageBrowserQmlTest PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::QuickDialogs2)
    qt_add_resources(NearlineLinkedStorageBrowserQmlTest nearline_linked_storage_browser_qml PREFIX "/nearline" FILES
        tests/LinkedStorageBrowserFixture.qml qml/LinkedStorageBrowser.qml qml/FileDropTarget.qml qml/NLButton.qml qml/NLComboBox.qml)
    add_test(NAME nearline-qml-linked-storage-browser COMMAND NearlineLinkedStorageBrowserQmlTest)
    set_tests_properties(nearline-qml-linked-storage-browser PROPERTIES TIMEOUT 20
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

    if(WIN32)
        add_executable(NearlineWindowsLinkedStorageTest tests/linkedstorage_windows_test.cpp
            src/linkedstorage_windows.cpp src/linkedstoragehost.cpp)
        target_include_directories(NearlineWindowsLinkedStorageTest PRIVATE src)
        target_link_libraries(NearlineWindowsLinkedStorageTest PRIVATE Qt6::Core Ole32 Advapi32)
        if(MSVC)
            target_compile_options(NearlineWindowsLinkedStorageTest PRIVATE /utf-8)
        endif()
        add_test(NAME nearline-windows-linked-storage COMMAND NearlineWindowsLinkedStorageTest)
        set_tests_properties(nearline-windows-linked-storage PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77)
    endif()

    add_executable(NearlinePhoneTouchpadTest tests/phone_touchpad_test.cpp)
    target_link_libraries(NearlinePhoneTouchpadTest PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2)
    qt_add_resources(NearlinePhoneTouchpadTest nearline_phone_touchpad_test_qml PREFIX "/nearline" FILES
        tests/PhoneTouchpadFixture.qml qml/PhoneTouchpad.qml qml/TouchpadGesture.qml qml/NLButton.qml)
    add_test(NAME nearline-qml-phone-touchpad COMMAND NearlinePhoneTouchpadTest)
    set_tests_properties(nearline-qml-phone-touchpad PROPERTIES TIMEOUT 20
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
    add_executable(NearlineDeviceListenerTest tests/device_listener_test.cpp
        src/devicecompanion.cpp src/localpairing.cpp src/devicesessionwire.cpp
        src/devicecontrol_windows.cpp src/playbackcapture_windows.cpp
        src/linkedstoragehost.cpp src/systemmicwindows.cpp)
    target_link_libraries(NearlineDeviceListenerTest PRIVATE nearline-network Qt6::Multimedia)
    if(WIN32)
        target_sources(NearlineDeviceListenerTest PRIVATE src/linkedstorage_windows.cpp
            src/windowsvirtualfile.cpp src/windowsvirtualstream.cpp)
        target_link_libraries(NearlineDeviceListenerTest PRIVATE User32 Gdi32 Wtsapi32 Ole32 Advapi32 Shell32 Uuid Cfgmgr32)
    endif()
    if(MSVC)
        target_compile_options(NearlineDeviceListenerTest PRIVATE /utf-8)
        target_link_libraries(NearlineDeviceListenerTest PRIVATE Propsys)
    endif()
    add_test(NAME nearline-idle-device-listener COMMAND NearlineDeviceListenerTest)
    set_tests_properties(nearline-idle-device-listener PROPERTIES TIMEOUT 20
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(NearlineDiagnosticsTest tests/diagnostics_test.cpp)
    target_include_directories(NearlineDiagnosticsTest PRIVATE src)
    target_link_libraries(NearlineDiagnosticsTest PRIVATE Qt6::Core Qt6::Network)
    add_test(NAME nearline-diagnostic-codes COMMAND NearlineDiagnosticsTest)
    add_executable(NearlineDeviceSessionPolicyTest release-dev/device_session_policy_test.cpp)
    add_test(NAME nearline-device-session-policy COMMAND NearlineDeviceSessionPolicyTest)
    add_executable(NearlineAccountIdentityIndexTest tests/accountidentityindex_test.cpp src/accountidentityindex.cpp)
    target_include_directories(NearlineAccountIdentityIndexTest PRIVATE src)
    target_link_libraries(NearlineAccountIdentityIndexTest PRIVATE Qt6::Core Qt6::Sql)
    add_test(NAME nearline-account-identity-index COMMAND NearlineAccountIdentityIndexTest)
    add_executable(NearlineLinkedTextJournalTest tests/linkedtextjournal_test.cpp src/linkedtextjournal.cpp)
    target_include_directories(NearlineLinkedTextJournalTest PRIVATE src)
    target_link_libraries(NearlineLinkedTextJournalTest PRIVATE Qt6::Core Qt6::Sql)
    add_test(NAME nearline-linked-text-journal COMMAND NearlineLinkedTextJournalTest)
    add_executable(NearlineLinkedAttachmentStoreTest tests/linkedattachmentstore_test.cpp src/linkedattachmentstore.cpp)
    target_include_directories(NearlineLinkedAttachmentStoreTest PRIVATE src)
    target_link_libraries(NearlineLinkedAttachmentStoreTest PRIVATE Qt6::Core)
    add_test(NAME nearline-linked-attachment-store COMMAND NearlineLinkedAttachmentStoreTest)
    add_executable(NearlineSystemMicFormatTest tests/systemmicformat_test.cpp)
    target_include_directories(NearlineSystemMicFormatTest PRIVATE src)
    target_link_libraries(NearlineSystemMicFormatTest PRIVATE Qt6::Core)
    add_test(NAME nearline-system-mic-format COMMAND NearlineSystemMicFormatTest)
    add_executable(NearlinePlaybackJitterTest tests/playbackjitter_test.cpp)
    target_include_directories(NearlinePlaybackJitterTest PRIVATE src)
    target_link_libraries(NearlinePlaybackJitterTest PRIVATE Qt6::Core)
    add_test(NAME nearline-playback-jitter COMMAND NearlinePlaybackJitterTest)
    add_executable(NearlineTrustedDeviceAccessTest tests/trusteddeviceaccess_test.cpp)
    target_link_libraries(NearlineTrustedDeviceAccessTest PRIVATE Qt6::Core)
    add_test(NAME nearline-trusted-device-access COMMAND NearlineTrustedDeviceAccessTest)
    if(WIN32)
        add_executable(NearlineWindowsDeviceGuardTest
            release-dev/devicecontrol_windows_guard_test.cpp src/devicecontrol_windows.cpp)
        target_link_libraries(NearlineWindowsDeviceGuardTest PRIVATE Qt6::Core Qt6::Gui User32 Gdi32 Wtsapi32 Advapi32)
        add_test(NAME nearline-windows-device-guard COMMAND NearlineWindowsDeviceGuardTest)
        add_executable(NearlineWindowsVirtualFileTest
            tests/windowsvirtualfile_test.cpp src/windowsvirtualfile.cpp src/windowsvirtualstream.cpp)
        target_include_directories(NearlineWindowsVirtualFileTest PRIVATE src)
        target_link_libraries(NearlineWindowsVirtualFileTest PRIVATE Ole32 Shell32 Shlwapi User32 Uuid)
        add_test(NAME nearline-windows-virtual-file COMMAND NearlineWindowsVirtualFileTest)
    endif()
    add_executable(NearlineDeviceScheduleTest tests/deviceschedule_test.cpp src/deviceschedule.cpp src/deviceschedule.h)
    target_include_directories(NearlineDeviceScheduleTest PRIVATE src)
    target_link_libraries(NearlineDeviceScheduleTest PRIVATE Qt6::Core)
    add_test(NAME nearline-device-schedule COMMAND NearlineDeviceScheduleTest)
    add_executable(NearlineLinkedScheduleInboxTest tests/linkedscheduleinbox_test.cpp src/linkedscheduleinbox.cpp)
    target_include_directories(NearlineLinkedScheduleInboxTest PRIVATE src)
    target_link_libraries(NearlineLinkedScheduleInboxTest PRIVATE Qt6::Core)
    add_test(NAME nearline-linked-schedule-inbox COMMAND NearlineLinkedScheduleInboxTest)
    add_executable(NearlineLinkedScheduleOutboxTest tests/linkedscheduleoutbox_test.cpp
        src/linkedscheduleoutbox.cpp src/linkedscheduleinbox.cpp)
    target_include_directories(NearlineLinkedScheduleOutboxTest PRIVATE src)
    target_link_libraries(NearlineLinkedScheduleOutboxTest PRIVATE Qt6::Core)
    add_test(NAME nearline-linked-schedule-outbox COMMAND NearlineLinkedScheduleOutboxTest)
    add_executable(NearlineLocalTaskStoreTest tests/taskstore_nearby_test.cpp src/taskstore.cpp src/taskstore.h)
    target_include_directories(NearlineLocalTaskStoreTest PRIVATE src)
    target_link_libraries(NearlineLocalTaskStoreTest PRIVATE Qt6::Core Qt6::Network)
    if(MSVC)
        target_compile_options(NearlineLocalTaskStoreTest PRIVATE /utf-8)
    endif()
    add_test(NAME nearline-local-task-store COMMAND NearlineLocalTaskStoreTest)
    add_executable(NearlineTaskMergeTest tests/taskmerge_test.cpp)
    target_include_directories(NearlineTaskMergeTest PRIVATE src)
    add_test(NAME nearline-task-merge COMMAND NearlineTaskMergeTest)
    add_executable(NearlineIncomingShareCacheTest tests/incomingsharecache_test.cpp)
    target_include_directories(NearlineIncomingShareCacheTest PRIVATE src)
    target_link_libraries(NearlineIncomingShareCacheTest PRIVATE Qt6::Core)
    add_test(NAME nearline-android-share-cache-layout COMMAND NearlineIncomingShareCacheTest)
    add_executable(NearlineAccountBackupTest tests/accountbackup_test.cpp)
    target_link_libraries(NearlineAccountBackupTest PRIVATE nearline-network)
    if(MSVC)
        target_compile_options(NearlineAccountBackupTest PRIVATE /utf-8)
    endif()
    add_test(NAME nearline-account-backup COMMAND NearlineAccountBackupTest)
    set_tests_properties(nearline-account-backup PROPERTIES TIMEOUT 35)
    add_executable(NearlineLocalTransfersTest tests/localtransfers_test.cpp)
    target_link_libraries(NearlineLocalTransfersTest PRIVATE nearline-network)
    add_test(NAME nearline-local-transfers COMMAND NearlineLocalTransfersTest)

    add_executable(NearlineDeliveryPreferenceTest tests/deliverypreference_test.cpp src/notices.cpp src/notices.h)
    target_include_directories(NearlineDeliveryPreferenceTest PRIVATE src)
    target_link_libraries(NearlineDeliveryPreferenceTest PRIVATE Qt6::Gui)
    if(MSVC)
        target_compile_options(NearlineDeliveryPreferenceTest PRIVATE /utf-8)
    endif()
    add_test(NAME nearline-background-delivery-preference COMMAND NearlineDeliveryPreferenceTest)
    set_tests_properties(nearline-local-transfers PROPERTIES TIMEOUT 45)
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
    set_tests_properties(nearline-device-host-reconnect PROPERTIES TIMEOUT 65 SKIP_RETURN_CODE 77 RESOURCE_LOCK nearline-device-host-port)
    add_executable(NearlineChatHistoryTest tests/chathistory_test.cpp)
    target_link_libraries(NearlineChatHistoryTest PRIVATE nearline-network)
    add_test(NAME nearline-chat-history COMMAND NearlineChatHistoryTest)
    set_tests_properties(nearline-chat-history PROPERTIES TIMEOUT 20)
    add_executable(NearlinePeerTest tests/peerhub_test.cpp)
    target_link_libraries(NearlinePeerTest PRIVATE nearline-network)
    if(MSVC)
        target_compile_options(NearlinePeerTest PRIVATE /utf-8)
    endif()
    add_test(NAME nearline-peer-exchange COMMAND NearlinePeerTest)
    add_test(NAME nearline-nearby-pairing COMMAND NearlinePeerTest --nearby-pairing)
    add_test(NAME nearline-nearby-temporary-profile COMMAND NearlinePeerTest --temporary-profile)
    add_test(NAME nearline-nearby-linked-profile-contact COMMAND NearlinePeerTest --linked-profile-contact)
    set_tests_properties(nearline-nearby-linked-profile-contact PROPERTIES TIMEOUT 30)
    set_tests_properties(nearline-nearby-temporary-profile PROPERTIES TIMEOUT 20)
    add_test(NAME nearline-peer-one-way-discovery COMMAND NearlinePeerTest --one-way-beacon)
    add_test(NAME nearline-peer-resume-no-discovery COMMAND NearlinePeerTest --resume-no-discovery)
    add_test(NAME nearline-qml-quit-session COMMAND NearlineChat --smoke --quit-preview)
    set_tests_properties(nearline-qml-quit-session PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 15)
    add_test(NAME nearline-qml-window COMMAND NearlineChat --smoke)
    add_test(NAME nearline-qml-linked-schedule COMMAND NearlineChat --smoke --linked-schedule-preview)
    set_tests_properties(nearline-qml-linked-schedule PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 20)
    add_test(NAME nearline-qml-device-schedule COMMAND NearlineChat --smoke --device-schedule-preview)
    set_tests_properties(nearline-qml-device-schedule PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 15)
    add_test(NAME nearline-qml-linked-account COMMAND NearlineChat --smoke --account-ui-preview)
    set_tests_properties(nearline-qml-linked-account PROPERTIES TIMEOUT 15
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(NearlineQuickSaveTest tests/quicksave_test.cpp src/attachments.cpp src/attachments.h
            src/microphoneaccess.cpp src/microphoneaccess.h)
        target_link_libraries(NearlineQuickSaveTest PRIVATE Qt6::Gui Qt6::Multimedia)
        add_test(NAME nearline-quick-save COMMAND NearlineQuickSaveTest)
        set_tests_properties(nearline-quick-save PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
    endif()
    add_test(NAME nearline-qml-save-as COMMAND NearlineChat --smoke --save-as-preview)
    set_tests_properties(nearline-qml-save-as PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 15)
    add_test(NAME nearline-qml-chat-layout COMMAND NearlineChat --smoke --chat-layout-preview)
    add_test(NAME nearline-qml-chat-move COMMAND NearlineChat --smoke --chat-move-preview)
    add_test(NAME nearline-sql-storage-probe COMMAND NearlineChat --smoke --sql-storage-preview)
    set_tests_properties(nearline-sql-storage-probe PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 20)
    set_tests_properties(nearline-qml-chat-move PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 20)
    add_test(NAME nearline-qml-appearance COMMAND NearlineChat --smoke --appearance-preview)
    set_tests_properties(nearline-qml-chat-layout nearline-qml-appearance PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 20)
    add_executable(NearlineAccountConversationPaneTest tests/accountconversationpane_test.cpp)
    target_link_libraries(NearlineAccountConversationPaneTest PRIVATE Qt6::Core Qt6::Gui Qt6::Quick Qt6::QuickControls2)
    qt_add_resources(NearlineAccountConversationPaneTest nearline_account_conversation_pane_test_qml PREFIX "/nearline" FILES qml/AccountConversationPane.qml qml/NLButton.qml qml/ExpandableMessageText.qml qml/ChatIconButton.qml qml/ConversationPin.qml qml/NLConversationMenu.qml qml/NLConversationMenuItem.qml qml/ConversationBrowser.qml qml/ReplyQuote.qml)
    add_test(NAME nearline-qml-account-conversation-pane COMMAND NearlineAccountConversationPaneTest)
    set_tests_properties(nearline-qml-account-conversation-pane PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(NearlineReactionPickerTest tests/reactionpicker_test.cpp)
    target_link_libraries(NearlineReactionPickerTest PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2)
    if(MSVC)
        target_compile_options(NearlineReactionPickerTest PRIVATE /utf-8)
    endif()
    qt_add_resources(NearlineReactionPickerTest nearline_reaction_test_qml PREFIX "/nearline" FILES
        tests/ReactionPickerFixture.qml qml/ExpandableMessageText.qml qml/ConversationBrowser.qml qml/MessageInteractions.qml qml/MessageMenuTrigger.qml qml/MessageSelectionBar.qml qml/ReactionPicker.qml qml/VoiceNoteControls.qml qml/NLButton.qml qml/ChatIconButton.qml
        qml/IncomingShare.qml qml/NLComboBox.qml qml/AttachmentReviewRow.qml)
    add_test(NAME nearline-qml-reaction-picker COMMAND NearlineReactionPickerTest)
    set_tests_properties(nearline-qml-reaction-picker PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 15)
    add_executable(NearlineChatScrollTest tests/chathistoryscroll_test.cpp)
    target_link_libraries(NearlineChatScrollTest PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2)
    if(MSVC)
        target_compile_options(NearlineChatScrollTest PRIVATE /utf-8)
    endif()
    qt_add_resources(NearlineChatScrollTest nearline_chat_scroll_test_qml PREFIX "/nearline" FILES
        tests/ChatHistoryScrollFixture.qml qml/ExpandableMessageText.qml qml/UnreadDivider.qml qml/ChatReadTracker.qml qml/ChatHistoryScroll.qml qml/ChatAutoscroll.qml qml/NLButton.qml qml/ChatIconButton.qml)
    add_test(NAME nearline-qml-chat-scroll COMMAND NearlineChatScrollTest)
    set_tests_properties(nearline-qml-chat-scroll PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 15)
    add_test(NAME nearline-qml-file-drop COMMAND NearlineChat --smoke --file-drop-preview)
    set_tests_properties(nearline-qml-file-drop PROPERTIES TIMEOUT 28
        RESOURCE_LOCK nearline-device-host-port
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
    add_test(NAME nearline-qml-invite-layout COMMAND NearlineChat --smoke --invite-preview)
    set_tests_properties(nearline-qml-invite-layout PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 15)
    add_test(NAME nearline-qml-room-workspace COMMAND NearlineChat --smoke --room-preview)
    add_test(NAME nearline-qml-desktop-room-workspace COMMAND NearlineChat --smoke --desktop-room-preview)
    add_test(NAME nearline-qml-persian-room-workspace COMMAND NearlineChat --smoke --desktop-room-preview --persian-room-preview)
    add_test(NAME nearline-qml-shared-area-selection COMMAND NearlineChat --smoke --shared-files-preview)
    set_tests_properties(nearline-qml-shared-area-selection PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 20)
    set_tests_properties(nearline-qml-room-workspace nearline-qml-desktop-room-workspace nearline-qml-persian-room-workspace PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 20
        RESOURCE_LOCK nearline-device-host-port)
    set_tests_properties(nearline-qml-window PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 15)
    set_tests_properties(nearline-peer-exchange nearline-peer-one-way-discovery nearline-peer-resume-no-discovery PROPERTIES TIMEOUT 40)
    add_executable(NearlineInvitesTest tests/invites_test.cpp src/invites.h src/invites.cpp
        src/thirdparty/qrcodegen/qrcodegen.cpp)
    target_include_directories(NearlineInvitesTest PRIVATE src)
    target_link_libraries(NearlineInvitesTest PRIVATE nearline-network nearline-quirc Qt6::Core Qt6::Gui Qt6::Network Qt6::Multimedia)
    if(MSVC)
        target_compile_options(NearlineInvitesTest PRIVATE /utf-8)
    endif()
    add_test(NAME nearline-qr-invite COMMAND NearlineInvitesTest)
    set_tests_properties(nearline-qr-invite PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
    find_package(Python3 3.10 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            add_executable(NearlineLocalPairingSmoke tests/localpairing_smoke.cpp
                src/localpairing.cpp src/localpairing.h src/localtasksync.cpp src/localtasksync.h
                src/linkedclipboard.cpp src/linkedclipboard.h
                src/devicesessionwire.cpp src/devicesessionwire.h src/linkedscheduleinbox.cpp src/linkedscheduleinbox.h
                src/taskstore.cpp src/taskstore.h src/accountclient.cpp src/accountclient.h
                src/presenterlink.cpp src/presenterlink.h src/presenterhost.h
                src/presenterstaging.cpp src/presenterstaging.h tests/presenter_link_host_fixture.cpp)
            target_compile_definitions(NearlineLocalPairingSmoke PRIVATE NEARLINE_PRESENTER_LINK_FIXTURE)
            target_compile_definitions(NearlineLocalPairingSmoke PRIVATE NEARLINE_PAIRING_LOOPBACK_FIXTURE)
            target_link_libraries(NearlineLocalPairingSmoke PRIVATE nearline-network Qt6::Gui)
            target_compile_definitions(NearlineLocalPairingSmoke PRIVATE NEARLINE_PAIRING_SMOKE)
            add_test(NAME nearline-linked-attachment-two-process COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --attachments-only)
            set_tests_properties(nearline-linked-attachment-two-process PROPERTIES TIMEOUT 120)
            add_test(NAME nearline-linked-attachment-auto COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --attachments-auto)
            set_tests_properties(nearline-linked-attachment-auto PROPERTIES TIMEOUT 150)
            add_test(NAME nearline-unified-real-chat-ui COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/unified_real_chat_ui.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" "$<TARGET_FILE:NearlineChat>")
            set_tests_properties(nearline-unified-real-chat-ui PROPERTIES TIMEOUT 65 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PYTHONDONTWRITEBYTECODE=1")
            add_test(NAME nearline-unified-real-long-ui COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/unified_real_chat_ui.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" "$<TARGET_FILE:NearlineChat>" --long)
            set_tests_properties(nearline-unified-real-long-ui PROPERTIES TIMEOUT 65 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PYTHONDONTWRITEBYTECODE=1")
            add_test(NAME nearline-unified-real-pin-ui COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/unified_real_chat_ui.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" "$<TARGET_FILE:NearlineChat>" --pins)
            set_tests_properties(nearline-unified-real-pin-ui PROPERTIES TIMEOUT 65 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PYTHONDONTWRITEBYTECODE=1")

            add_test(NAME nearline-linked-attachment-auto-v8 COMMAND "${CMAKE_COMMAND}" -E env ARCHIVE_REACTION_CAP=1 "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --attachments-auto)
            set_tests_properties(nearline-linked-attachment-auto-v8 PROPERTIES TIMEOUT 150)
            add_test(NAME nearline-linked-attachment-auto-v10 COMMAND "${CMAKE_COMMAND}" -E env ARCHIVE_PIN_CAP=1 "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --attachments-auto)
            set_tests_properties(nearline-linked-attachment-auto-v10 PROPERTIES TIMEOUT 150)
            add_test(NAME nearline-linked-attachment-auto-v16 COMMAND "${CMAKE_COMMAND}" -E env ARCHIVE_REPLY_CAP=1 "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --attachments-auto)
            set_tests_properties(nearline-linked-attachment-auto-v16 PROPERTIES TIMEOUT 150)
            add_test(NAME nearline-linked-member-evidence COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --member-evidence)
            set_tests_properties(nearline-linked-member-evidence PROPERTIES TIMEOUT 250)
            add_test(NAME nearline-linked-capture-coalescing COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --capture-coalescing)
            set_tests_properties(nearline-linked-capture-coalescing PROPERTIES TIMEOUT 40)
            add_test(NAME nearline-linked-replies COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --replies)
            set_tests_properties(nearline-linked-replies PROPERTIES TIMEOUT 250)
            add_test(NAME nearline-linked-mutations COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --mutations)
            set_tests_properties(nearline-linked-mutations PROPERTIES TIMEOUT 250)
            add_test(NAME nearline-linked-long-text COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --long-text)
            set_tests_properties(nearline-linked-long-text PROPERTIES TIMEOUT 150)
            add_test(NAME nearline-linked-attachment-auto-v12 COMMAND "${CMAKE_COMMAND}" -E env ARCHIVE_LONG_CAP=1 "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --attachments-auto)
            set_tests_properties(nearline-linked-attachment-auto-v12 PROPERTIES TIMEOUT 150)
            add_test(NAME nearline-linked-pins COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --pins)
            set_tests_properties(nearline-linked-pins PROPERTIES TIMEOUT 150)
            add_test(NAME nearline-linked-reactions COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>" --reactions)
            set_tests_properties(nearline-linked-reactions PROPERTIES TIMEOUT 150)
            add_test(NAME nearline-local-pairing-two-process COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/localpairing_smoke.py" "$<TARGET_FILE:NearlineLocalPairingSmoke>")
            set_tests_properties(nearline-local-pairing-two-process PROPERTIES TIMEOUT 110)
        endif()
        add_test(NAME nearline-account-service COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/relay/test_account_service.py")
        set_tests_properties(nearline-account-service PROPERTIES TIMEOUT 65 ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        find_program(NEARLINE_OPENSSL_COMMAND openssl)
        if(NEARLINE_OPENSSL_COMMAND)
            add_executable(NearlineAccountClientTest tests/accountclient_test.cpp src/accountclient.cpp src/accountclient.h src/taskstore.cpp src/taskstore.h)
            target_include_directories(NearlineAccountClientTest PRIVATE src)
            target_link_libraries(NearlineAccountClientTest PRIVATE nearline-network)
            if(MSVC)
                target_compile_options(NearlineAccountClientTest PRIVATE /utf-8)
            endif()
            add_test(NAME nearline-account-client-over-https COMMAND NearlineAccountClientTest
                "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/account_tls_fixture.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/relay/account_service.py" "${NEARLINE_OPENSSL_COMMAND}")
            set_tests_properties(nearline-account-client-over-https PROPERTIES TIMEOUT 90 ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        endif()
        add_test(NAME nearline-desktop-activation COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/desktop_activation_test.py" "$<TARGET_FILE:NearlineChat>")
        set_tests_properties(nearline-desktop-activation PROPERTIES TIMEOUT 55 SKIP_RETURN_CODE 77)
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
            add_executable(NearlineVoiceTest tests/voiceclient_test.cpp src/voiceclient.cpp src/voiceclient.h
                src/attachments.cpp src/attachments.h src/microphoneaccess.h)
            target_link_libraries(NearlineVoiceTest PRIVATE nearline-network Qt6::Gui Qt6::Multimedia)
            if(WIN32)
                target_link_libraries(NearlineVoiceTest PRIVATE Shell32 User32)
            endif()
            if(MSVC)
                target_compile_options(NearlineVoiceTest PRIVATE /utf-8)
            endif()
            add_test(NAME nearline-voice-calls COMMAND NearlineVoiceTest
                "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/relay/nearline_relay.py")
            add_test(NAME nearline-video-calls COMMAND NearlineVoiceTest
                "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/relay/nearline_relay.py" --video-tls)
            set_tests_properties(nearline-video-calls PROPERTIES TIMEOUT 65 SKIP_RETURN_CODE 77
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PYTHONDONTWRITEBYTECODE=1")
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

# This exercises only the capture-default lease policy; it does not install a
# virtual endpoint or call Windows audio APIs.
if(BUILD_TESTING AND NOT ANDROID AND NOT IOS)
    add_executable(NearlineTemporaryMicDefaultTest tests/temp_mic_default_test.cpp)
    target_include_directories(NearlineTemporaryMicDefaultTest PRIVATE src)
    add_test(NAME nearline-temporary-mic-default COMMAND NearlineTemporaryMicDefaultTest)
endif()
