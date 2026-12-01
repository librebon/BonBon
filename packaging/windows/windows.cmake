# Included from CMakeLists.txt for WIN32 builds (MinGW cross build, see packaging/windows/README.md).
# Qt's DPI awareness is set by Qt itself (per-monitor v2), so the manifest leaves it out.
if(LW_IS_BONBON)
  set(LW_WIN_ICON ${CMAKE_SOURCE_DIR}/packaging/windows/bonbon.ico)
  set(LW_WIN_DOC_ICON ${CMAKE_SOURCE_DIR}/packaging/windows/bonbon-doc.ico)
else()
  set(LW_WIN_ICON ${CMAKE_SOURCE_DIR}/packaging/windows/libreworks.ico)
  set(LW_WIN_DOC_ICON ${CMAKE_SOURCE_DIR}/packaging/windows/libreworks.ico)
endif()
set(LW_WIN_MANIFEST ${CMAKE_SOURCE_DIR}/packaging/windows/app.manifest)
configure_file(${CMAKE_SOURCE_DIR}/packaging/windows/app.rc.in ${CMAKE_BINARY_DIR}/generated/${LW_EXE_NAME}.rc @ONLY)
target_sources(${LW_EXE_NAME} PRIVATE ${CMAKE_BINARY_DIR}/generated/${LW_EXE_NAME}.rc)
set_target_properties(${LW_EXE_NAME} PROPERTIES WIN32_EXECUTABLE ON)
# Noto Sans (the Linux UI font), loaded in main.cpp
target_sources(${LW_EXE_NAME} PRIVATE ${CMAKE_SOURCE_DIR}/packaging/windows/fonts/fonts.qrc)
