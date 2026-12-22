# hotvane-cli: thin agent client (WP-10; extended by WP-13). cli_core is a static library so tests can drive it.
add_library(hotvane_cli_core STATIC cli.cpp doctor.cpp doctor_windows.cpp export_command.cpp live_command.cpp
  local_paths.cpp)
add_library(hotvane::cli_core ALIAS hotvane_cli_core)
target_include_directories(hotvane_cli_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(hotvane_cli_core PUBLIC hotvane::control hotvane::capture hotvane::core hotvane::inst
  hotvane::export hotvane::report hotvane::analysis hotvane::symbols hotvane::model)
target_link_libraries(hotvane_cli_core PRIVATE nlohmann_json::nlohmann_json)
if(TARGET hotvane::capture_linux_perf)  # doctor's trial perf_event_open calls (WP-73)
  target_link_libraries(hotvane_cli_core PUBLIC hotvane::capture_linux_perf)
endif()
target_compile_features(hotvane_cli_core PUBLIC cxx_std_20)
hotvane_set_warnings(hotvane_cli_core)

hotvane_add_executable(hotvane-cli SOURCES main.cpp DEPS hotvane::cli_core)
hotvane_product_executable(hotvane-cli DESCRIPTION "Hotvane command line")
