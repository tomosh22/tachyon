# hotvane-testbed: known-answer workload for validating profiler attribution (WP-02).
find_package(Threads REQUIRED)

add_library(hotvane_testbed_core STATIC
  testbed/calibration.cpp
  testbed/platform.cpp
  testbed/report.cpp
  testbed/scenarios.cpp)
add_library(hotvane::testbed_core ALIAS hotvane_testbed_core)
target_include_directories(hotvane_testbed_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hotvane_testbed_core PUBLIC hotvane::core hotvane::sdk nlohmann_json::nlohmann_json Threads::Threads)
target_compile_features(hotvane_testbed_core PUBLIC cxx_std_20)
hotvane_set_warnings(hotvane_testbed_core)

hotvane_add_executable(hotvane-testbed SOURCES main.cpp DEPS hotvane::testbed_core)

# Frame pointers, debug info, and no tail-call merging on the testbed targets only (profiler stack-walk fixtures).
foreach(_tb_target hotvane_testbed_core hotvane-testbed)
  if(MSVC)
    target_compile_options(${_tb_target} PRIVATE /Oy- /Zi)
  else()
    target_compile_options(${_tb_target} PRIVATE -fno-omit-frame-pointer -fno-optimize-sibling-calls -g)
  endif()
endforeach()
if(MSVC)
  target_link_options(hotvane-testbed PRIVATE /DEBUG)
endif()
