# iOS simulator previews are unsigned. Real-device signing is left to the
# project's Apple team rather than hardcoding accounts or credentials here.
enable_language(OBJCXX)
target_sources(NearlineChat PRIVATE "${CMAKE_CURRENT_LIST_DIR}/permissions_ios.mm")
if(CMAKE_GENERATOR STREQUAL "Xcode")
    target_sources(NearlineChat PRIVATE "${CMAKE_CURRENT_LIST_DIR}/Assets.xcassets")
    set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/Assets.xcassets"
        PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(NearlineChat PROPERTIES XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon)
endif()
target_link_libraries(NearlineChat PRIVATE "-framework UIKit")
set(NEARLINE_IOS_BUNDLE_ID "com.saeed.nearlinechat" CACHE STRING "iOS bundle identifier for the selected Apple team")
set(NEARLINE_IOS_TEAM "" CACHE STRING "Optional Apple Development Team ID for device builds")
set_target_properties(NearlineChat PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_GUI_IDENTIFIER "${NEARLINE_IOS_BUNDLE_ID}"
    MACOSX_BUNDLE_BUNDLE_NAME "Nearline Chat"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_LIST_DIR}/Info.plist.in"
    QT_QML_ROOT_PATH "${CMAKE_CURRENT_LIST_DIR}/../qml"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${NEARLINE_IOS_BUNDLE_ID}"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
)
string(TOLOWER "${CMAKE_OSX_SYSROOT}" _nearline_ios_sysroot)
if(NEARLINE_IOS_TEAM AND NOT _nearline_ios_sysroot MATCHES "iphonesimulator")
    set_target_properties(NearlineChat PROPERTIES
        XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${NEARLINE_IOS_TEAM}"
        XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Automatic")
endif()
# Apple grants this capability per developer account. Keep it opt-in and
# never request it for unsigned simulator builds.
option(NEARLINE_IOS_MULTICAST "Enable the managed iOS multicast entitlement for approved teams" OFF)
if(NEARLINE_IOS_MULTICAST)
    if(_nearline_ios_sysroot MATCHES "iphonesimulator")
        message(FATAL_ERROR "The managed multicast entitlement is for a provisioned iOS device, not a simulator.")
    endif()
    set_target_properties(NearlineChat PROPERTIES XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS
        "${CMAKE_CURRENT_LIST_DIR}/NearlineMulticast.entitlements")
endif()
