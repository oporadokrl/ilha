cmake_minimum_required(VERSION 3.21)
project(ilha LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test)
# The island is a layer-shell surface, not a tiled window.
find_package(LayerShellQt REQUIRED)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB ilha_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM ilha_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(ilha_core STATIC ${ilha_sources})
target_include_directories(ilha_core PUBLIC src)
target_link_libraries(ilha_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus
  LayerShellQt::Interface)
target_compile_options(ilha_core PUBLIC -Wall -Wextra)

add_executable(ilha src/main.cpp src/resources.qrc)
target_link_libraries(ilha PRIVATE ilha_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(ilha_tests tests/ilha_tests.cpp src/resources.qrc)
target_link_libraries(ilha_tests PRIVATE ilha_core Qt6::Test)
# The store's tests check the catalog against the plugins' files.
target_compile_definitions(ilha_tests PRIVATE ILHA_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME ilha_tests COMMAND ilha_tests)
set_tests_properties(ilha_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS ilha RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/ilha.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/ilha.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/ilha)
