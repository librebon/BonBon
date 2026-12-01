# PATCH_COMMAND for the Windows jpegli ExternalProject: jpegli only builds its libjpeg-API
# shared library on ELF platforms. Enable it for MinGW and export the API with
# --export-all-symbols instead of the GNU ld version script (ELF-only).
set(_f lib/jpegli.cmake)
file(READ ${_f} _s)
string(REPLACE "AND NOT APPLE AND NOT WIN32 AND NOT EMSCRIPTEN" "AND NOT APPLE AND NOT EMSCRIPTEN" _s "${_s}")
string(REPLACE "\" -Wl,--version-script=\${CMAKE_CURRENT_SOURCE_DIR}/jpegli/jpeg.version.\${JPEGLI_LIBJPEG_LIBRARY_SOVERSION}\""
               "\" -Wl,--export-all-symbols\"" _s "${_s}")
file(WRITE ${_f} "${_s}")

# libjpeg-turbo (and mozjpeg) on Windows use `unsigned char` for `boolean` (as rpcndr.h does);
# jpegli's copy of jmorecfg.h says `int`, which changes the jpeg_compress_struct layout.
set(_f third_party/libjpeg-turbo/jmorecfg.h)
file(READ ${_f} _s)
string(REPLACE "#ifndef HAVE_BOOLEAN\ntypedef int boolean;\n#endif"
               "#ifndef HAVE_BOOLEAN\n#ifdef _WIN32\ntypedef unsigned char boolean;\n#else\ntypedef int boolean;\n#endif\n#endif" _s "${_s}")
file(WRITE ${_f} "${_s}")
