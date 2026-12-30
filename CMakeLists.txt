cmake_minimum_required(VERSION 3.21)
project(kvikk VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Widgets Test)
find_package(PkgConfig REQUIRED)
pkg_check_modules(xkbcommon REQUIRED IMPORTED_TARGET xkbcommon)

# Shared by the app and the tests.
file(GLOB kvikk_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM kvikk_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(kvikk_core STATIC ${kvikk_sources})
target_include_directories(kvikk_core PUBLIC src)
target_link_libraries(kvikk_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus
  PkgConfig::xkbcommon)
target_compile_options(kvikk_core PUBLIC -Wall -Wextra)

add_executable(kvikk src/main.cpp src/resources.qrc)
target_link_libraries(kvikk PRIVATE kvikk_core Qt6::Widgets)

enable_testing()
add_executable(kvikk_tests tests/kvikk_tests.cpp src/resources.qrc)
target_link_libraries(kvikk_tests PRIVATE kvikk_core Qt6::Test)
add_test(NAME kvikk_tests COMMAND kvikk_tests)
set_tests_properties(kvikk_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

include(GNUInstallDirs)
install(TARGETS kvikk RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/kvikk.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/kvikk.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(DIRECTORY share/gnome/kvikk@aava9.com DESTINATION ${CMAKE_INSTALL_DATADIR}/gnome-shell/extensions)
install(FILES LICENSE LICENSE-omarchy share/fonts/OFL.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/kvikk)
# udev only reads this from /usr/lib. The README has the steps for other prefixes.
install(FILES share/60-kvikk.rules DESTINATION lib/udev/rules.d)
install(PROGRAMS share/allow-keyboard DESTINATION lib/kvikk)

# cpack -G DEB or cpack -G RPM, see bin/package.
set(CPACK_PACKAGE_CONTACT "AAV <https://aava9.com>")
set(CPACK_PACKAGE_VENDOR "AAV")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Macros on hotkeys, made of connected blocks")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/Amizing930/kvikk")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_STRIP_FILES ON)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION utils)
# Written by hand, because Debian and newer Ubuntus name the Qt packages differently.
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libc6 (>= 2.38), libstdc++6 (>= 13), libxkbcommon0, libqt6core6t64 (>= 6.4) | libqt6core6 (>= 6.4), libqt6dbus6t64 | libqt6dbus6, libqt6gui6t64 | libqt6gui6, libqt6network6t64 | libqt6network6, libqt6widgets6t64 | libqt6widgets6, libqt6qml6, libqt6quick6, libqt6quickcontrols2-6, qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-layouts, qml6-module-qtquick-shapes, qml6-module-qtquick-templates, qml6-module-qtquick-window, qml6-module-qtqml-workerscript, qt6-svg-plugins | libqt6svg6, qt6-wayland, libnotify-bin, tesseract-ocr, pkexec | policykit-1")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "grim, slurp")
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA ${CMAKE_SOURCE_DIR}/share/package/postinst ${CMAKE_SOURCE_DIR}/share/package/postrm)
set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_RPM_PACKAGE_LICENSE "PolyForm-Noncommercial-1.0.0 AND MIT AND OFL-1.1")
set(CPACK_RPM_PACKAGE_REQUIRES "(qt6-qtdeclarative or qt6-declarative-imports), (qt6-qtsvg or libQt6Svg6), (qt6-qtwayland or qt6-wayland), (libnotify or libnotify-tools), /usr/bin/tesseract, (tesseract-langpack-eng or tesseract-ocr-traineddata-eng or tesseract-ocr-traineddata-english), (polkit or pkexec)")
set(CPACK_RPM_PACKAGE_SUGGESTS "grim, slurp")
set(CPACK_RPM_POST_INSTALL_SCRIPT_FILE ${CMAKE_SOURCE_DIR}/share/package/postinst)
set(CPACK_RPM_POST_UNINSTALL_SCRIPT_FILE ${CMAKE_SOURCE_DIR}/share/package/postrm)
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION /usr/lib/udev /usr/lib/udev/rules.d /usr/share/icons /usr/share/icons/hicolor /usr/share/icons/hicolor/scalable /usr/share/icons/hicolor/scalable/apps /usr/share/applications /usr/share/licenses /usr/share/gnome-shell /usr/share/gnome-shell/extensions)
include(CPack)
