# Simulated pen display. Needs a Wayland and a Wine toolchain, so it is optional.
find_package(X11)
find_package(PkgConfig)
if(PkgConfig_FOUND)
  pkg_check_modules(WAYLAND_SERVER IMPORTED_TARGET wayland-server)
  pkg_get_variable(WAYLAND_PROTOCOLS wayland-protocols pkgdatadir)
endif()
find_file(XDG_SHELL_XML xdg-shell.xml PATHS ${WAYLAND_PROTOCOLS}/stable/xdg-shell)
find_file(TABLET_XML tablet-unstable-v2.xml PATHS ${WAYLAND_PROTOCOLS}/unstable/tablet)
find_file(RELATIVE_XML relative-pointer-unstable-v1.xml PATHS ${WAYLAND_PROTOCOLS}/unstable/relative-pointer)
find_program(WAYLAND_SCANNER wayland-scanner)
find_program(WINEGXX wineg++)
set(names X11 wayland-server xdg-shell.xml tablet-unstable-v2.xml relative-pointer-unstable-v1.xml wayland-scanner wineg++)
set(variables X11_FOUND WAYLAND_SERVER_FOUND XDG_SHELL_XML TABLET_XML RELATIVE_XML WAYLAND_SCANNER WINEGXX)
set(missing "")
foreach(name variable IN ZIP_LISTS names variables)
  if(NOT ${variable})
    string(APPEND missing " ${name}")
  endif()
endforeach()
if(missing)
  message(STATUS "Building without the simulated pen display. Missing:${missing}")
  return()
endif()

add_executable(compositor compositor.cpp)
set(protocols xdg-shell tablet relative-pointer)
set(files ${XDG_SHELL_XML} ${TABLET_XML} ${RELATIVE_XML})
foreach(protocol xml IN ZIP_LISTS protocols files)
  set(output ${CMAKE_CURRENT_BINARY_DIR}/${protocol}-protocol)
  add_custom_command(OUTPUT ${output}.h ${output}.c
    COMMAND ${WAYLAND_SCANNER} server-header ${xml} ${output}.h
    COMMAND ${WAYLAND_SCANNER} private-code ${xml} ${output}.c
    DEPENDS ${xml} VERBATIM)
  target_sources(compositor PRIVATE ${output}.h ${output}.c)
endforeach()
target_include_directories(compositor PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(compositor PRIVATE PkgConfig::WAYLAND_SERVER)

add_executable(wm wm.cpp)
target_link_libraries(wm PRIVATE X11::X11 X11::Xext)

add_custom_command(OUTPUT canvas.exe.so
  COMMAND ${WINEGXX} -m64 -std=c++20 -O1 -Wall -Wextra ${CMAKE_CURRENT_SOURCE_DIR}/canvas.cpp -o canvas.exe -luser32 -lgdi32 -lcomdlg32
  DEPENDS canvas.cpp VERBATIM)
add_custom_target(canvas ALL DEPENDS canvas.exe.so)

add_executable(rig_test rig_test.cpp rig.cpp rig.h)
target_compile_definitions(rig_test PRIVATE
  BRIDGE_PROGRAM="$<TARGET_FILE:csp-bridge>"
  RIG_CANVAS="${CMAKE_CURRENT_SOURCE_DIR}/canvas.cpp"
  RIG_TOOLS="${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(rig_test PRIVATE core Qt6::Test)
add_dependencies(rig_test compositor wm canvas csp-bridge)

# Skipped unless BRIDGE_RIG_WINE names a private runner.
foreach(class Ordinary Switching LostRelease StuckMouse TitleBar Desktop Frame Windows Busy Eraser OriginalPath Launcher Random)
  add_test(NAME rig.${class} COMMAND rig_test ${class})
  set_tests_properties(rig.${class} PROPERTIES LABELS rig TIMEOUT 300 SKIP_REGULAR_EXPRESSION "SKIP   : [A-Za-z]+::initTestCase")
endforeach()
# BRIDGE_RIG_SEEDS can ask for many sessions of two seconds each.
set_tests_properties(rig.Random PROPERTIES TIMEOUT 7200)
