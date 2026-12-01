# Cross-compile Libreworks / Bonbon for 64-bit Windows from Linux with MinGW-w64 (GCC, posix threads, SEH, msvcrt).
#
#   cmake -S . -B build-win64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/mingw-w64-x86_64.cmake \
#         -DLW_WIN_QT=/path/to/Qt/6.8.2/mingw_64 -DLW_WIN_SYSROOT=/path/to/sysroot/mingw64
#
# LW_WIN_QT      Qt 6 for MinGW 64-bit (e.g. `aqt install-qt windows desktop 6.8.2 win64_mingw`).
# LW_WIN_SYSROOT third-party libraries built for the same ABI (packaging/windows/fetch-msys2-deps.py
#                unpacks MSYS2's "mingw64" packages there; zopfli is cross-built into it).
# QT_HOST_PATH   a host (Linux) Qt of the SAME version for moc/rcc/uic (default: the system Qt in /usr).
# packaging/windows/build-win.sh sets all of these up; see packaging/windows/README.md.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(_tc x86_64-w64-mingw32)
find_program(CMAKE_C_COMPILER NAMES ${_tc}-gcc-posix ${_tc}-gcc REQUIRED)
find_program(CMAKE_CXX_COMPILER NAMES ${_tc}-g++-posix ${_tc}-g++ REQUIRED)
find_program(CMAKE_RC_COMPILER NAMES ${_tc}-windres REQUIRED)
set(CMAKE_AR ${_tc}-ar CACHE FILEPATH "")
set(CMAKE_RANLIB ${_tc}-ranlib CACHE FILEPATH "")

# Values from the command line / environment, forwarded to try_compile and ExternalProject sub-builds.
foreach(_v LW_WIN_QT LW_WIN_SYSROOT QT_HOST_PATH QT_HOST_PATH_CMAKE_DIR)
  if(NOT DEFINED ${_v} AND DEFINED ENV{${_v}})
    set(${_v} "$ENV{${_v}}")
  endif()
endforeach()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES LW_WIN_QT LW_WIN_SYSROOT QT_HOST_PATH QT_HOST_PATH_CMAKE_DIR)
if(NOT LW_WIN_SYSROOT)
  message(FATAL_ERROR "Set LW_WIN_SYSROOT to the MinGW third-party prefix (see packaging/windows/README.md)")
endif()

set(CMAKE_FIND_ROOT_PATH ${LW_WIN_SYSROOT} /usr/${_tc})
if(LW_WIN_QT)
  list(PREPEND CMAKE_FIND_ROOT_PATH ${LW_WIN_QT})
  list(APPEND CMAKE_PREFIX_PATH ${LW_WIN_QT})
endif()
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Host Qt tools (moc, rcc, uic): Debian/Ubuntu keep the CMake packages under the multiarch lib dir.
if(NOT QT_HOST_PATH)
  set(QT_HOST_PATH /usr)
endif()
if(NOT QT_HOST_PATH_CMAKE_DIR)
  foreach(_d ${QT_HOST_PATH}/lib/x86_64-linux-gnu/cmake ${QT_HOST_PATH}/lib64/cmake ${QT_HOST_PATH}/lib/cmake)
    if(EXISTS ${_d}/Qt6HostInfo OR EXISTS ${_d}/Qt6CoreTools)
      set(QT_HOST_PATH_CMAKE_DIR ${_d})
      break()
    endif()
  endforeach()
endif()
set(QT_HOST_PATH ${QT_HOST_PATH} CACHE PATH "Host Qt prefix")
set(QT_HOST_PATH_CMAKE_DIR ${QT_HOST_PATH_CMAKE_DIR} CACHE PATH "Host Qt CMake dir")

# pkg-config: only look at the Windows sysroot (its .pc files say prefix=/mingw64).
get_filename_component(_sysroot_parent ${LW_WIN_SYSROOT} DIRECTORY)
set(ENV{PKG_CONFIG_LIBDIR} ${LW_WIN_SYSROOT}/lib/pkgconfig:${LW_WIN_SYSROOT}/share/pkgconfig)
set(ENV{PKG_CONFIG_PATH} "")
get_filename_component(_sysroot_name ${LW_WIN_SYSROOT} NAME)
if(_sysroot_name STREQUAL "mingw64")
  set(ENV{PKG_CONFIG_SYSROOT_DIR} ${_sysroot_parent})
endif()
find_program(PKG_CONFIG_EXECUTABLE NAMES pkgconf pkg-config)

# libstdc++ is linked statically into everything built with this toolchain (the app, tests, the
# jpeg encoder DLLs, zopfli). The bundled libstdc++-6.dll comes from MSYS2 and is newer than the
# host's GCC (it is what Qt's and MSYS2's DLLs need), and MinGW GCC 16 changed its TLS exports
# (__cxa_thread_atexit, the emutls std::call_once state) so GCC <= 15 objects can't use it.
# libgcc_s_seh / libwinpthread stay shared (compatible, one copy for every DLL).
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static-libstdc++")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-static-libstdc++")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "-static-libstdc++")
