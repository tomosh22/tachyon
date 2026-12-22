# hotvane-agent: capture control daemon (WP-10). agent_core is a static library so tests can drive it in-process.
add_library(hotvane_agent_core STATIC agent.cpp privileges.cpp)
add_library(hotvane::agent_core ALIAS hotvane_agent_core)
target_include_directories(hotvane_agent_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(hotvane_agent_core PUBLIC hotvane::control hotvane::capture hotvane::core hotvane::inst)
target_compile_features(hotvane_agent_core PUBLIC cxx_std_20)
hotvane_set_warnings(hotvane_agent_core)

hotvane_add_executable(hotvane-agent SOURCES main.cpp DEPS hotvane::agent_core)

# WP-70: the Linux perf backend (`--backend perf`); other platforms keep the stub.
if(TARGET hotvane::capture_linux_perf)
  target_link_libraries(hotvane-agent PRIVATE hotvane::capture_linux_perf)
  target_compile_definitions(hotvane-agent PRIVATE HOTVANE_HAVE_PERF_BACKEND=1)
else()
  target_compile_definitions(hotvane-agent PRIVATE HOTVANE_HAVE_PERF_BACKEND=0)
endif()
hotvane_product_executable(hotvane-agent DESCRIPTION "Hotvane capture agent")
