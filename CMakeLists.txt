cmake_minimum_required(VERSION 3.21)

project(StellarDesktop
    VERSION 1.0.0
    DESCRIPTION "Stellar Desktop: lightweight X11 desktop environment built with C++20, GTK 3 and gtkmm"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

include(GNUInstallDirs)
include(CTest)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTKMM REQUIRED IMPORTED_TARGET gtkmm-3.0>=3.24)
pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0>=3.24)
pkg_check_modules(CAIROMM REQUIRED IMPORTED_TARGET cairomm-1.0)
pkg_check_modules(GIOMM REQUIRED IMPORTED_TARGET giomm-2.4)
pkg_check_modules(GLIBMM REQUIRED IMPORTED_TARGET glibmm-2.4)
pkg_check_modules(WNCK REQUIRED IMPORTED_TARGET libwnck-3.0)
pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11)
pkg_check_modules(XRANDR REQUIRED IMPORTED_TARGET xrandr)
pkg_check_modules(XFIXES REQUIRED IMPORTED_TARGET xfixes)
pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse)
pkg_check_modules(PULSE_GLIB REQUIRED IMPORTED_TARGET libpulse-mainloop-glib)
pkg_check_modules(XFCONF REQUIRED IMPORTED_TARGET libxfconf-0)
pkg_check_modules(DBUS REQUIRED IMPORTED_TARGET dbus-1)
pkg_check_modules(XCRYPT REQUIRED IMPORTED_TARGET libxcrypt)

set(DESKTOP_RESOURCE_DIR "${CMAKE_SOURCE_DIR}/resources")
set(DESKTOP_BUILD_SCHEMA_DIR "${CMAKE_BINARY_DIR}/schemas")
set(DESKTOP_INSTALL_DATA_DIR "${CMAKE_INSTALL_FULL_DATADIR}/stellar-desktop")

add_compile_definitions(
    DESKTOP_VERSION="${PROJECT_VERSION}"
    DESKTOP_SOURCE_RESOURCE_DIR="${DESKTOP_RESOURCE_DIR}"
    DESKTOP_BUILD_SCHEMA_DIR="${DESKTOP_BUILD_SCHEMA_DIR}"
    DESKTOP_INSTALL_DATA_DIR="${DESKTOP_INSTALL_DATA_DIR}")

function(desktop_set_warnings target)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
endfunction()

# ---------------------------------------------------------------------------
# Resources: GSettings schemas
# ---------------------------------------------------------------------------
add_custom_target(schemas ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DESKTOP_BUILD_SCHEMA_DIR}
    COMMAND glib-compile-schemas --strict --targetdir ${DESKTOP_BUILD_SCHEMA_DIR} ${CMAKE_SOURCE_DIR}/resources/schemas
    DEPENDS ${CMAKE_SOURCE_DIR}/resources/schemas/org.desktop.shell.gschema.xml
    COMMENT "Compiling GSettings schemas")

# ---------------------------------------------------------------------------
# Libraries
# ---------------------------------------------------------------------------
file(GLOB_RECURSE COMMON_SOURCES CONFIGURE_DEPENDS src/common/*.cpp)
add_library(desktop-common STATIC ${COMMON_SOURCES})
target_include_directories(desktop-common PUBLIC src/common/include)
target_link_libraries(desktop-common PUBLIC
    PkgConfig::GTKMM PkgConfig::GTK3 PkgConfig::CAIROMM PkgConfig::GIOMM PkgConfig::GLIBMM)
desktop_set_warnings(desktop-common)
add_dependencies(desktop-common schemas)

file(GLOB_RECURSE X11_SOURCES CONFIGURE_DEPENDS src/platform/x11/*.cpp)
add_library(desktop-x11 STATIC ${X11_SOURCES})
target_include_directories(desktop-x11 PUBLIC src/platform)
target_link_libraries(desktop-x11 PUBLIC
    desktop-common PkgConfig::X11 PkgConfig::XRANDR PkgConfig::XFIXES)
desktop_set_warnings(desktop-x11)

file(GLOB_RECURSE WM_SOURCES CONFIGURE_DEPENDS src/wm/*.cpp)
add_library(desktop-wm STATIC ${WM_SOURCES})
target_include_directories(desktop-wm PUBLIC src/wm)
target_compile_definitions(desktop-wm PUBLIC WNCK_I_KNOW_THIS_IS_UNSTABLE)
target_link_libraries(desktop-wm PUBLIC
    desktop-common desktop-x11 PkgConfig::WNCK PkgConfig::XFCONF)
desktop_set_warnings(desktop-wm)

file(GLOB_RECURSE SERVICES_SOURCES CONFIGURE_DEPENDS src/services/*/*.cpp)
add_library(desktop-services STATIC ${SERVICES_SOURCES})
target_include_directories(desktop-services PUBLIC src/services)
target_link_libraries(desktop-services PUBLIC
    desktop-common desktop-x11 PkgConfig::PULSE PkgConfig::PULSE_GLIB
    PkgConfig::XRANDR PkgConfig::X11)
desktop_set_warnings(desktop-services)

file(GLOB_RECURSE UI_SOURCES CONFIGURE_DEPENDS
    src/shell/*.cpp src/panel/*.cpp src/dock/*.cpp src/launcher/*.cpp
    src/notifications/*.cpp src/settings/*.cpp)
list(FILTER UI_SOURCES EXCLUDE REGEX ".*/main\\.cpp$")
add_library(desktop-ui STATIC ${UI_SOURCES})
target_include_directories(desktop-ui PUBLIC
    src src/common/include src/platform src/wm src/services src/shell src/panel
    src/dock src/launcher src/notifications src/settings)
target_link_libraries(desktop-ui PUBLIC
    desktop-common desktop-x11 desktop-wm desktop-services PkgConfig::WNCK)
desktop_set_warnings(desktop-ui)

# ---------------------------------------------------------------------------
# Executables
# ---------------------------------------------------------------------------
add_executable(desktop-session src/session/main.cpp src/session/session.cpp)
target_include_directories(desktop-session PRIVATE src src/session)
target_link_libraries(desktop-session PRIVATE desktop-common desktop-wm desktop-services)
desktop_set_warnings(desktop-session)

add_executable(desktop-shell src/shell/main.cpp)
target_link_libraries(desktop-shell PRIVATE desktop-ui)
desktop_set_warnings(desktop-shell)

add_executable(desktop-panel src/panel/main.cpp)
target_link_libraries(desktop-panel PRIVATE desktop-ui)
desktop_set_warnings(desktop-panel)

add_executable(desktop-dock src/dock/main.cpp)
target_link_libraries(desktop-dock PRIVATE desktop-ui)
desktop_set_warnings(desktop-dock)

add_executable(desktop-settings src/settings/main.cpp)
target_link_libraries(desktop-settings PRIVATE desktop-ui)
desktop_set_warnings(desktop-settings)

add_executable(desktop-accounts src/accounts/main.cpp)
target_link_libraries(desktop-accounts PRIVATE desktop-common PkgConfig::XCRYPT)
desktop_set_warnings(desktop-accounts)

add_executable(desktop-notifications src/notifications/main.cpp)
target_link_libraries(desktop-notifications PRIVATE desktop-ui)
desktop_set_warnings(desktop-notifications)

add_executable(desktop-ctl src/cli/main.cpp)
target_link_libraries(desktop-ctl PRIVATE desktop-common)
desktop_set_warnings(desktop-ctl)

foreach(component session shell panel dock settings accounts notifications ctl)
    set_target_properties(desktop-${component} PROPERTIES OUTPUT_NAME stellar-${component})
endforeach()
# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
find_package(GTest QUIET)
if(GTest_FOUND)
    file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS tests/unit/*.cpp)
    if(TEST_SOURCES)
        add_executable(desktop-tests ${TEST_SOURCES})
        target_include_directories(desktop-tests PRIVATE src src/common/include src/wm)
        target_link_libraries(desktop-tests PRIVATE desktop-common desktop-wm GTest::gtest)
        desktop_set_warnings(desktop-tests)
        include(GoogleTest)
        gtest_discover_tests(desktop-tests)
    endif()
endif()

if(BUILD_TESTING)
    add_executable(desktop-visual-test tests/visual/visual_test.cpp)
    target_link_libraries(desktop-visual-test PRIVATE PkgConfig::GTK3)
    desktop_set_warnings(desktop-visual-test)

    add_test(NAME integration.session_smoke
        COMMAND ${CMAKE_SOURCE_DIR}/tests/integration/session_smoke.sh
                $<TARGET_FILE_DIR:desktop-session> ${CMAKE_SOURCE_DIR})
    set_tests_properties(integration.session_smoke PROPERTIES
        TIMEOUT 150 SKIP_RETURN_CODE 77)

    add_test(NAME wm.backend_probe
        COMMAND ${CMAKE_SOURCE_DIR}/tests/wm/wm_check.sh
                $<TARGET_FILE_DIR:desktop-session> ${CMAKE_SOURCE_DIR})
    set_tests_properties(wm.backend_probe PROPERTIES
        TIMEOUT 120 SKIP_RETURN_CODE 77)
endif()

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------
install(TARGETS desktop-session desktop-shell desktop-panel desktop-dock desktop-accounts
    desktop-settings desktop-notifications desktop-ctl
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

install(DIRECTORY resources/ DESTINATION ${CMAKE_INSTALL_DATADIR}/stellar-desktop
    PATTERN "schemas" EXCLUDE)
install(FILES ${DESKTOP_BUILD_SCHEMA_DIR}/gschemas.compiled
    DESTINATION ${CMAKE_INSTALL_DATADIR}/stellar-desktop/schemas)
install(FILES resources/schemas/org.desktop.shell.gschema.xml
    DESTINATION ${CMAKE_INSTALL_DATADIR}/glib-2.0/schemas)
install(FILES data/applications/desktop-settings.desktop data/applications/desktop-accounts.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/xsessions/desktop.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/xsessions)

configure_file(data/dbus/org.freedesktop.Notifications.service.in
    ${CMAKE_BINARY_DIR}/org.freedesktop.Notifications.service @ONLY)
install(FILES ${CMAKE_BINARY_DIR}/org.freedesktop.Notifications.service
    DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/services)
configure_file(data/dbus/org.desktop.Settings.service.in
    ${CMAKE_BINARY_DIR}/org.desktop.Settings.service @ONLY)
install(FILES ${CMAKE_BINARY_DIR}/org.desktop.Settings.service
    DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/services)

install(PROGRAMS scripts/desktop-session-wrapper
    DESTINATION ${CMAKE_INSTALL_BINDIR} RENAME stellar-session-wrapper)

install(FILES LICENSE README.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR} OPTIONAL)
install(DIRECTORY docs/
    DESTINATION ${CMAKE_INSTALL_DOCDIR} OPTIONAL)

# ---------------------------------------------------------------------------
# Packaging (.deb)
# ---------------------------------------------------------------------------
set(CPACK_PACKAGE_NAME "stellar-desktop")
set(CPACK_PACKAGE_VENDOR "Stellar Desktop")
set(CPACK_PACKAGE_CONTACT "Stellar Desktop <stellar@localhost>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
    "Lightweight X11 desktop environment built with C++20, GTK 3 and gtkmm")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_INSTALL_DIRECTORY "stellar-desktop")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_STRIP_FILES ON)
set(CPACK_GENERATOR "DEB")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_RELEASE 1)
set(CPACK_DEBIAN_PACKAGE_NAME "stellar-desktop")
set(CPACK_DEBIAN_PACKAGE_CONFLICTS "stellar-desktop-xfwm4, stellar-desktop-muffin")
set(CPACK_DEBIAN_PACKAGE_REPLACES "${CPACK_DEBIAN_PACKAGE_CONFLICTS}")
set(CPACK_DEBIAN_PACKAGE_SECTION "x11")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
# Library dependencies are derived from the real linked objects.
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS
    "xfwm4, xsecurelock, greybird-gtk-theme, accountsservice, dbus-daemon | dbus, dconf-gsettings-backend | gsettings-backend")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS
    "upower, network-manager, power-profiles-daemon, policykit-1, pulseaudio | pipewire-pulse")
set(CPACK_DEBIAN_PACKAGE_SUGGESTS "xscreensaver")
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
    "${CMAKE_SOURCE_DIR}/packaging/debian/postinst;${CMAKE_SOURCE_DIR}/packaging/debian/postrm")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
