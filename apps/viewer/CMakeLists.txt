# hotvane-viewer: Dear ImGui + SDL2 + OpenGL 3.3 front end (WP-40). Everything except main.cpp lives in the
# hotvane_viewer_core static library so tests/unit/viewer can drive it headless with the Null renderer.
if(NOT HOTVANE_BUILD_VIEWER)
  return()
endif()

hotvane_require_imgui()

add_library(hotvane_viewer_core STATIC
  memory_governor.cpp
  analysis_context.cpp
  app.cpp
  dock_layout.cpp
  bench.cpp
  builtin_panels.cpp
  capture/agent_session.cpp
  capture/capture_controller.cpp
  capture/capture_form.cpp
  capture/capture_paths.cpp
  capture/process_launcher.cpp
  capture/process_list.cpp
  capture/session_catalog.cpp
  capture/session_explorer_panel.cpp
  callgraph/callgraph_model.cpp
  callgraph/callgraph_panel.cpp
  cli_args.cpp
  common/function_names.cpp
  common/imgui_util.cpp
  common/query_filter.cpp
  common/scope_view_options.cpp
  command_registry.cpp
  document.cpp
  file_browser.cpp
  fonts.cpp
  functions/butterfly_model.cpp
  functions/butterfly_panel.cpp
  functions/function_list_model.cpp
  functions/function_list_panel.cpp
  interaction/arrow_geometry.cpp
  interaction/interaction_model.cpp
  interaction/interaction_panel.cpp
  interaction/longest_waits_runner.cpp
  job_queue.cpp
  live/live_panel.cpp
  live/live_session.cpp
  live/live_symbols.cpp
  null_renderer.cpp
  os_theme.cpp
  panel_registry.cpp
  paths.cpp
  sdl_gl_renderer.cpp
  selection_bus.cpp
  settings.cpp
  source/source_model.cpp
  source/source_panel.cpp
  stats/fuzzy_matcher.cpp
  stats/function_stats_panel.cpp
  stats/instance_index.cpp
  stats/stats_model.cpp
  status/about_dialog.cpp
  status/capture_warnings.cpp
  status/path_picker.cpp
  status/shortcut_sheet.cpp
  status/status_bar.cpp
  status/symbol_paths.cpp
  status/symbol_status.cpp
  status/symbols_panel.cpp
  status/toast.cpp
  status/warnings_banner.cpp
  theme.cpp
  timeline/frame_graph.cpp
  timeline/plot_lanes.cpp
  timeline/scope_lanes.cpp
  timeline/timeline_colors.cpp
  timeline/timeline_data.cpp
  timeline/timeline_math.cpp
  timeline/timeline_panel.cpp
  timeline/timeline_rows.cpp
  timeline/timeline_widget.cpp)
add_library(hotvane::viewer_core ALIAS hotvane_viewer_core)

# The fonts come with the ImGui sources; its converter turns them into C arrays (fonts.cpp).
FetchContent_GetProperties(imgui)
add_executable(hotvane-embed-font ${imgui_SOURCE_DIR}/misc/fonts/binary_to_compressed_c.cpp)
set_target_properties(hotvane-embed-font PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
set(_font_dir ${CMAKE_CURRENT_BINARY_DIR}/fonts)
file(MAKE_DIRECTORY ${_font_dir})
add_custom_command(OUTPUT ${_font_dir}/embedded_fonts.h
  COMMAND hotvane-embed-font ${imgui_SOURCE_DIR}/misc/fonts/DroidSans.ttf HotvaneInterfaceFont > ${_font_dir}/interface.inl
  COMMAND hotvane-embed-font ${imgui_SOURCE_DIR}/misc/fonts/Cousine-Regular.ttf HotvaneCodeFont > ${_font_dir}/code.inl
  COMMAND ${CMAKE_COMMAND} -E cat ${_font_dir}/interface.inl ${_font_dir}/code.inl > ${_font_dir}/embedded_fonts.h
  DEPENDS hotvane-embed-font VERBATIM)
target_sources(hotvane_viewer_core PRIVATE ${_font_dir}/embedded_fonts.h)
target_include_directories(hotvane_viewer_core SYSTEM PRIVATE ${_font_dir})
# Include root is apps/ so headers are included as "viewer/<header>.h".
target_include_directories(hotvane_viewer_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(hotvane_viewer_core
  PUBLIC hotvane::model hotvane::analysis hotvane::symbols hotvane::disasm hotvane::core hotvane::imgui
         hotvane::control hotvane::capture hotvane::trace
  PRIVATE nlohmann_json::nlohmann_json)
# WP-41: ShellExecuteEx (elevated agent start) lives in shell32.
if(WIN32)
  target_link_libraries(hotvane_viewer_core PUBLIC shell32 advapi32)
endif()
target_compile_features(hotvane_viewer_core PUBLIC cxx_std_20)
hotvane_set_warnings(hotvane_viewer_core)

# A GUI program on Windows (no console window when started from the Start menu); main.cpp attaches to the console
# of the shell for --help, --selftest and the like. SDL2main supplies the entry point and hands main() UTF-8
# arguments.
hotvane_add_executable(hotvane-viewer SOURCES main.cpp DEPS hotvane::viewer_core)
set_target_properties(hotvane-viewer PROPERTIES WIN32_EXECUTABLE ON)
hotvane_product_executable(hotvane-viewer DESCRIPTION "Hotvane CPU profiler")
