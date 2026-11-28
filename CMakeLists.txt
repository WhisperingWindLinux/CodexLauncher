cmake_minimum_required(VERSION 3.24)
project(CodexLauncher LANGUAGES CXX)

if(NOT APPLE OR NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    message(FATAL_ERROR "The Codex launch probe requires macOS.")
endif()
enable_language(OBJCXX)

find_package(Qt6 6.11 REQUIRED COMPONENTS Core)
find_library(APPKIT_FRAMEWORK AppKit REQUIRED)
find_library(SECURITY_FRAMEWORK Security REQUIRED)
qt_standard_project_setup()

set(PROBE_SOURCES
    src/probe/AppDiscovery.mm
    src/probe/LaunchPolicy.cpp
    src/probe/LaunchProbe.cpp
    src/probe/MacEnvironment.cpp
    src/probe/MacLaunch.mm
    src/probe/PrivateDirectory.cpp
    src/probe/ProcessInspection.mm
    src/probe/ProfilePaths.cpp
)

function(configure_probe_target target)
    set_target_properties(${target} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED YES
        CXX_EXTENSIONS NO
        OBJCXX_STANDARD 20
        OBJCXX_STANDARD_REQUIRED YES
        OBJCXX_EXTENSIONS NO
    )
    target_compile_options(${target} PRIVATE
        -Wall -Wextra -Wpedantic
        "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>"
    )
    target_include_directories(${target} PRIVATE src/probe)
    target_link_libraries(${target} PRIVATE
        Qt6::Core ${APPKIT_FRAMEWORK} ${SECURITY_FRAMEWORK}
    )
endfunction()

qt_add_executable(codex-launch-probe src/probe/main.cpp ${PROBE_SOURCES})
configure_probe_target(codex-launch-probe)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 6.11 REQUIRED COMPONENTS Test)
    qt_add_executable(probe_tests tests/ProbeTests.cpp ${PROBE_SOURCES})
    configure_probe_target(probe_tests)
    target_link_libraries(probe_tests PRIVATE Qt6::Test)
    qt_add_executable(probe_fixture MACOSX_BUNDLE
        tests/Fixture.mm
        src/probe/MacLaunch.mm
        src/probe/PrivateDirectory.cpp
        src/probe/ProfilePaths.cpp
    )
    set_target_properties(probe_fixture PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/tests/FixtureInfo.plist"
    )
    configure_probe_target(probe_fixture)
    add_custom_command(TARGET probe_fixture POST_BUILD
        COMMAND /usr/bin/codesign --force --sign - "$<TARGET_BUNDLE_DIR:probe_fixture>"
        VERBATIM
    )
    add_dependencies(probe_tests probe_fixture)
    add_test(NAME probe_tests COMMAND probe_tests)
    qt_add_executable(probe_lifecycle_tests tests/LaunchProbeTests.cpp src/probe/LaunchProbe.cpp)
    configure_probe_target(probe_lifecycle_tests)
    target_link_libraries(probe_lifecycle_tests PRIVATE Qt6::Test)
    add_test(NAME probe_lifecycle_tests COMMAND probe_lifecycle_tests)
    set_tests_properties(probe_tests probe_lifecycle_tests PROPERTIES TIMEOUT 45)
endif()
