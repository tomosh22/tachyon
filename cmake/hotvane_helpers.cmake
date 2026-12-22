# Helpers shared by every library, app, and test.

# Fixtures generated at build time by tracegen (WP-04) land here. Committed fixtures stay under tests/fixtures.
set(HOTVANE_GENERATED_FIXTURE_DIR "${PROJECT_BINARY_DIR}/fixtures")

# hotvane_add_library(<name> SOURCES ... [PUBLIC_DEPS ...] [PRIVATE_DEPS ...])
# Creates static library hotvane_<name> with alias hotvane::<name>; include root is libs/ so headers are
# included as "<name>/<header>.h".
function(hotvane_add_library name)
  cmake_parse_arguments(ARG "" "" "SOURCES;PUBLIC_DEPS;PRIVATE_DEPS" ${ARGN})
  add_library(hotvane_${name} STATIC ${ARG_SOURCES})
  add_library(hotvane::${name} ALIAS hotvane_${name})
  target_include_directories(hotvane_${name} PUBLIC ${PROJECT_SOURCE_DIR}/libs)
  target_link_libraries(hotvane_${name} PUBLIC ${ARG_PUBLIC_DEPS} PRIVATE ${ARG_PRIVATE_DEPS})
  target_compile_features(hotvane_${name} PUBLIC cxx_std_20)
  hotvane_set_warnings(hotvane_${name})
endfunction()

# hotvane_add_executable(<name> SOURCES ... [DEPS ...])
function(hotvane_add_executable name)
  cmake_parse_arguments(ARG "" "" "SOURCES;DEPS" ${ARGN})
  add_executable(${name} ${ARG_SOURCES})
  target_link_libraries(${name} PRIVATE ${ARG_DEPS})
  target_compile_features(${name} PRIVATE cxx_std_20)
  hotvane_set_warnings(${name})
endfunction()

# hotvane_add_test(<name> [SERIAL] SOURCES ... [DEPS ...] [LABELS ...]); SERIAL sets RUN_SERIAL on the tests.
# Unit test executable linked with GoogleTest; HOTVANE_FIXTURE_DIR points at tests/fixtures.
function(hotvane_add_test name)
  if(NOT HOTVANE_BUILD_TESTS)
    return()
  endif()
  cmake_parse_arguments(ARG "SERIAL" "" "SOURCES;DEPS;LABELS" ${ARGN})
  add_executable(${name} ${ARG_SOURCES})
  target_link_libraries(${name} PRIVATE ${ARG_DEPS} GTest::gtest GTest::gmock GTest::gtest_main)
  target_compile_features(${name} PRIVATE cxx_std_20)
  target_compile_definitions(${name} PRIVATE HOTVANE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures"
                                             HOTVANE_GENERATED_FIXTURE_DIR="${HOTVANE_GENERATED_FIXTURE_DIR}"
                                             HOTVANE_BINARY_DIR="${PROJECT_BINARY_DIR}")
  # Tests that read generated fixtures must be built after them (target defined by tools/tracegen, WP-04).
  if(TARGET hotvane_fixtures)
    add_dependencies(${name} hotvane_fixtures)
  endif()
  hotvane_set_warnings(${name})
  if(NOT ARG_LABELS)
    set(ARG_LABELS unit)
  endif()
  # SERIAL: the tests measure CPU shares and must not share cores with other tests (ctest -j).
  if(ARG_SERIAL)
    gtest_discover_tests(${name} PROPERTIES LABELS "${ARG_LABELS}" RUN_SERIAL TRUE DISCOVERY_TIMEOUT 60)
  else()
    gtest_discover_tests(${name} PROPERTIES LABELS "${ARG_LABELS}" DISCOVERY_TIMEOUT 60)
  endif()
endfunction()

# hotvane_add_perf_test(<name> SOURCES ... [DEPS ...]): same as hotvane_add_test, labelled "perf".
# Perf tests assert budgets; they fail CI on a 2x regression (Part 2.4).
function(hotvane_add_perf_test name)
  cmake_parse_arguments(ARG "" "" "SOURCES;DEPS" ${ARGN})
  hotvane_add_test(${name} SOURCES ${ARG_SOURCES} DEPS ${ARG_DEPS} LABELS perf)
endfunction()

# Adds every immediate subdirectory of <dir> that contains a CMakeLists.txt, in sorted order.
# Lets work packages add a component without editing a shared CMakeLists.txt.
function(hotvane_add_subdirectories dir)
  file(GLOB _children LIST_DIRECTORIES true RELATIVE ${dir} ${dir}/*)
  list(SORT _children)
  foreach(child IN LISTS _children)
    if(IS_DIRECTORY ${dir}/${child} AND EXISTS ${dir}/${child}/CMakeLists.txt)
      add_subdirectory(${dir}/${child})
    endif()
  endforeach()
endfunction()
