cmake_minimum_required(VERSION 3.21)
project(kvikk LANGUAGES CXX)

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
install(FILES LICENSE LICENSE-omarchy share/fonts/OFL.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/kvikk)
# udev only reads this from /usr/lib. The README has the steps for other prefixes.
install(FILES share/60-kvikk.rules DESTINATION lib/udev/rules.d)
