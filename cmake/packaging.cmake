# Install rules and installers. `cmake --install` and CPack put this tree under the prefix:
#   bin/      the programs (Windows: with msdia140.dll and the Visual C++ runtime)
#   sdk/      include/, lib/ (Windows: bin/ too) and lib/cmake/TachyonSDK for find_package(TachyonSDK)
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

set(_programs tachyon-agent tachyon-cli tachyon-report)
if(TARGET tachyon-viewer)
  list(APPEND _programs tachyon-viewer)
endif()
install(TARGETS ${_programs} RUNTIME DESTINATION bin COMPONENT app)
# The demo workload keeps its symbols (install(PROGRAMS) does not strip): it is there to be profiled.
install(PROGRAMS $<TARGET_FILE:tachyon-testbed> DESTINATION bin COMPONENT app)
if(MSVC)
  install(FILES $<TARGET_PDB_FILE:tachyon-testbed> DESTINATION bin COMPONENT app)
endif()

if(WIN32)
  if(TACHYON_ENABLE_DIA)
    tachyon_find_dia_sdk()
    install(FILES "${TACHYON_DIA_DLL}" DESTINATION bin COMPONENT app)
  endif()
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION bin)
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT app)
  include(InstallRequiredSystemLibraries)
endif()

if(TARGET tachyon_fixtures)
  install(FILES ${TACHYON_GENERATED_FIXTURE_DIR}/frames.tachyon DESTINATION samples RENAME frame-hitch.tachyon
    COMPONENT app)
  install(FILES ${TACHYON_GENERATED_FIXTURE_DIR}/frames.symbols.json DESTINATION samples
    RENAME frame-hitch.symbols.json COMPONENT app)
endif()

# --- SDK ------------------------------------------------------------------------------------------------------
set_target_properties(tachyon_sdk PROPERTIES EXPORT_NAME sdk)
set_target_properties(tachyon_sdk_shared PROPERTIES EXPORT_NAME sdk_shared)
install(TARGETS tachyon_sdk tachyon_sdk_shared EXPORT TachyonSDKTargets
  RUNTIME DESTINATION sdk/bin COMPONENT sdk
  LIBRARY DESTINATION sdk/lib COMPONENT sdk
  ARCHIVE DESTINATION sdk/lib COMPONENT sdk
  INCLUDES DESTINATION sdk/include)
install(DIRECTORY sdk/include/tachyon DESTINATION sdk/include COMPONENT sdk)
install(FILES sdk/examples/engine_hooks_example.cpp sdk/examples/dynamic_load_example.cpp
  DESTINATION sdk/examples COMPONENT sdk)
install(EXPORT TachyonSDKTargets NAMESPACE tachyon:: DESTINATION sdk/lib/cmake/TachyonSDK COMPONENT sdk)
configure_package_config_file(sdk/TachyonSDKConfig.cmake.in ${PROJECT_BINARY_DIR}/TachyonSDKConfig.cmake
  INSTALL_DESTINATION sdk/lib/cmake/TachyonSDK)
write_basic_package_version_file(${PROJECT_BINARY_DIR}/TachyonSDKConfigVersion.cmake
  COMPATIBILITY SameMajorVersion)
install(FILES ${PROJECT_BINARY_DIR}/TachyonSDKConfig.cmake ${PROJECT_BINARY_DIR}/TachyonSDKConfigVersion.cmake
  DESTINATION sdk/lib/cmake/TachyonSDK COMPONENT sdk)

# --- Licence texts ----------------------------------------------------------------------------------------------
set(_notices "Tachyon contains or uses the third-party software listed here.\n")
function(tachyon_append_notice title file)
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
tachyon_append_notice("fmt 10.2.1" "${fmt_SOURCE_DIR}/LICENSE")
tachyon_append_notice("JSON for Modern C++ 3.11.3" "${nlohmann_json_SOURCE_DIR}/LICENSE.MIT")
tachyon_append_notice("Zstandard 1.5.6" "${zstd_SOURCE_DIR}/LICENSE")
tachyon_append_notice("xxHash 0.8.2" "${xxhash_SOURCE_DIR}/LICENSE")
tachyon_append_notice("Zydis 4.1.0 and Zycore" "${PROJECT_SOURCE_DIR}/packaging/licenses/zydis.txt")
if(TARGET tachyon-viewer)
  FetchContent_GetProperties(imgui)
  tachyon_append_notice("Dear ImGui 1.91.5" "${imgui_SOURCE_DIR}/LICENSE.txt")
  tachyon_append_notice("Droid Sans (font)" "${PROJECT_SOURCE_DIR}/packaging/licenses/droid-sans.txt")
  tachyon_append_notice("Cousine (font)" "${PROJECT_SOURCE_DIR}/packaging/licenses/cousine.txt")
  FetchContent_GetProperties(sdl2)
  if(sdl2_POPULATED)
    tachyon_append_notice("SDL 2.30.9" "${sdl2_SOURCE_DIR}/LICENSE.txt")
  endif()
endif()
if(WIN32)
  tachyon_append_notice("Microsoft redistributable files"
    "${PROJECT_SOURCE_DIR}/packaging/licenses/microsoft-redistributables.txt")
else()
  tachyon_append_notice("System libraries"
    "${PROJECT_SOURCE_DIR}/packaging/licenses/system-libraries-linux.txt")
endif()
file(WRITE ${PROJECT_BINARY_DIR}/THIRD_PARTY_NOTICES.txt "${_notices}")
install(FILES ${PROJECT_BINARY_DIR}/THIRD_PARTY_NOTICES.txt DESTINATION . COMPONENT app)

# packaging/EULA.txt is a draft until its [[placeholders]] are filled in; a draft is never put into a package.
set(TACHYON_EULA "${PROJECT_SOURCE_DIR}/packaging/EULA.txt")
set(_eula_final OFF)
if(EXISTS "${TACHYON_EULA}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${TACHYON_EULA}")
  file(READ "${TACHYON_EULA}" _eula)
  string(FIND "${_eula}" "[[" _placeholder)
  if(_placeholder EQUAL -1)
    set(_eula_final ON)
    install(FILES "${TACHYON_EULA}" DESTINATION . COMPONENT app)
  endif()
endif()

# --- Documentation ----------------------------------------------------------------------------------------------
# HTML when Python 3 with the "markdown" package is there (the release build), else nothing but the web links in
# the program.
option(TACHYON_REQUIRE_DOCS "Fail the configure step when the HTML documentation cannot be built" OFF)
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
  add_custom_target(tachyon_product_docs ALL DEPENDS ${_doc_dir}/index.html)
  install(DIRECTORY ${_doc_dir}/ DESTINATION docs COMPONENT app)
elseif(TACHYON_REQUIRE_DOCS)
  message(FATAL_ERROR "TACHYON_REQUIRE_DOCS needs Python 3 with the 'markdown' package")
else()
  message(STATUS "HTML documentation: skipped (Python 3 with the 'markdown' package not found)")
endif()

# --- Linux desktop integration (.deb) ---------------------------------------------------------------------------
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  install(PROGRAMS packaging/linux/tachyon-enable-capture DESTINATION bin COMPONENT app)
  install(FILES packaging/linux/tachyon-viewer.desktop DESTINATION /usr/share/applications
    RENAME tachyon-profiler.desktop COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  install(FILES packaging/linux/tachyon-profiler-mime.xml DESTINATION /usr/share/mime/packages
    RENAME tachyon-profiler.xml COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  install(FILES packaging/linux/tachyon-profiler.policy DESTINATION /usr/share/polkit-1/actions
    RENAME tachyon.profiler.policy COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  install(FILES packaging/icon/tachyon-256.png DESTINATION /usr/share/icons/hicolor/256x256/apps
    RENAME tachyon-profiler.png COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  install(FILES packaging/icon/tachyon-64.png DESTINATION /usr/share/icons/hicolor/64x64/apps
    RENAME tachyon-profiler.png COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  install(FILES packaging/icon/tachyon.svg DESTINATION /usr/share/icons/hicolor/scalable/apps
    RENAME tachyon-profiler.svg COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  # What Debian expects in /usr/share/doc/<package>.
  string(TIMESTAMP _year "%Y" UTC)
  file(WRITE ${PROJECT_BINARY_DIR}/debian-doc/copyright
    "Copyright ${_year} ${TACHYON_VENDOR}. Commercial software; the licence is /opt/tachyon-profiler/EULA.txt.\n"
    "Third-party software in this package: /opt/tachyon-profiler/THIRD_PARTY_NOTICES.txt.\n")
  string(TIMESTAMP _date "%a, %d %b %Y 00:00:00 +0000" UTC)
  file(WRITE ${PROJECT_BINARY_DIR}/debian-doc/changelog
    "tachyon-profiler (${PROJECT_VERSION}) stable; urgency=medium\n\n  * Release ${PROJECT_VERSION}.\n\n"
    " -- ${TACHYON_VENDOR} <${TACHYON_SUPPORT_CONTACT}>  ${_date}\n")
  find_program(TACHYON_GZIP gzip REQUIRED)
  execute_process(COMMAND ${TACHYON_GZIP} -9nf ${PROJECT_BINARY_DIR}/debian-doc/changelog COMMAND_ERROR_IS_FATAL ANY)
  install(FILES ${PROJECT_BINARY_DIR}/debian-doc/copyright ${PROJECT_BINARY_DIR}/debian-doc/changelog.gz
    DESTINATION /usr/share/doc/tachyon-profiler COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  set(_link_dir ${PROJECT_BINARY_DIR}/links)
  file(MAKE_DIRECTORY ${_link_dir})
  foreach(p IN LISTS _programs ITEMS tachyon-testbed tachyon-enable-capture)
    file(CREATE_LINK /opt/tachyon-profiler/bin/${p} ${_link_dir}/${p} SYMBOLIC)
    install(FILES ${_link_dir}/${p} DESTINATION /usr/bin COMPONENT linux_desktop EXCLUDE_FROM_ALL)
  endforeach()
endif()

# --- CPack ------------------------------------------------------------------------------------------------------
set(CPACK_PACKAGE_NAME "tachyon-profiler")  # Debian already has an unrelated "tachyon" (a ray tracer)
set(CPACK_PACKAGE_VENDOR "${TACHYON_VENDOR}")
set(CPACK_PACKAGE_CONTACT "${TACHYON_VENDOR} <${TACHYON_SUPPORT_CONTACT}>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "CPU profiler for C++ programs")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "Tachyon")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_VERBATIM_VARIABLES ON)
set(CPACK_MONOLITHIC_INSTALL ON)
set(CPACK_STRIP_FILES ON)
set(CPACK_PACKAGE_CHECKSUM SHA256)
set(CPACK_INSTALL_CMAKE_PROJECTS
  "${PROJECT_BINARY_DIR};tachyon;app;/;${PROJECT_BINARY_DIR};tachyon;sdk;/")
set(CPACK_PROJECT_CONFIG_FILE ${PROJECT_BINARY_DIR}/CPackProjectConfig.cmake)
configure_file(${PROJECT_SOURCE_DIR}/packaging/CPackProjectConfig.cmake.in ${CPACK_PROJECT_CONFIG_FILE} @ONLY)
if(_eula_final)
  set(CPACK_RESOURCE_FILE_LICENSE "${TACHYON_EULA}")
endif()

if(WIN32)
  set(CPACK_GENERATOR "NSIS;ZIP")
  set(CPACK_PACKAGE_FILE_NAME "tachyon-${PROJECT_VERSION}-windows-x64")
  set(CPACK_NSIS_PACKAGE_NAME "Tachyon ${PROJECT_VERSION}")
  set(CPACK_NSIS_DISPLAY_NAME "Tachyon ${PROJECT_VERSION}")
  set(CPACK_NSIS_MUI_ICON "${PROJECT_SOURCE_DIR}/packaging/icon/tachyon.ico")
  set(CPACK_NSIS_MUI_UNIICON "${PROJECT_SOURCE_DIR}/packaging/icon/tachyon.ico")
  set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\tachyon-viewer.exe")
  set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
  set(CPACK_NSIS_MODIFY_PATH ON)
  if(TACHYON_SUPPORT_CONTACT)
    set(CPACK_NSIS_CONTACT "${TACHYON_SUPPORT_CONTACT}")
  endif()
  set(CPACK_PACKAGE_EXECUTABLES "tachyon-viewer;Tachyon")
  # .tachyon files open in the viewer.
  set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS [[
  WriteRegStr HKLM "Software\Classes\.tachyon" "" "Tachyon.Trace"
  WriteRegStr HKLM "Software\Classes\Tachyon.Trace" "" "Tachyon trace"
  WriteRegStr HKLM "Software\Classes\Tachyon.Trace\DefaultIcon" "" "$INSTDIR\bin\tachyon-viewer.exe,0"
  WriteRegStr HKLM "Software\Classes\Tachyon.Trace\shell\open\command" "" '"$INSTDIR\bin\tachyon-viewer.exe" "%1"'
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
]])
  set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS [[
  DeleteRegKey HKLM "Software\Classes\Tachyon.Trace"
  DeleteRegValue HKLM "Software\Classes\.tachyon" ""
  DeleteRegKey /ifempty HKLM "Software\Classes\.tachyon"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
]])
else()
  set(CPACK_GENERATOR "DEB;TGZ")
  set(CPACK_PACKAGE_FILE_NAME "tachyon-${PROJECT_VERSION}-linux-x86_64")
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
