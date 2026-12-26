cmake_minimum_required(VERSION 3.25)
project(SodaBox LANGUAGES C CXX RC)
if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
 message(FATAL_ERROR "Use x64 MSVC")
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
# Older CMake releases still map C++23 to /std:c++latest on newer MSVC.
if(MSVC_VERSION GREATER_EQUAL 1952)
  set(CMAKE_CXX23_STANDARD_COMPILE_OPTION "-std:c++23")
  set(CMAKE_CXX23_EXTENSION_COMPILE_OPTION "-std:c++23")
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_library(sqlite STATIC third_party/sqlite3.c)
target_compile_definitions(sqlite PRIVATE SQLITE_OMIT_LOAD_EXTENSION SQLITE_OMIT_DEPRECATED SQLITE_DQS=0)
# Favor size for SQLite and the QR decoder.
string(REPLACE "/O2" "/O1" CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}")
add_library(core STATIC src/data_dir.cpp src/ui.cpp src/icons.cpp src/input.cpp src/panels.cpp src/files.cpp src/image.cpp src/history.cpp src/snip.cpp src/viewer.cpp src/startup.cpp)
target_include_directories(core PUBLIC src third_party)
target_compile_definitions(core PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_compile_options(core PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/EHsc>")
target_link_libraries(core PUBLIC sqlite imm32 d2d1 dwrite windowscodecs dwmapi shell32 ole32 oleaut32 taskschd advapi32 shlwapi)
# rc.exe does not reliably report includes to Ninja on localized systems.
set_source_files_properties(src/app.rc src/rapid.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/release.h")
set_source_files_properties(src/game_assets.rc PROPERTIES OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/release.h;${CMAKE_CURRENT_SOURCE_DIR}/docs/gba-filters.txt")
set_property(SOURCE src/app.rc APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/remote/client/index.html")
add_executable(SodaBox WIN32 src/main.cpp src/app.rc)
target_link_libraries(SodaBox PRIVATE core)
target_link_options(SodaBox PRIVATE /MANIFEST:EMBED "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'" "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/src/app.manifest" /OPT:REF /OPT:ICF)
add_executable(RapidGBA WIN32 src/gba_main.cpp src/rapid.rc src/game_assets.rc)
target_link_libraries(RapidGBA PRIVATE gba_runtime)
target_link_options(RapidGBA PRIVATE /MANIFEST:EMBED "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'" "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/src/app.manifest" /OPT:REF /OPT:ICF)
# Some localized MSVC installations emit a different /showIncludes prefix.
file(GLOB litebox_headers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")
file(GLOB litebox_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
set_source_files_properties(${litebox_sources} tests/checks.cpp tests/probe.cpp PROPERTIES OBJECT_DEPENDS "${litebox_headers}")
set_source_files_properties(tests/windows.cpp tests/clipboard.cpp PROPERTIES OBJECT_DEPENDS "${litebox_headers};${litebox_sources}")
set_property(SOURCE src/panels.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/release.h")
enable_testing()
add_executable(checks tests/checks.cpp src/app.rc)
target_link_libraries(checks PRIVATE gba_runtime)
add_dependencies(checks SodaBox RapidGBA)
add_test(NAME native COMMAND checks)
add_test(NAME game_panels COMMAND checks --game-panels)
set_tests_properties(game_panels PROPERTIES TIMEOUT 20 RUN_SERIAL TRUE)
add_executable(clipboard_checks tests/clipboard.cpp src/app.rc)
target_link_libraries(clipboard_checks PRIVATE core)
add_test(NAME clipboard COMMAND clipboard_checks)
set_tests_properties(clipboard PROPERTIES TIMEOUT 12 SKIP_RETURN_CODE 77)
add_executable(window_checks tests/windows.cpp src/app.rc src/game_assets.rc)
target_link_libraries(window_checks PRIVATE gba_runtime)
add_test(NAME windows COMMAND window_checks)
set_tests_properties(windows PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)
add_executable(tray_probe src/main.cpp tests/probe.cpp src/app.rc)
target_compile_definitions(tray_probe PRIVATE LITEBOX_PROBE)
target_link_libraries(tray_probe PRIVATE core)
add_test(NAME idle COMMAND tray_probe)
set_tests_properties(idle PROPERTIES TIMEOUT 12 SKIP_RETURN_CODE 77)
add_library(qrcode STATIC third_party/qrcodegen.cpp)
target_sources(core PRIVATE src/bili.cpp src/batch.cpp src/media.cpp src/downloader.cpp src/usb.cpp src/usb_window.cpp)
target_link_libraries(core PUBLIC qrcode winhttp secur32 crypt32 runtimeobject mfplat mfreadwrite mfuuid wbemuuid)
add_library(quirc STATIC third_party/quirc/quirc.c third_party/quirc/decode.c third_party/quirc/identify.c third_party/quirc/version_db.c)
target_sources(core PRIVATE src/otp.cpp src/otp_camera.cpp src/otp_window.cpp)
target_link_libraries(core PUBLIC bcrypt quirc mf)
add_subdirectory(third_party/mgba)
target_sources(core PRIVATE src/download_update.cpp src/apk_share.cpp)
add_library(gba_runtime STATIC src/cheats.cpp src/macros.cpp src/cheat_gba.c src/gba_movie.cpp src/gba_cable.c src/gba_link.cpp src/gba.cpp src/rom_download.cpp src/rom_share.cpp src/gba_filters.cpp src/gba_window.cpp)
set_target_properties(gba_runtime PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_link_libraries(gba_runtime PUBLIC core mgba PRIVATE yuv)
target_link_libraries(core PUBLIC winmm)
add_executable(link_checks tests/link.cpp)
target_link_libraries(link_checks PRIVATE gba_runtime)
add_test(NAME gba_link COMMAND link_checks)
set_tests_properties(gba_link PROPERTIES TIMEOUT 30)
add_subdirectory(flash)
target_link_libraries(core PUBLIC castcore ws2_32)
target_sources(core PRIVATE src/cast.cpp src/meeting.cpp)
# Defer cast-only direct imports until the first API call.
target_link_libraries(core PUBLIC delayimp)
foreach(app SodaBox tray_probe window_checks)
  target_link_options(${app} PRIVATE /DELAYLOAD:WS2_32.dll /DELAYLOAD:IPHLPAPI.dll /DELAYLOAD:d3d11.dll /DELAYLOAD:dxgi.dll)
endforeach()

add_subdirectory(compression EXCLUDE_FROM_ALL)
target_link_libraries(core PRIVATE archive_static)
target_link_libraries(gba_runtime PRIVATE archive_static)
target_link_libraries(window_checks PRIVATE archive_static)
target_include_directories(core SYSTEM PRIVATE "${CMAKE_BINARY_DIR}/soda-sdk/CPP")
target_sources(core PRIVATE src/locked.cpp src/pack.cpp src/pack_shell.cpp src/pack_window.cpp)
add_executable(pack_checks tests/pack.cpp)
target_link_libraries(pack_checks PRIVATE core archive_static)
add_test(NAME compression COMMAND pack_checks)
target_sources(core PRIVATE src/menus.cpp src/menu_window.cpp)
target_sources(core PRIVATE src/modern_menus.cpp)
add_executable(ArchiveMenu WIN32 shell/command.cpp)
target_compile_definitions(ArchiveMenu PRIVATE UNICODE _UNICODE NOMINMAX)
target_compile_options(ArchiveMenu PRIVATE /utf-8 /EHsc)
target_link_libraries(ArchiveMenu PRIVATE shlwapi shell32 ole32 advapi32)
add_test(NAME explorer_command COMMAND ArchiveMenu --check)
find_program(MAKEAPPX makeappx REQUIRED)
set(menu_package "${CMAKE_CURRENT_BINARY_DIR}/ArchiveMenu.msix")
add_custom_command(OUTPUT "${menu_package}"
 COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/shell/package.ps1" "$<TARGET_FILE:ArchiveMenu>" "${menu_package}" "${MAKEAPPX}"
 DEPENDS ArchiveMenu shell/package.ps1 shell/AppxManifest.xml src/lite.ico VERBATIM)
add_executable(MarkdownMenu WIN32 shell/markdown.cpp)
target_compile_definitions(MarkdownMenu PRIVATE UNICODE _UNICODE NOMINMAX)
target_compile_options(MarkdownMenu PRIVATE /utf-8 /EHsc)
target_link_libraries(MarkdownMenu PRIVATE shlwapi shell32 ole32 advapi32)
add_test(NAME markdown_command COMMAND MarkdownMenu --check)
set(md_package "${CMAKE_CURRENT_BINARY_DIR}/MarkdownMenu.msix")
add_custom_command(OUTPUT "${md_package}"
 COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/shell/package.ps1" "$<TARGET_FILE:MarkdownMenu>" "${md_package}" "${MAKEAPPX}" MarkdownManifest.xml
 DEPENDS MarkdownMenu shell/package.ps1 shell/MarkdownManifest.xml src/lite.ico VERBATIM)
set(md_document "${CMAKE_CURRENT_BINARY_DIR}/MarkdownDocument.msix")
add_custom_command(OUTPUT "${md_document}"
 COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/shell/package.ps1" "$<TARGET_FILE:MarkdownMenu>" "${md_document}" "${MAKEAPPX}" MarkdownDocument.xml
 DEPENDS MarkdownMenu shell/package.ps1 shell/MarkdownDocument.xml src/lite.ico VERBATIM)
set(md_view "${CMAKE_CURRENT_BINARY_DIR}/MarkdownView.msix")
add_custom_command(OUTPUT "${md_view}"
 COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/shell/package.ps1" "$<TARGET_FILE:MarkdownMenu>" "${md_view}" "${MAKEAPPX}" MarkdownView.xml
 DEPENDS MarkdownMenu shell/package.ps1 shell/MarkdownView.xml src/lite.ico VERBATIM)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/menu.rc.in" "106 RCDATA \"${menu_package}\"\n108 RCDATA \"${md_package}\"\n109 RCDATA \"${md_document}\"\n110 RCDATA \"${md_view}\"\n")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/menu.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/menu.rc" COPYONLY)
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/menu.rc" PROPERTIES OBJECT_DEPENDS "${menu_package};${md_package};${md_document};${md_view}")
target_sources(SodaBox PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/menu.rc" "${menu_package}" "${md_package}" "${md_document}" "${md_view}")
target_sources(core PRIVATE src/menu_install.cpp)
target_sources(core PRIVATE src/launcher.cpp src/bindings.cpp src/tiers.cpp)
target_sources(core PRIVATE src/programs.cpp)

# Local Markdown preview. Pin build inputs and embed the renderer in the EXE.
include(FetchContent)
FetchContent_Declare(note_web SOURCE_SUBDIR unused DOWNLOAD_NAME web.zip
 URL https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.3537.50/microsoft.web.webview2.1.0.3537.50.nupkg
 URL_HASH SHA256=5EA526BBD728ADDA0DA4D31219267E96460494A427E4894C4E09D9F320F4B9AA)
FetchContent_Declare(note_md SOURCE_SUBDIR unused
 URL https://registry.npmjs.org/markdown-it/-/markdown-it-14.1.1.tgz
 URL_HASH SHA256=26AE94D662CC6CCFDE9A36660E281FED0E363470FF7E532127A313D7A4437F15)
FetchContent_Declare(note_math SOURCE_SUBDIR unused
 URL https://registry.npmjs.org/katex/-/katex-0.16.28.tgz
 URL_HASH SHA256=BD5BA27F5080A92011BFD8B575125432C9CBE7FDDA84CC3305C8323AF22A3AA3)
FetchContent_MakeAvailable(note_web note_md note_math)
foreach(lib md math)
 file(READ "${note_${lib}_SOURCE_DIR}/LICENSE" ${lib}_license)
endforeach()
file(READ "${note_md_SOURCE_DIR}/dist/markdown-it.min.js" markdown)
file(READ "${note_math_SOURCE_DIR}/dist/katex.min.js" katex)
configure_file(src/preview.html preview.html @ONLY)
set(preview_rc "${CMAKE_CURRENT_BINARY_DIR}/preview.rc")
file(WRITE "${preview_rc}" "107 RCDATA \"${CMAKE_CURRENT_BINARY_DIR}/preview.html\"\n")
set_source_files_properties("${preview_rc}" PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/preview.html")
foreach(app SodaBox window_checks)
 target_sources(${app} PRIVATE "${preview_rc}")
endforeach()
set(web_sdk "${note_web_SOURCE_DIR}/build/native")
set_source_files_properties(src/meeting.cpp src/preview.cpp tests/windows.cpp PROPERTIES INCLUDE_DIRECTORIES "${web_sdk}/include")
target_link_libraries(core PRIVATE "${web_sdk}/x64/WebView2LoaderStatic.lib" version)
target_sources(core PRIVATE src/notes.cpp src/note_types.cpp src/editor_defaults.cpp src/preview.cpp)

find_program(NODE_EXECUTABLE node)
if(NODE_EXECUTABLE)
 add_test(NAME markdown COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/preview.cjs" "${CMAKE_CURRENT_BINARY_DIR}/preview.html")
endif()

if("$ENV{LITEBOX_TEST_PREVIEW}" STREQUAL "1")
 add_test(NAME webview COMMAND window_checks --preview)
 add_test(NAME meeting COMMAND window_checks --meeting)
 set_tests_properties(webview meeting PROPERTIES TIMEOUT 40)
endif()
target_sources(core PRIVATE src/git.cpp src/git_window.cpp src/network.cpp)
target_link_libraries(core PRIVATE iphlpapi)
add_executable(git_checks tests/git.cpp)
target_link_libraries(git_checks PRIVATE core)
add_test(NAME git COMMAND git_checks)
set_tests_properties(git PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
target_sources(core PRIVATE src/record.cpp src/record_window.cpp src/video_compress.cpp)
target_link_libraries(core PRIVATE yuv shcore)
add_executable(record_checks tests/record.cpp)
target_link_libraries(record_checks PRIVATE gba_runtime yuv)
add_test(NAME recording COMMAND record_checks)
set_tests_properties(recording PROPERTIES TIMEOUT 30)

add_executable(file_peer EXCLUDE_FROM_ALL tests/file_peer.cpp)
target_link_libraries(file_peer PRIVATE core)

# The all-in-one player uses the same native window and rendering library.
set(soda "${CMAKE_CURRENT_SOURCE_DIR}/nds")
add_library(soda_native STATIC EXCLUDE_FROM_ALL ${soda}/player.cpp ${soda}/files.cpp ${soda}/network.cpp)
target_include_directories(soda_native PRIVATE ${soda}/../../android-nds/app/src/main/cpp)
target_link_libraries(soda_native PUBLIC gba_runtime archive_static xinput winmm opengl32 winhttp crypt32 bcrypt ws2_32 iphlpapi shlwapi)
set_source_files_properties(${soda}/library.cpp PROPERTIES OBJECT_DEPENDS "${soda}/version.h")
set_source_files_properties(${soda}/soda.rc PROPERTIES OBJECT_DEPENDS "${soda}/version.h;${soda}/build/platforms.txt;${soda}/build/runtime.zip;${soda}/controller.ico")
foreach(product Soda SodaChecks)
  add_executable(${product} WIN32 EXCLUDE_FROM_ALL ${soda}/main.cpp ${soda}/library.cpp ${soda}/soda.rc src/game_assets.rc)
  target_include_directories(${product} PRIVATE ${soda})
  target_link_libraries(${product} PRIVATE soda_native)
endforeach()
target_link_options(Soda PRIVATE /MANIFEST:EMBED "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'" "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/src/app.manifest" /OPT:REF /OPT:ICF)
target_compile_definitions(SodaChecks PRIVATE SODA_CHECKS)

# 六个应用共用一个输出目录。可用 -DSODA_OUTPUT_DIR=<路径> 覆盖。
set(SODA_OUTPUT_DIR "E:/Soda" CACHE PATH "六个应用的统一输出目录")
# 复制即可，构建目录仍保留原始目标文件，测试脚本继续按 build 路径读取。
function(soda_publish target name)
  # Run even for an incremental build that skips linking.
  add_custom_target(stop_${target}
    COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass -File
      "${CMAKE_CURRENT_SOURCE_DIR}/stop-product.ps1"
      "${CMAKE_CURRENT_BINARY_DIR}/${target}.exe" "${SODA_OUTPUT_DIR}/${name}"
    VERBATIM)
  add_dependencies(${target} stop_${target})
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${SODA_OUTPUT_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:${target}>" "${SODA_OUTPUT_DIR}/${name}"
    COMMENT "输出 ${name} 到 ${SODA_OUTPUT_DIR}"
    VERBATIM)
endfunction()

soda_publish(SodaBox "汽水盒子.exe")
# Packaging also refreshes the output on incremental builds without a link step.
add_custom_target(package_core
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${SODA_OUTPUT_DIR}"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:SodaBox>" "${SODA_OUTPUT_DIR}/汽水盒子.exe"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/README.md" "${SODA_OUTPUT_DIR}/汽水盒子-说明.md"
  COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass -File
    "${CMAKE_CURRENT_SOURCE_DIR}/start-product.ps1" "${SODA_OUTPUT_DIR}/汽水盒子.exe"
  DEPENDS SodaBox
  VERBATIM)

soda_publish(RapidGBA "汽水GBA模拟器.exe")
soda_publish(Soda "汽水NDS模拟器.exe")

# 三个应用各附一份说明。
add_custom_command(TARGET SodaBox POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/README.md" "${SODA_OUTPUT_DIR}/汽水盒子-说明.md"
  VERBATIM)
add_custom_command(TARGET RapidGBA POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/RapidGBA.md" "${SODA_OUTPUT_DIR}/汽水GBA模拟器-说明.md"
  VERBATIM)
add_custom_command(TARGET Soda POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${soda}/README.md" "${SODA_OUTPUT_DIR}/汽水NDS模拟器-说明.md"
  VERBATIM)
