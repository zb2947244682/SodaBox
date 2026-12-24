# Build the upstream GBA-only source lists, without any frontends or network dependencies.
set(archive "${CMAKE_CURRENT_SOURCE_DIR}/core-0.10.5.tar.gz")
file(SHA256 "${archive}" digest)
if(NOT digest STREQUAL "aeadaf35e6160e9a2097030dd08d607a98c65201b287eb1210aed607b0a9b3d7")
    message(FATAL_ERROR "Unexpected mGBA source archive")
endif()
set(root "${CMAKE_CURRENT_BINARY_DIR}/sources")
if(NOT EXISTS "${root}/.extracted-${digest}")
    file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${root}")
    file(TOUCH "${root}/.extracted-${digest}")
endif()
list(APPEND CMAKE_MODULE_PATH "${root}/src/platform/cmake")
foreach(part arm core gba util)
    add_subdirectory("${root}/src/${part}" "${part}" EXCLUDE_FROM_ALL)
endforeach()
set(MINIMAL_CORE 2)
set(M_CORE_GBA ON)
set(DISABLE_THREADING ON)
set(BINARY_NAME mgba)
set(PROJECT_NAME mGBA)
set(VERSION_STRING 0.10.5)
set(GIT_REV -1)
configure_file("${root}/src/core/flags.h.in" "${root}/include/mgba/flags.h")
configure_file("${root}/src/core/version.c.in" version.c)
add_library(mgba STATIC ${ARM_SRC} ${GBA_SRC} ${CORE_SRC} ${UTIL_SRC} version.c
    "${root}/src/util/vfs/vfs-mem.c" "${root}/src/util/vfs/vfs-fifo.c"
    "${root}/src/util/vfs/vfs-fd.c" "${root}/src/platform/windows/vfs-w32.c"
    "${root}/src/platform/windows/memory.c" "${root}/src/third-party/blip_buf/blip_buf.c"
    "${root}/src/third-party/inih/ini.c")
target_include_directories(mgba SYSTEM PUBLIC "${root}/include" PRIVATE "${root}/src")
target_compile_definitions(mgba PUBLIC BUILD_STATIC M_CORE_GBA MINIMAL_CORE=2 DISABLE_THREADING
    PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 _CRT_SECURE_NO_WARNINGS)
target_compile_options(mgba PRIVATE /utf-8 "$<$<CONFIG:Release>:/O2>" /wd4996)
set_target_properties(mgba PROPERTIES C_STANDARD 11)
