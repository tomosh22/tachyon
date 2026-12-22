# etlstat: ETW spike tool (WP-01). The pure logic lives in a static library so unit tests can link it on any
# platform; only etw_platform.cpp touches advapi32 (and only on Windows).
add_library(hotvane_etlstat_core STATIC
  cli.cpp
  etw_hex.cpp
  etw_payload.cpp
  etw_platform.cpp
  etw_stats.cpp
  etw_types.cpp
  report.cpp
  session_config.cpp
  wait_reason.cpp)
add_library(hotvane::etlstat_core ALIAS hotvane_etlstat_core)
target_include_directories(hotvane_etlstat_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hotvane_etlstat_core PUBLIC hotvane::core fmt::fmt nlohmann_json::nlohmann_json)
if(WIN32)
  target_link_libraries(hotvane_etlstat_core PUBLIC advapi32)
endif()
target_compile_features(hotvane_etlstat_core PUBLIC cxx_std_20)
hotvane_set_warnings(hotvane_etlstat_core)

hotvane_add_executable(etlstat SOURCES main.cpp DEPS hotvane::etlstat_core)
