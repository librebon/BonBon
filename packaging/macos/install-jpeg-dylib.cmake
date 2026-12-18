# INSTALL_COMMAND helper for the private MozJPEG / jpegli builds on macOS (see CMakeLists.txt).
#   cmake -DLW_SRC_DIR=<dir holding the built libjpeg*.dylib> -DLW_DST=<.../liblw-mozjpeg.dylib>
#         -DLW_ID=@rpath/liblw-mozjpeg.dylib -P install-jpeg-dylib.cmake
# Copies the real dylib (not a version symlink) to LW_DST and sets its install name to LW_ID, the
# macOS equivalent of `patchelf --set-soname` on Linux. The file name carries the version
# (libjpeg.62.3.0.dylib, plus libjpeg.62.dylib / libjpeg.dylib symlinks), so glob instead of
# hard-coding it.
if(NOT LW_SRC_DIR OR NOT LW_DST OR NOT LW_ID)
  message(FATAL_ERROR "install-jpeg-dylib.cmake: LW_SRC_DIR, LW_DST and LW_ID are required")
endif()
file(GLOB _cands "${LW_SRC_DIR}/libjpeg*.dylib")
set(_real "")
foreach(_c ${_cands})
  if(NOT IS_SYMLINK "${_c}")
    if(_real)
      message(FATAL_ERROR "install-jpeg-dylib.cmake: more than one real libjpeg dylib in ${LW_SRC_DIR}: ${_real}, ${_c}")
    endif()
    set(_real "${_c}")
  endif()
endforeach()
if(NOT _real AND _cands)
  list(GET _cands 0 _first)
  get_filename_component(_real "${_first}" REALPATH)
endif()
if(NOT _real)
  message(FATAL_ERROR "install-jpeg-dylib.cmake: no libjpeg*.dylib in ${LW_SRC_DIR}")
endif()
get_filename_component(_dstdir "${LW_DST}" DIRECTORY)
file(MAKE_DIRECTORY "${_dstdir}")
file(COPY_FILE "${_real}" "${LW_DST}")
execute_process(COMMAND install_name_tool -id "${LW_ID}" "${LW_DST}" RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "install_name_tool -id ${LW_ID} ${LW_DST} failed (${_rc})")
endif()
message(STATUS "${_real} -> ${LW_DST} (${LW_ID})")
