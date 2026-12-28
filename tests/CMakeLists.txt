find_package(Qt6 REQUIRED COMPONENTS Test)

# The C code that runs inside Wine, against a scripted X server.
add_executable(driver_test driver/driver_test.c)
target_include_directories(driver_test PRIVATE ../driver)
target_compile_options(driver_test PRIVATE -Werror -Wno-extra -Wno-unused-function -UNDEBUG -fsanitize=undefined -fno-sanitize-recover)
target_link_options(driver_test PRIVATE -fsanitize=undefined)
target_link_libraries(driver_test PRIVATE m ${CMAKE_DL_LIBS})
set_target_properties(driver_test PROPERTIES ENABLE_EXPORTS ON)
foreach(scenario
    device_names
    pressure_and_sparse_axes
    ordinary_clicks_pass_once
    missing_clicks_are_supplied
    native_event_first
    late_twins_of_many_taps
    window_under_the_pen
    contexts
    stroke_keeps_its_window
    lost_release
    release_in_the_next_frame
    zero_pressure_drag
    hover_after_a_silent_release
    mouse_while_drawing
    mouse_after_the_pen
    pen_after_the_mouse
    click_in_two_batches
    ordinary_event_a_moment_later
    click_elsewhere
    ordinary_events_after_the_release
    tablet_unplugged_while_drawing
    click_hidden_by_the_pen
    presence
    lift_without_tilt
    side_button_without_tilt
    resting_pen
    click_where_the_mouse_is
    mouse_button_while_drawing
    hovering_while_the_table_shakes
    eraser_and_pen
    closed_window
    layout_change)
  add_test(NAME driver.${scenario} COMMAND driver_test ${scenario})
endforeach()

# name, sources, libraries
function(bridge_test name)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;LIBRARIES")
  add_executable(${name} ${arg_SOURCES})
  target_link_libraries(${name} PRIVATE ${arg_LIBRARIES} Qt6::Test)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

add_subdirectory(unit)
add_subdirectory(rig)
