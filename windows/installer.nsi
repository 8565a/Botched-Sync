; Botched Sync installer for Windows (NSIS 3). Built by windows/build.sh:
;   makensis -DVERSION=1.0.0 -DSTAGE=<folder with BotchedSync.exe> -DOUTFILE=<setup.exe> installer.nsi
; Installs for everyone into Program Files, adds Start menu (and optional
; desktop) shortcuts and an uninstaller, and at the end offers to set up the
; Zune USB driver (Zadig) and to start Botched Sync. First-time setup inside
; the app does the rest (folders, friend sync, keys, podcasts, Jellyfin, theme).
; License: GPL-3.0-or-later

Unicode true
!include "MUI2.nsh"
!include "x64.nsh"

!ifndef VERSION
  !define VERSION "0.0.0"
!endif
!define APP "Botched Sync"
!define EXE "BotchedSync.exe"
!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\BotchedSync"

Name "${APP}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\${APP}"
InstallDirRegKey HKLM "Software\BotchedSync" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
BrandingText "${APP} ${VERSION}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APP}"
VIAddVersionKey "FileDescription" "${APP} installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "GPL-3.0-or-later"

!define MUI_ICON "${STAGE}\botched-sync.ico"
!define MUI_UNICON "${STAGE}\botched-sync.ico"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "Welcome to ${APP}"
!define MUI_WELCOMEPAGE_TEXT "${APP} manages your music, videos, podcasts and audiobooks and syncs them to your Zune, with the look of the original Zune software.$\r$\n$\r$\nClick Next to continue."
!define MUI_FINISHPAGE_RUN "$INSTDIR\${EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Start ${APP} (first-time setup opens)"
!define MUI_FINISHPAGE_SHOWREADME ""
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Set up the Zune USB driver by hand now (Zadig; Botched Sync can also do it for you)"
!define MUI_FINISHPAGE_SHOWREADME_FUNCTION OpenZadig
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED   ; the app installs the driver itself

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${STAGE}\COPYING.txt"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "${APP} needs 64-bit Windows 10 or 11."
    Abort
  ${EndIf}
  SetRegView 64
FunctionEnd

Function OpenZadig
  IfFileExists "$INSTDIR\zadig.exe" 0 download
    MessageBox MB_OK|MB_ICONINFORMATION "Plug in your Zune first. In Zadig: Options > List All Devices, pick the Zune, make sure the box by the green arrow says WinUSB, then press Replace Driver (or Install Driver). Unplug and replug the Zune when it's done.$\r$\n$\r$\nAfter this, Microsoft's old Zune software won't see the Zune on this computer."
    ExecShell "open" "$INSTDIR\zadig.exe"
    Return
  download:
    ExecShell "open" "https://zadig.akeo.ie/"
FunctionEnd

Section "${APP} (required)" SecMain
  SectionIn RO
  SetOutPath "$INSTDIR"
  File /r "${STAGE}\*.*"
  WriteRegStr HKLM "Software\BotchedSync" "InstallDir" "$INSTDIR"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateDirectory "$SMPROGRAMS\${APP}"
  CreateShortcut "$SMPROGRAMS\${APP}\${APP}.lnk" "$INSTDIR\${EXE}" "" "$INSTDIR\${EXE}" 0
  CreateShortcut "$SMPROGRAMS\${APP}\Uninstall ${APP}.lnk" "$INSTDIR\Uninstall.exe"
  IfFileExists "$INSTDIR\zadig.exe" 0 +2
    CreateShortcut "$SMPROGRAMS\${APP}\Zune driver setup (Zadig).lnk" "$INSTDIR\zadig.exe"
  ; Add/Remove Programs
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayName" "${APP}"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINST_KEY}" "Publisher" "Botched Sync"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\${EXE}"
  WriteRegStr HKLM "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKLM "${UNINST_KEY}" "URLInfoAbout" "https://github.com/8565a/Botched-Sync"
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoRepair" 1
SectionEnd

Section "Desktop shortcut" SecDesktop
  CreateShortcut "$DESKTOP\${APP}.lnk" "$INSTDIR\${EXE}" "" "$INSTDIR\${EXE}" 0
SectionEnd

Section "Uninstall"
  SetRegView 64
  ; Only the program: your music, settings and Zune key stay.
  RMDir /r "$INSTDIR"
  Delete "$DESKTOP\${APP}.lnk"
  RMDir /r "$SMPROGRAMS\${APP}"
  DeleteRegKey HKLM "${UNINST_KEY}"
  DeleteRegKey HKLM "Software\BotchedSync"
SectionEnd

LangString DESC_Main ${LANG_ENGLISH} "The program."
LangString DESC_Desktop ${LANG_ENGLISH} "A shortcut on your desktop."
!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecMain} $(DESC_Main)
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} $(DESC_Desktop)
!insertmacro MUI_FUNCTION_DESCRIPTION_END
