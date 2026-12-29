cmake_minimum_required(VERSION 3.22)
project(csp-bridge VERSION 0.3.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Network DBus Widgets Svg Sql)
find_package(Qt6 6.4 QUIET OPTIONAL_COMPONENTS WebEngineWidgets)
qt_standard_project_setup()

# Everything that works without a display.
add_library(core STATIC
  src/core/common.cpp src/core/common.h
  src/core/links.cpp src/core/links.h
  src/core/runtime.cpp src/core/runtime.h
  src/core/library.cpp src/core/library.h
  src/core/desktop.cpp src/core/desktop.h
  src/core/diagnostics.cpp src/core/diagnostics.h
  src/core/pendriver.cpp src/core/pendriver.h
  src/core/system.cpp src/core/system.h
  src/core/tablets.cpp src/core/tablets.h)
target_include_directories(core PUBLIC src/core)
target_link_libraries(core PUBLIC Qt6::Core Qt6::Network Qt6::Sql)
# The driver files are data here. They are compiled into Wine on the user's machine.
qt_add_resources(core bridge PREFIX / BASE resources FILES resources/landscape.svg resources/mark.svg resources/packages)
qt_add_resources(core driver PREFIX /
  FILES driver/desktop/frame.h driver/desktop/snap.h driver/desktop/save.h driver/desktop/save.rc
        extras/paint-desktop/paint-window.cpp driver/paint_window.h driver/probe.cpp driver/wintab_click.h driver/wintab_device.h driver/wintab_shared.h
        driver/wintab_stats.h driver/wintab_xi2.h)

add_library(ui STATIC
  src/ui/design.cpp src/ui/design.h
  src/ui/instance.cpp src/ui/instance.h
  src/ui/kde.cpp src/ui/kde.h
  src/ui/store.cpp src/ui/store.h
  src/ui/tablet.cpp src/ui/tablet.h
  src/ui/webview.cpp src/ui/webview.h
  src/ui/window.cpp src/ui/window.h)
target_include_directories(ui PUBLIC src/ui)
target_link_libraries(ui PUBLIC core Qt6::DBus Qt6::Svg Qt6::Widgets)
target_compile_definitions(ui PUBLIC BRIDGE_VERSION="${PROJECT_VERSION}")

qt_add_executable(csp-bridge src/main.cpp)
target_link_libraries(csp-bridge PRIVATE ui)

# Optional. Without it the store opens in the default browser.
if(TARGET Qt6::WebEngineWidgets)
  add_library(csp-bridge-web MODULE src/web/web.cpp src/core/links.cpp)
  target_include_directories(csp-bridge-web PRIVATE src/core src/ui)
  target_link_libraries(csp-bridge-web PRIVATE Qt6::WebEngineWidgets)
  target_compile_definitions(csp-bridge-web PRIVATE BRIDGE_VERSION="${PROJECT_VERSION}")
  set_target_properties(csp-bridge-web PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden)
else()
  message(STATUS "Qt WebEngine is missing. Building without the embedded store.")
endif()

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
