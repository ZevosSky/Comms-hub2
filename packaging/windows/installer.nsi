; Per-user installer: no administrator rights, nothing written outside the user's own folders.
; stage.py makes the folder and the list of its files, which the uninstaller needs. Then, with full paths:
; makensis -DVERSION=2.0.0 -DSTAGE=<that folder> -DFILELIST=<that list> -DOUT=<setup.exe> installer.nsi
!ifndef VERSION | STAGE | FILELIST | OUT
  !error "VERSION, STAGE, FILELIST and OUT are needed. See the top of installer.nsi."
!endif
Unicode true
!include "MUI2.nsh"
!define APP "Comms Hub Native"
!define UNINST "Software\Microsoft\Windows\CurrentVersion\Uninstall\CommsHubNative"
Name "Comms Hub"
OutFile "${OUT}"
InstallDir "$LOCALAPPDATA\Programs\Comms Hub Native"
RequestExecutionLevel user
SetCompressor /SOLID lzma
ManifestDPIAware true
!define MUI_ICON "comms-hub.ico"
!define MUI_UNICON "comms-hub.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\comms-hub.exe"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; A running copy holds its own files open. Ask, never kill it: a message may be half written.
!macro WaitForClose un
Function ${un}WaitForClose
  retry:
  IfFileExists "$INSTDIR\comms-hub.exe" 0 done
  ClearErrors
  FileOpen $0 "$INSTDIR\comms-hub.exe" a
  IfErrors 0 closed
  IfSilent 0 +3
  SetErrorLevel 2
  Abort
  MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Comms Hub is still running. Quit it (tray icon, Quit Comms Hub), then choose Retry." IDRETRY retry
  Abort
  closed:
  FileClose $0
  done:
FunctionEnd
!macroend
!insertmacro WaitForClose ""
!insertmacro WaitForClose "un."

Section
  SetOutPath "$INSTDIR"
  Call WaitForClose
  File /r "${STAGE}\*.*"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  CreateShortcut "$SMPROGRAMS\Comms Hub Native.lnk" "$INSTDIR\comms-hub.exe"
  WriteRegStr HKCU "${UNINST}" "DisplayName" "${APP}"
  WriteRegStr HKCU "${UNINST}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINST}" "Publisher" "Gary Yang"
  WriteRegStr HKCU "${UNINST}" "DisplayIcon" "$INSTDIR\comms-hub.exe"
  WriteRegStr HKCU "${UNINST}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${UNINST}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINST}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST}" "NoRepair" 1
SectionEnd

; Settings and sign-ins under %LOCALAPPDATA% are the user's and are left alone. Only files this installer
; wrote are removed: the generated list, never "everything in the folder".
Section "Uninstall"
  Call un.WaitForClose
  !include "${FILELIST}"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Comms Hub Native.lnk"
  DeleteRegKey HKCU "${UNINST}"
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "CommsHubNative"
SectionEnd
