# Install rules and installers. `cmake --install` and CPack put this tree under the prefix:
#   bin/      the programs (Windows: with msdia140.dll and the Visual C++ runtime)
#   sdk/      include/, lib/ (Windows: bin/ too) and lib/cmake/HotvaneSDK for find_package(HotvaneSDK)
#   samples/  a small trace to open without capturing
#   docs/     the user documentation
#   THIRD_PARTY_NOTICES.txt, EULA.txt
# The .deb adds the desktop entry, icon, file type, polkit action and /usr/bin links.
#
#   cpack --config build/<preset>/CPackConfig.cmake -B <out dir>
#
# Install components: "app" and "sdk" everywhere, "linux_desktop" in the .deb only. Rules of third-party projects
# are in the default component and never end up in a package.
include(CMakePackageConfigHelpers)

set(_programs hotvane-agent hotvane-cli hotvane-report)
if(TARGET hotvane-viewer)
  list(APPEND _programs hotvane-viewer)
endif()
install(TARGETS ${_programs} RUNTIME DESTINATION bin COMPONENT app)
# The demo workload keeps its symbols (install(PROGRAMS) does not strip): it is there to be profiled.
install(PROGRAMS $<TARGET_FILE:hotvane-testbed> DESTINATION bin COMPONENT app)
if(MSVC)
  install(FILES $<TARGET_PDB_FILE:hotvane-testbed> DESTINATION bin COMPONENT app)
endif()

if(WIN32)
  if(HOTVANE_ENABLE_DIA)
    hotvane_find_dia_sdk()
    install(FILES "${HOTVANE_DIA_DLL}" DESTINATION bin COMPONENT app)
  endif()
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION bin)
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT app)
  include(InstallRequiredSystemLibraries)
endif()

if(TARGET hotvane_fixtures)
  install(FILES ${HOTVANE_GENERATED_FIXTURE_DIR}/frames.hotvane DESTINATION samples RENAME frame-hitch.hotvane
    COMPONENT app)
  install(FILES ${HOTVANE_GENERATED_FIXTURE_DIR}/frames.symbols.json DESTINATION samples
    RENAME frame-hitch.symbols.json COMPONENT app)
endif()

# --- SDK ------------------------------------------------------------------------------------------------------
set_target_properties(hotvane_sdk PROPERTIES EXPORT_NAME sdk)
set_target_properties(hotvane_sdk_shared PROPERTIES EXPORT_NAME sdk_shared)
install(TARGETS hotvane_sdk hotvane_sdk_shared EXPORT HotvaneSDKTargets
  RUNTIME DESTINATION sdk/bin COMPONENT sdk
  LIBRARY DESTINATION sdk/lib COMPONENT sdk
  ARCHIVE DESTINATION sdk/lib COMPONENT sdk
  INCLUDES DESTINATION sdk/include)
install(DIRECTORY sdk/include/hotvane DESTINATION sdk/include COMPONENT sdk)
install(FILES sdk/examples/engine_hooks_example.cpp sdk/examples/dynamic_load_example.cpp
  DESTINATION sdk/examples COMPONENT sdk)
install(EXPORT HotvaneSDKTargets NAMESPACE hotvane:: DESTINATION sdk/lib/cmake/HotvaneSDK COMPONENT sdk)
configure_package_config_file(sdk/HotvaneSDKConfig.cmake.in ${PROJECT_BINARY_DIR}/HotvaneSDKConfig.cmake
  INSTALL_DESTINATION sdk/lib/cmake/HotvaneSDK)
write_basic_package_version_file(${PROJECT_BINARY_DIR}/HotvaneSDKConfigVersion.cmake
  COMPATIBILITY SameMajorVersion)
install(FILES ${PROJECT_BINARY_DIR}/HotvaneSDKConfig.cmake ${PROJECT_BINARY_DIR}/HotvaneSDKConfigVersion.cmake
  DESTINATION sdk/lib/cmake/HotvaneSDK COMPONENT sdk)

# --- Licence texts ----------------------------------------------------------------------------------------------
set(_notices "Hotvane contains or uses the third-party software listed here.\n")
function(hotvane_append_notice title file)
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "The licence text of ${title} is missing: ${file}")
  endif()
  file(READ "${file}" _text)
  string(REPEAT "=" 100 _rule)
  set(_notices "${_notices}\n${_rule}\n${title}\n${_rule}\n\n${_text}" PARENT_SCOPE)
endfunction()
FetchContent_GetProperties(fmt)
FetchContent_GetProperties(nlohmann_json)
FetchContent_GetProperties(zstd)
FetchContent_GetProperties(xxhash)
hotvane_append_notice("fmt 10.2.1" "${fmt_SOURCE_DIR}/LICENSE")
hotvane_append_notice("JSON for Modern C++ 3.11.3" "${nlohmann_json_SOURCE_DIR}/LICENSE.MIT")
hotvane_append_notice("Zstandard 1.5.6" "${zstd_SOURCE_DIR}/LICENSE")
hotvane_append_notice("xxHash 0.8.2" "${xxhash_SOURCE_DIR}/LICENSE")
hotvane_append_notice("Zydis 4.1.0 and Zycore" "${PROJECT_SOURCE_DIR}/packaging/licenses/zydis.txt")
if(TARGET hotvane-viewer)
  FetchContent_GetProperties(imgui)
  hotvane_append_notice("Dear ImGui 1.91.5" "${imgui_SOURCE_DIR}/LICENSE.txt")
  hotvane_append_notice("Droid Sans (font)" "${PROJECT_SOURCE_DIR}/packaging/licenses/droid-sans.txt")
  hotvane_append_notice("Cousine (font)" "${PROJECT_SOURCE_DIR}/packaging/licenses/cousine.txt")
  FetchContent_GetProperties(sdl2)
  if(sdl2_POPULATED)
    hotvane_append_notice("SDL 2.30.9" "${sdl2_SOURCE_DIR}/LICENSE.txt")
  endif()
endif()
if(WIN32)
  hotvane_append_notice("Microsoft redistributable files"
    "${PROJECT_SOURCE_DIR}/packaging/licenses/microsoft-redistributables.txt")
else()
  hotvane_append_notice("System libraries"
    "${PROJECT_SOURCE_DIR}/packaging/licenses/system-libraries-linux.txt")
endif()
file(WRITE ${PROJECT_BINARY_DIR}/THIRD_PARTY_NOTICES.txt "${_notices}")
install(FILES ${PROJECT_BINARY_DIR}/THIRD_PARTY_NOTICES.txt DESTINATION . COMPONENT app)

# packaging/EULA.txt is a draft until its [[placeholders]] are filled in; a draft is never put into a package.
set(HOTVANE_EULA "${PROJECT_SOURCE_DIR}/packaging/EULA.txt")
set(_eula_final OFF)
if(EXISTS "${HOTVANE_EULA}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${HOTVANE_EULA}")
  file(READ "${HOTVANE_EULA}" _eula)
  string(FIND "${_eula}" "[[" _placeholder)
  if(_placeholder EQUAL -1)
    set(_eula_final ON)
    install(FILES "${HOTVANE_EULA}" DESTINATION . COMPONENT app)
  endif()
endif()

# --- Documentation ----------------------------------------------------------------------------------------------
# HTML when Python 3 with the "markdown" package is there (the release build), else nothing but the web links in
# the program.
option(HOTVANE_REQUIRE_DOCS "Fail the configure step when the HTML documentation cannot be built" OFF)
find_package(Python3 QUIET COMPONENTS Interpreter)
set(_have_markdown 1)
if(Python3_FOUND)
  execute_process(COMMAND ${Python3_EXECUTABLE} -c "import markdown" RESULT_VARIABLE _have_markdown
    OUTPUT_QUIET ERROR_QUIET)
endif()
if(_have_markdown EQUAL 0)
  set(_doc_dir ${PROJECT_BINARY_DIR}/product-docs)
  add_custom_command(OUTPUT ${_doc_dir}/index.html
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/packaging/docs/build_docs.py
      --source ${PROJECT_SOURCE_DIR} --out ${_doc_dir} --version ${PROJECT_VERSION}
    DEPENDS packaging/docs/build_docs.py docs/getting-started.md docs/viewer-guide.md docs/engine-integration.md
      apps/cli/README.md apps/agent/README.md apps/agent/LINUX.md apps/report/README.md apps/testbed/README.md
    COMMENT "Building the HTML documentation" VERBATIM)
  add_custom_target(hotvane_product_docs ALL DEPENDS ${_doc_dir}/index.html)
  install(DIRECTORY ${_doc_dir}/ DESTINATION docs COMPONENT app)
elseif(HOTVANE_REQUIRE_DOCS)
  message(FATAL_ERROR "HOTVANE_REQUIRE_DOCS needs Python 3 with the 'markdown' package")
else()
  message(STATUS "HTML documentation: skipped (Python 3 with the 'markdown' package not found)")
endif()

# --- Linux desktop integration (.deb) ---------------------------------------------------------------------------
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  install(PROGRAMS packaging/linux/hotvane-enable-capture DESTINATION bin COMPONENT app)
  install(FILES packaging/linux/hotvane-viewer.desktop DESTINATION /usr/share/applications
    RENAME hotvane.desktop COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  install(FILES packaging/linux/hotvane-mime.xml DESTINATION /usr/share/mime/packages
    RENAME hotvane.xml COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  install(FILES packaging/linux/hotvane.policy DESTINATION /usr/share/polkit-1/actions
    RENAME hotvane.profiler.policy COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  install(FILES packaging/icon/hotvane-256.png DESTINATION /usr/share/icons/hicolor/256x256/apps
    RENAME hotvane.png COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  install(FILES packaging/icon/hotvane-64.png DESTINATION /usr/share/icons/hicolor/64x64/apps
    RENAME hotvane.png COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  install(FILES packaging/icon/hotvane.svg DESTINATION /usr/share/icons/hicolor/scalable/apps
    RENAME hotvane.svg COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  # What Debian expects in /usr/share/doc/<package>.
  string(TIMESTAMP _year "%Y" UTC)
  file(WRITE ${PROJECT_BINARY_DIR}/debian-doc/copyright
    "Copyright ${_year} ${HOTVANE_VENDOR}. Commercial software; the licence is /opt/hotvane/EULA.txt.\n"
    "Third-party software in this package: /opt/hotvane/THIRD_PARTY_NOTICES.txt.\n")
  string(TIMESTAMP _date "%a, %d %b %Y 00:00:00 +0000" UTC)
  file(WRITE ${PROJECT_BINARY_DIR}/debian-doc/changelog
    "hotvane (${PROJECT_VERSION}) stable; urgency=medium\n\n  * Release ${PROJECT_VERSION}.\n\n"
    " -- ${HOTVANE_VENDOR} <${HOTVANE_SUPPORT_CONTACT}>  ${_date}\n")
  find_program(HOTVANE_GZIP gzip REQUIRED)
  execute_process(COMMAND ${HOTVANE_GZIP} -9nf ${PROJECT_BINARY_DIR}/debian-doc/changelog COMMAND_ERROR_IS_FATAL ANY)
  install(FILES ${PROJECT_BINARY_DIR}/debian-doc/copyright ${PROJECT_BINARY_DIR}/debian-doc/changelog.gz
    DESTINATION /usr/share/doc/hotvane COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  set(_link_dir ${PROJECT_BINARY_DIR}/links)
  file(MAKE_DIRECTORY ${_link_dir})
  foreach(p IN LISTS _programs ITEMS hotvane-testbed hotvane-enable-capture)
    file(CREATE_LINK /opt/hotvane/bin/${p} ${_link_dir}/${p} SYMBOLIC)
    install(FILES ${_link_dir}/${p} DESTINATION /usr/bin COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  endforeach()
endif()

# --- CPack ------------------------------------------------------------------------------------------------------
set(CPACK_PACKAGE_NAME "hotvane")
set(CPACK_PACKAGE_VENDOR "${HOTVANE_VENDOR}")
set(CPACK_PACKAGE_CONTACT "${HOTVANE_VENDOR} <${HOTVANE_SUPPORT_CONTACT}>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "CPU profiler for C++ programs")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "Hotvane")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_VERBATIM_VARIABLES ON)
set(CPACK_MONOLITHIC_INSTALL ON)
set(CPACK_STRIP_FILES ON)
set(CPACK_PACKAGE_CHECKSUM SHA256)
set(CPACK_INSTALL_CMAKE_PROJECTS
  "${PROJECT_BINARY_DIR};hotvane;app;/;${PROJECT_BINARY_DIR};hotvane;sdk;/")
set(CPACK_PROJECT_CONFIG_FILE ${PROJECT_BINARY_DIR}/CPackProjectConfig.cmake)
configure_file(${PROJECT_SOURCE_DIR}/packaging/CPackProjectConfig.cmake.in ${CPACK_PROJECT_CONFIG_FILE} @ONLY)
if(_eula_final)
  set(CPACK_RESOURCE_FILE_LICENSE "${HOTVANE_EULA}")
endif()

if(WIN32)
  set(CPACK_GENERATOR "NSIS;ZIP")
  set(CPACK_PACKAGE_FILE_NAME "hotvane-${PROJECT_VERSION}-windows-x64")
  set(CPACK_NSIS_PACKAGE_NAME "Hotvane ${PROJECT_VERSION}")
  set(CPACK_NSIS_DISPLAY_NAME "Hotvane ${PROJECT_VERSION}")
  set(CPACK_NSIS_MUI_ICON "${PROJECT_SOURCE_DIR}/packaging/icon/hotvane.ico")
  set(CPACK_NSIS_MUI_UNIICON "${PROJECT_SOURCE_DIR}/packaging/icon/hotvane.ico")
  set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\hotvane-viewer.exe")
  set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
  set(CPACK_NSIS_MODIFY_PATH ON)
  if(HOTVANE_SUPPORT_CONTACT)
    set(CPACK_NSIS_CONTACT "${HOTVANE_SUPPORT_CONTACT}")
  endif()
  set(CPACK_PACKAGE_EXECUTABLES "hotvane-viewer;Hotvane")
  # .hotvane files open in the viewer.
  set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS [[
  WriteRegStr HKLM "Software\Classes\.hotvane" "" "Hotvane.Trace"
  WriteRegStr HKLM "Software\Classes\Hotvane.Trace" "" "Hotvane trace"
  WriteRegStr HKLM "Software\Classes\Hotvane.Trace\DefaultIcon" "" "$INSTDIR\bin\hotvane-viewer.exe,0"
  WriteRegStr HKLM "Software\Classes\Hotvane.Trace\shell\open\command" "" '"$INSTDIR\bin\hotvane-viewer.exe" "%1"'
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
]])
  set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS [[
  DeleteRegKey HKLM "Software\Classes\Hotvane.Trace"
  DeleteRegValue HKLM "Software\Classes\.hotvane" ""
  DeleteRegKey /ifempty HKLM "Software\Classes\.hotvane"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
]])
else()
  set(CPACK_GENERATOR "DEB;TGZ")
  set(CPACK_PACKAGE_FILE_NAME "hotvane-${PROJECT_VERSION}-linux-x86_64")
  set(CPACK_DEBIAN_PACKAGE_SECTION "devel")
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "pkexec, libcap2-bin")
  set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION ON)
  set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
    "${PROJECT_SOURCE_DIR}/packaging/linux/postinst;${PROJECT_SOURCE_DIR}/packaging/linux/postrm")
  string(CONCAT CPACK_DEBIAN_PACKAGE_DESCRIPTION
    "Samples C++ programs from the kernel and shows when each thread runs,\n"
    "when it waits and why. Contains a timeline viewer, a command line tool,\n"
    "a report tool for continuous integration and an instrumentation SDK.")
endif()
include(CPack)
