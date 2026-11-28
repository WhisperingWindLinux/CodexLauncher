cmake_minimum_required(VERSION 3.24)
project(CodexProfileManager VERSION 1.0 LANGUAGES CXX)

if(NOT APPLE OR NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    message(FATAL_ERROR "Codex Profile Manager requires macOS.")
endif()

find_package(Qt6 6.11 REQUIRED COMPONENTS Core Widgets)
qt_standard_project_setup()

set(PROFILE_SOURCES
    src/ProfileRegistry.cpp
    src/ProfileStorage.cpp
    src/ProfileManager.cpp
)

function(configure_profile_target target)
    set_target_properties(${target} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED YES
        CXX_EXTENSIONS NO
    )
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    target_include_directories(${target} PRIVATE src)
    target_link_libraries(${target} PRIVATE Qt6::Core)
endfunction()

qt_add_executable(CodexProfileManager MACOSX_BUNDLE
    src/main.cpp src/MainWindow.cpp ${PROFILE_SOURCES}
)
configure_profile_target(CodexProfileManager)
target_link_libraries(CodexProfileManager PRIVATE Qt6::Widgets)
set_target_properties(CodexProfileManager PROPERTIES
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.whisperingwind.codex-profile-manager"
    MACOSX_BUNDLE_BUNDLE_NAME "Codex Profile Manager"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
)
add_custom_command(TARGET CodexProfileManager POST_BUILD
    COMMAND /usr/bin/codesign --force --sign - "$<TARGET_BUNDLE_DIR:CodexProfileManager>"
    VERBATIM
)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 6.11 REQUIRED COMPONENTS Test)
    qt_add_executable(profile_tests tests/ProfileTests.cpp ${PROFILE_SOURCES})
    configure_profile_target(profile_tests)
    target_link_libraries(profile_tests PRIVATE Qt6::Test)
    add_test(NAME profile_tests COMMAND profile_tests)
    set_tests_properties(profile_tests PROPERTIES TIMEOUT 60)
    qt_add_executable(recovery_tests tests/RecoveryTests.cpp ${PROFILE_SOURCES})
    configure_profile_target(recovery_tests)
    target_link_libraries(recovery_tests PRIVATE Qt6::Test)
    add_test(NAME recovery_tests COMMAND recovery_tests)
    set_tests_properties(recovery_tests PROPERTIES TIMEOUT 60)
    qt_add_executable(window_tests tests/WindowTests.cpp src/MainWindow.cpp ${PROFILE_SOURCES})
    configure_profile_target(window_tests)
    target_link_libraries(window_tests PRIVATE Qt6::Test Qt6::Widgets)
    add_test(NAME window_tests COMMAND window_tests)
    set_tests_properties(window_tests PROPERTIES
        TIMEOUT 30
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )
endif()
