include(FetchContent)
include("${CMAKE_CURRENT_LIST_DIR}/seven.cmake")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF)
foreach(flag ZLIB_BUILD_SHARED ZLIB_INSTALL ZLIB_BUILD_TESTING XZ_TOOL_XZ XZ_TOOL_XZDEC XZ_TOOL_LZMADEC XZ_TOOL_LZMAINFO XZ_DOC XZ_NLS)
  set(${flag} OFF CACHE BOOL "" FORCE)
endforeach()
FetchContent_Declare(lb_zlib URL https://zlib.net/fossils/zlib-1.3.2.tar.gz
 URL_HASH SHA256=bb329a0a2cd0274d05519d61c667c062e06990d72e125ee2dfa8de64f0119d16)
FetchContent_Declare(lb_xz URL https://github.com/tukaani-project/xz/releases/download/v5.8.3/xz-5.8.3.tar.xz
 URL_HASH SHA256=fff1ffcf2b0da84d308a14de513a1aa23d4e9aa3464d17e64b9714bfdd0bbfb6)
FetchContent_MakeAvailable(lb_zlib lb_xz)
foreach(flag OPENSSL LIBB2 LZ4 LZMA ZSTD ZLIB BZip2 LIBXML2 WIN32_XMLLITE EXPAT PCREPOSIX PCRE2POSIX TAR CPIO CAT UNZIP ICONV TEST INSTALL)
  set(ENABLE_${flag} OFF CACHE BOOL "" FORCE)
endforeach()
# Supply pinned static codecs directly instead of probing system libraries.
set(HAVE_XMLLITE_H OFF)
set(MSVC_USE_STATIC_CRT ON CACHE BOOL "" FORCE)
FetchContent_Declare(lb_archive URL https://www.libarchive.org/downloads/libarchive-3.8.9.tar.xz
 URL_HASH SHA256=888c934f9d95648ecb9163dc8e23ab80a476ecb81a8f1154704a227b5b676dde)
FetchContent_MakeAvailable(lb_archive)
foreach(sample rar_subblock rar5_compressed rar4_encrypted_filenames rar5_encrypted_filenames)
    configure_file("${lb_archive_SOURCE_DIR}/libarchive/test/test_read_format_${sample}.rar.uu"
                   "${CMAKE_BINARY_DIR}/${sample}.uu" COPYONLY)
endforeach()
target_compile_definitions(archive_static PRIVATE HAVE_ZLIB_H=1 HAVE_LIBLZMA=1 HAVE_LZMA_H=1 INTERFACE LIBARCHIVE_STATIC)
target_link_libraries(archive_static zlibstatic liblzma)
target_include_directories(archive_static PRIVATE "${lb_xz_SOURCE_DIR}/src/liblzma/api")
target_compile_definitions(zlibstatic PUBLIC Z_PREFIX)
