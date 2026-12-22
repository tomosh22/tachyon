# Sets TACHYON_GIT_REVISION: the short commit id of the checkout ("-dirty" when tracked files are modified), or
# "unknown". Evaluated at configure time; a new commit re-runs the configure step. Override with
# -DTACHYON_BUILD_REVISION=<text> when building from a source archive.
set(TACHYON_BUILD_REVISION "" CACHE STRING "Revision shown by --version (default: ask git)")
set(TACHYON_GIT_REVISION "unknown")
if(TACHYON_BUILD_REVISION)
  set(TACHYON_GIT_REVISION "${TACHYON_BUILD_REVISION}")
else()
  find_package(Git QUIET)
  if(GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
    execute_process(COMMAND ${GIT_EXECUTABLE} describe --always --dirty --exclude "*" --abbrev=9
      WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
      OUTPUT_VARIABLE _rev OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _rc)
    if(_rc EQUAL 0 AND _rev)
      set(TACHYON_GIT_REVISION "${_rev}")
    endif()
    if(EXISTS "${PROJECT_SOURCE_DIR}/.git/logs/HEAD")
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/.git/logs/HEAD")
    endif()
  endif()
endif()
