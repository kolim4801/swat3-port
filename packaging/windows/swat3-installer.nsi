Unicode true
RequestExecutionLevel user
SetCompressor /SOLID lzma
!include "MUI2.nsh"
!ifndef VERSION
!define VERSION "1.0.3"
!endif
!ifndef STAGE
!error "STAGE is required"
!endif
!ifndef OUTPUT
!error "OUTPUT is required"
!endif
Name "SWAT 3 + 4 Native Port (${VERSION})"
OutFile "${OUTPUT}"
InstallDir "$LOCALAPPDATA\SWAT3-Port"
InstallDirRegKey HKCU "Software\SWAT3-Port" "InstallDir"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\swat3-setup-gui.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Launch SWAT 3 + 4 Setup Wizard now (recommended)"
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\SETUP-WINDOWS.txt"
!define MUI_FINISHPAGE_SHOWREADME_TEXT "View 1-click setup guide"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${STAGE}\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
Section "SWAT 3 + 4 Native Port & Setup Wizard"
  SetOutPath "$INSTDIR\bin"
  File "${STAGE}\bin\*.*"
  SetOutPath "$INSTDIR\manifests"
  File "${STAGE}\manifests\*.*"
  SetOutPath "$INSTDIR"
  File "${STAGE}\Play.bat"
  File "${STAGE}\Setup.bat"
  File "${STAGE}\SETUP-WINDOWS.txt"
  File "${STAGE}\README.md"
  File "${STAGE}\LICENSE"
  File "${STAGE}\LICENSE-docs"
  File "${STAGE}\LEGAL.md"
  CreateDirectory "$SMPROGRAMS\SWAT 3 + 4 Native Port"
  CreateShortCut "$SMPROGRAMS\SWAT 3 + 4 Native Port\SWAT 3 + 4 Native Port Setup & Settings.lnk" "$INSTDIR\bin\swat3-setup-gui.exe"
  CreateShortCut "$SMPROGRAMS\SWAT 3 + 4 Native Port\Uninstall.lnk" "$INSTDIR\Uninstall.exe"
  CreateShortCut "$DESKTOP\SWAT 3 + 4 Port Setup Wizard.lnk" "$INSTDIR\bin\swat3-setup-gui.exe"
  WriteRegStr HKCU "Software\SWAT3-Port" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWAT3-Port" "DisplayName" "SWAT 3 + 4 Native Port"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWAT3-Port" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWAT3-Port" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWAT3-Port" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWAT3-Port" "Publisher" "Good Old Games Dev"
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWAT3-Port" "NoModify" 1
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWAT3-Port" "NoRepair" 1
  WriteUninstaller "$INSTDIR\Uninstall.exe"
SectionEnd
Section "Uninstall"
  Delete "$DESKTOP\SWAT 3 + 4 Port Setup Wizard.lnk"
  Delete "$DESKTOP\SWAT 3 + 4 Native Port.lnk"
  Delete "$SMPROGRAMS\SWAT 3 + 4 Native Port\SWAT 3 + 4 Native Port.lnk"
  Delete "$SMPROGRAMS\SWAT 3 + 4 Native Port\SWAT 3 + 4 Native Port Setup & Settings.lnk"
  Delete "$SMPROGRAMS\SWAT 3 + 4 Native Port\SWAT 3 + 4 Setup & Settings.lnk"
  Delete "$SMPROGRAMS\SWAT 3 + 4 Native Port\Uninstall.lnk"
  RMDir "$SMPROGRAMS\SWAT 3 + 4 Native Port"
  RMDir /r "$SMPROGRAMS\SWAT 3 + 4 Port"
  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\manifests"
  Delete "$INSTDIR\Play.bat"
  Delete "$INSTDIR\Setup.bat"
  Delete "$INSTDIR\Play SWAT 3 + 4 Native Port.bat"
  Delete "$INSTDIR\SWAT 3 + 4 Native Port Setup.bat"
  Delete "$INSTDIR\SETUP-WINDOWS.txt"
  Delete "$INSTDIR\README.md"
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\LICENSE-docs"
  Delete "$INSTDIR\CREDITS.md"
  Delete "$INSTDIR\LEGAL.md"
  Delete "$INSTDIR\THIRD_PARTY.md"
  Delete "$INSTDIR\settings.ini"
  Delete "$INSTDIR\.gogsetup-launcher.ini"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKCU "Software\SWAT3-Port"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWAT3-Port"
SectionEnd
