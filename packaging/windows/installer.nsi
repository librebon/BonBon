; NSIS installer for Libreworks / Bonbon (built by packaging/windows/deploy-win.py with makensis).
; Defines: PRODUCT EXE VERSION STAGE OUTFILE DOCEXT ICON
Unicode true
!include "MUI2.nsh"
!include "x64.nsh"

Name "${PRODUCT} ${VERSION}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\${PRODUCT}"
InstallDirRegKey HKLM "Software\${PRODUCT}" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"
!define UNINST "Software\Microsoft\Windows\CurrentVersion\Uninstall\${PRODUCT}"
!define PROGID "${PRODUCT}.Document"

!insertmacro MUI_PAGE_LICENSE "${STAGE}\LICENSE.txt"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${PRODUCT}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "${PRODUCT} installer"
VIAddVersionKey "LegalCopyright" "GNU GPL v3 or later"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "${PRODUCT} needs 64-bit Windows."
    Abort
  ${EndIf}
  SetRegView 64
FunctionEnd
Function un.onInit
  SetRegView 64
FunctionEnd

Section "Install"
  SetOutPath "$INSTDIR"
  File /r "${STAGE}\*.*"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  WriteRegStr HKLM "Software\${PRODUCT}" "InstallDir" "$INSTDIR"
  CreateShortcut "$SMPROGRAMS\${PRODUCT}.lnk" "$INSTDIR\${EXE}.exe"
  ; document type: .${DOCEXT} (icon 1 = document icon in the exe's resources)
  WriteRegStr HKLM "Software\Classes\.${DOCEXT}" "" "${PROGID}"
  WriteRegStr HKLM "Software\Classes\${PROGID}" "" "${PRODUCT} document"
  WriteRegStr HKLM "Software\Classes\${PROGID}\DefaultIcon" "" '"$INSTDIR\${EXE}.exe",1'
  WriteRegStr HKLM "Software\Classes\${PROGID}\shell\open\command" "" '"$INSTDIR\${EXE}.exe" "%1"'
  ; "Open with" for the other document type and common images (does not take over their defaults)
  WriteRegStr HKLM "Software\Classes\Applications\${EXE}.exe\shell\open\command" "" '"$INSTDIR\${EXE}.exe" "%1"'
  !if "${DOCEXT}" == "bon"
    WriteRegStr HKLM "Software\Classes\.lwd\OpenWithProgids" "${PROGID}" ""
  !endif
  !macro OPENWITH ext
    WriteRegStr HKLM "Software\Classes\.${ext}\OpenWithProgids" "${PROGID}" ""
  !macroend
  !insertmacro OPENWITH png
  !insertmacro OPENWITH jpg
  !insertmacro OPENWITH jpeg
  !insertmacro OPENWITH gif
  !insertmacro OPENWITH webp
  !insertmacro OPENWITH psd
  WriteRegStr HKLM "${UNINST}" "DisplayName" "${PRODUCT} ${VERSION}"
  WriteRegStr HKLM "${UNINST}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINST}" "Publisher" "${PRODUCT}"
  WriteRegStr HKLM "${UNINST}" "DisplayIcon" '"$INSTDIR\${EXE}.exe",0'
  WriteRegStr HKLM "${UNINST}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegDWORD HKLM "${UNINST}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST}" "NoRepair" 1
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd

Section "Uninstall"
  Delete "$SMPROGRAMS\${PRODUCT}.lnk"
  RMDir /r "$INSTDIR"
  DeleteRegKey HKLM "Software\Classes\${PROGID}"
  DeleteRegKey HKLM "Software\Classes\Applications\${EXE}.exe"
  ReadRegStr $0 HKLM "Software\Classes\.${DOCEXT}" ""
  StrCmp $0 "${PROGID}" 0 +2
    DeleteRegKey HKLM "Software\Classes\.${DOCEXT}"
  DeleteRegValue HKLM "Software\Classes\.lwd\OpenWithProgids" "${PROGID}"
  DeleteRegValue HKLM "Software\Classes\.png\OpenWithProgids" "${PROGID}"
  DeleteRegValue HKLM "Software\Classes\.jpg\OpenWithProgids" "${PROGID}"
  DeleteRegValue HKLM "Software\Classes\.jpeg\OpenWithProgids" "${PROGID}"
  DeleteRegValue HKLM "Software\Classes\.gif\OpenWithProgids" "${PROGID}"
  DeleteRegValue HKLM "Software\Classes\.webp\OpenWithProgids" "${PROGID}"
  DeleteRegValue HKLM "Software\Classes\.psd\OpenWithProgids" "${PROGID}"
  DeleteRegKey HKLM "Software\${PRODUCT}"
  DeleteRegKey HKLM "${UNINST}"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd
