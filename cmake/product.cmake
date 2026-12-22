# What makes a target a shipped program: Windows version resource, icon and application manifest.

set(HOTVANE_VENDOR "Hotvane" CACHE STRING "Publisher name in the installers and the Windows version resources")
set(HOTVANE_SUPPORT_CONTACT "" CACHE STRING "Support address shown in the package metadata (e-mail or URL)")

# hotvane_product_executable(<target> DESCRIPTION <text>): call once per shipped executable. Elsewhere than on
# Windows it does nothing.
function(hotvane_product_executable target)
  cmake_parse_arguments(ARG "" "DESCRIPTION" "" ${ARGN})
  if(NOT WIN32)
    return()
  endif()
  set(PRODUCT_TARGET ${target})
  set(PRODUCT_DESCRIPTION "${ARG_DESCRIPTION}")
  set(PRODUCT_ICON "${PROJECT_SOURCE_DIR}/packaging/icon/hotvane.ico")
  set(_rc "${CMAKE_CURRENT_BINARY_DIR}/${target}.rc")
  configure_file(${PROJECT_SOURCE_DIR}/packaging/windows/version.rc.in ${_rc} @ONLY)
  # The manifest makes the narrow-character APIs (argv, std::filesystem::path, fopen, getenv) UTF-8, so that
  # user names and paths outside the ANSI code page work (Windows 10 1903 and newer), and allows long paths.
  target_sources(${target} PRIVATE ${_rc} ${PROJECT_SOURCE_DIR}/packaging/windows/hotvane.manifest)
endfunction()
