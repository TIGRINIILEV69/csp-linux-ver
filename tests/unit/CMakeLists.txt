# Each test has a temporary home and fake programs, see support.h. None needs Wine, a network or a desktop.
bridge_test(desktop_test SOURCES desktop_test.cpp support.h LIBRARIES core)

# The checksums of installers are built in and no test has these files. Here the linker redirects
# calls between the source files to a function in the test. The names are bridge::sha256() and bridge::fetch().
set(sha256 _ZN6bridge6sha256ERK7QString)
bridge_test(core_test SOURCES core_test.cpp support.h LIBRARIES core)
target_compile_definitions(core_test PRIVATE BRIDGE_SHA256="${sha256}")
target_link_options(core_test PRIVATE LINKER:--wrap=${sha256})

set(fetch _ZN6bridge5fetchERK4QUrlRK10QByteArrayRKSt8functionIFvRK7QStringEE)
bridge_test(pendriver_test SOURCES pendriver_test.cpp support.h LIBRARIES core)
target_compile_definitions(pendriver_test PRIVATE BRIDGE_FETCH="${fetch}")
target_link_options(pendriver_test PRIVATE LINKER:--wrap=${fetch})

# These two run the built program.
foreach(name diagnostics_test program_test)
  bridge_test(${name} SOURCES ${name}.cpp support.h LIBRARIES core)
  target_compile_definitions(${name} PRIVATE CSP_BRIDGE="$<TARGET_FILE:csp-bridge>" BRIDGE_VERSION="${PROJECT_VERSION}")
  add_dependencies(${name} csp-bridge)
endforeach()

# The launcher loads its browser from its own folder, so this test has one with a fake browser.
add_library(fake_web MODULE fake_web.cpp fake_web.h)
target_link_libraries(fake_web PRIVATE Qt6::Widgets)
target_include_directories(fake_web PRIVATE ${PROJECT_SOURCE_DIR}/src/ui)
target_compile_definitions(fake_web PRIVATE BRIDGE_VERSION="${PROJECT_VERSION}")
bridge_test(ui_test SOURCES ui_test.cpp fake_web.h support.h widgets.h LIBRARIES ui)
add_dependencies(ui_test fake_web)
set_target_properties(fake_web PROPERTIES PREFIX "" OUTPUT_NAME csp-bridge-web CXX_VISIBILITY_PRESET hidden
  LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/ui)
set_target_properties(ui_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/ui)

find_program(DBUS_RUN_SESSION dbus-run-session)
if(DBUS_RUN_SESSION)
  add_executable(kde_test kde_test.cpp support.h widgets.h)
  target_link_libraries(kde_test PRIVATE ui Qt6::Test)
  add_test(NAME kde_test COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:kde_test>)
else()
  message(STATUS "dbus-run-session is missing. Building without the test of KDE's pens.")
endif()

if(TARGET csp-bridge-web)
  bridge_test(web_test SOURCES web_test.cpp support.h widgets.h LIBRARIES ui Qt6::WebEngineWidgets)
  add_dependencies(web_test csp-bridge-web)
  set_target_properties(web_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
endif()
