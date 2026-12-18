# PATCH_COMMAND for the macOS jpegli ExternalProject: jpegli only builds its libjpeg-API shared
# library on ELF platforms (lib/jpegli.cmake: "NOT APPLE AND NOT WIN32 AND NOT EMSCRIPTEN"), and
# links it with a GNU ld version script, which Apple's ld does not understand. Enable the target on
# macOS and drop the version script. Mach-O's two-level namespace keeps jpegli's own jpeg_* calls
# bound to jpegli even though its symbols are exported, which is all the dlopen()ed private library
# needs.
set(_f lib/jpegli.cmake)
file(READ ${_f} _s)
string(REPLACE "AND NOT APPLE AND NOT WIN32 AND NOT EMSCRIPTEN" "AND NOT WIN32 AND NOT EMSCRIPTEN" _s "${_s}")
string(REPLACE "\" -Wl,--version-script=\${CMAKE_CURRENT_SOURCE_DIR}/jpegli/jpeg.version.\${JPEGLI_LIBJPEG_LIBRARY_SOVERSION}\""
               "\"\"" _s "${_s}")
file(WRITE ${_f} "${_s}")
if(NOT _s MATCHES "JPEGLI_ENABLE_JPEGLI_LIBJPEG AND NOT WIN32 AND NOT EMSCRIPTEN")
  message(FATAL_ERROR "jpegli-apple-patch.cmake: could not enable the libjpeg target on macOS")
endif()
if(_s MATCHES "--version-script")
  message(FATAL_ERROR "jpegli-apple-patch.cmake: could not remove the GNU ld version script")
endif()
