# Include after defining NearlineChat and before Qt finalizes the target.
include_guard(GLOBAL)
if(ANDROID)
    set(NEARLINE_ANDROID_OPENSSL_DIR "" CACHE PATH "Android OpenSSL 3 ABI-specific libraries")
    foreach(ssl_lib IN ITEMS libcrypto_3.so libssl_3.so)
        if(NOT EXISTS "${NEARLINE_ANDROID_OPENSSL_DIR}/${ssl_lib}")
            message(FATAL_ERROR "Build Android OpenSSL using packaging/AndroidOpenSsl.sh and set NEARLINE_ANDROID_OPENSSL_DIR")
        endif()
        set_property(TARGET NearlineChat APPEND PROPERTY QT_ANDROID_EXTRA_LIBS
            "${NEARLINE_ANDROID_OPENSSL_DIR}/${ssl_lib}")
    endforeach()
    set_target_properties(NearlineChat PROPERTIES
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}"
        QT_ANDROID_PACKAGE_NAME "com.saeed.nearlinechat"
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_TARGET_SDK_VERSION 35
        QT_ANDROID_SDK_BUILD_TOOLS_REVISION "35.0.0"
        QT_QML_ROOT_PATH "${CMAKE_CURRENT_LIST_DIR}/../qml"
    )
    if(PROJECT_VERSION)
        math(EXPR _nearline_version_code
            "${PROJECT_VERSION_MAJOR} * 1000000 + ${PROJECT_VERSION_MINOR} * 1000 + ${PROJECT_VERSION_PATCH}")
        set_target_properties(NearlineChat PROPERTIES
            QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
            QT_ANDROID_VERSION_CODE "${_nearline_version_code}")
        unset(_nearline_version_code)
    endif()
endif()
