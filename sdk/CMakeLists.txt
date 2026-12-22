# Public SDK: static (hotvane_sdk) and shared (hotvane_sdk_shared) libraries exporting the same C API.
set(HOTVANE_SDK_SOURCES src/sdk_impl.cpp src/sdk_runtime.cpp src/sdk_platform.cpp)
find_package(Threads REQUIRED)

add_library(hotvane_sdk STATIC ${HOTVANE_SDK_SOURCES})
add_library(hotvane::sdk ALIAS hotvane_sdk)

add_library(hotvane_sdk_shared SHARED ${HOTVANE_SDK_SOURCES})
add_library(hotvane::sdk_shared ALIAS hotvane_sdk_shared)
target_compile_definitions(hotvane_sdk_shared PRIVATE HOTVANE_SDK_BUILD_SHARED)
set_target_properties(hotvane_sdk_shared PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

foreach(t hotvane_sdk hotvane_sdk_shared)
  target_include_directories(${t} PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
  target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_compile_features(${t} PRIVATE cxx_std_17)
  target_link_libraries(${t} PUBLIC Threads::Threads)
  hotvane_set_warnings(${t})
endforeach()
# Linux: export nothing but the C API (libstdc++ template instantiations would otherwise leak out as weak symbols).
if(UNIX AND NOT APPLE)
  target_link_options(hotvane_sdk_shared PRIVATE -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/hotvane_sdk.map)
  set_target_properties(hotvane_sdk_shared PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/hotvane_sdk.map)
endif()
# Windows consumers of the shared library need dllimport.
if(WIN32)
  target_compile_definitions(hotvane_sdk_shared INTERFACE HOTVANE_SDK_USE_SHARED)
endif()

if(HOTVANE_BUILD_TESTS)
  add_subdirectory(examples)
endif()
