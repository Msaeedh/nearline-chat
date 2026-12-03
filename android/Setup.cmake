# Include after defining NearlineChat and before Qt finalizes the target.
include_guard(GLOBAL)
if(ANDROID)
    set_target_properties(NearlineChat PROPERTIES
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}"
        QT_ANDROID_PACKAGE_NAME "com.saeed.nearlinechat"
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_TARGET_SDK_VERSION 35
        QT_ANDROID_SDK_BUILD_TOOLS_REVISION "35.0.0"
        QT_QML_ROOT_PATH "${CMAKE_CURRENT_LIST_DIR}/../qml"
    )
    if(PROJECT_VERSION)
        set_property(TARGET NearlineChat PROPERTY QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}")
    endif()
endif()
