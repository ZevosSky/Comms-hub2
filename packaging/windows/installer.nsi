; Per-user installer: no administrator rights, nothing written outside the user's own folders.
; stage.py makes the folder. Then, with full paths:
; makensis -DVERSION=2.0.0 -DSTAGE=<that folder> -DOUT=<setup.exe> installer.nsi
;
; It only unpacks a version into a folder of its own, beside the one that may be running. That version's comms-hub.exe then looks
; whether everything is there and runs, and makes it the one that counts, in one step: see take() in src/starter/main.cpp. So this
; may be ended at any moment, and a whole version always starts. With /S the program runs it for its own updates; by hand it also
; renews the starter and the shortcut, and for that a running copy has to be closed.
!ifndef VERSION | STAGE | OUT
  !error "VERSION, STAGE and OUT are needed. See the top of installer.nsi."
!endif
Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"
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
Var Folder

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

; What went wrong, for the program (UpdateInstallWindows.cpp) as a number and for a user as a sentence.
!macro GiveUp code text
  SetErrorLevel ${code}
  ${IfNot} ${Silent}
    MessageBox MB_OK|MB_ICONSTOP "${text}"
  ${EndIf}
  Abort
!macroend

; Early builds of 2.0.0 had everything in this folder itself. What they have put there, by name.
Function ClearFlatFolder
  IfFileExists "$INSTDIR\Qt6Core.dll" 0 done
  !macro ClearFlat file
    Delete "$INSTDIR\${file}"
  !macroend
  !insertmacro ClearFlat "Qt6Core.dll"
  !insertmacro ClearFlat "Qt6Gui.dll"
  !insertmacro ClearFlat "Qt6Widgets.dll"
  !insertmacro ClearFlat "Qt6Network.dll"
  !insertmacro ClearFlat "Qt6Svg.dll"
  !insertmacro ClearFlat "msvcp140.dll"
  !insertmacro ClearFlat "msvcp140_1.dll"
  !insertmacro ClearFlat "msvcp140_2.dll"
  !insertmacro ClearFlat "vcruntime140.dll"
  !insertmacro ClearFlat "vcruntime140_1.dll"
  !insertmacro ClearFlat "WebView2Loader.dll"
  !insertmacro ClearFlat "qt.conf"
  !insertmacro ClearFlat "THIRD-PARTY.md"
  !insertmacro ClearFlat "plugins\platforms\qwindows.dll"
  !insertmacro ClearFlat "plugins\styles\qmodernwindowsstyle.dll"
  !insertmacro ClearFlat "plugins\tls\qschannelbackend.dll"
  !insertmacro ClearFlat "plugins\imageformats\qsvg.dll"
  !insertmacro ClearFlat "plugins\imageformats\qgif.dll"
  !insertmacro ClearFlat "plugins\imageformats\qico.dll"
  !insertmacro ClearFlat "plugins\imageformats\qjpeg.dll"
  !insertmacro ClearFlat "plugins\imageformats\qwebp.dll"
  !insertmacro ClearFlat "plugins\iconengines\qsvgicon.dll"
  !insertmacro ClearFlat "plugins\networkinformation\qnetworklistmanager.dll"
  !insertmacro ClearFlat "licenses\GPL-3.0.txt"
  !insertmacro ClearFlat "licenses\LGPL-3.0.txt"
  !insertmacro ClearFlat "licenses\OFL-HankenGrotesk.txt"
  !insertmacro ClearFlat "licenses\WebView2-LICENSE.txt"
  !insertmacro ClearFlat "licenses\WebView2-NOTICE.txt"
  RMDir "$INSTDIR\plugins\platforms"
  RMDir "$INSTDIR\plugins\styles"
  RMDir "$INSTDIR\plugins\tls"
  RMDir "$INSTDIR\plugins\imageformats"
  RMDir "$INSTDIR\plugins\iconengines"
  RMDir "$INSTDIR\plugins\networkinformation"
  RMDir "$INSTDIR\plugins"
  RMDir "$INSTDIR\licenses"
  done:
FunctionEnd

Section
  ${IfNot} ${Silent}
    Call WaitForClose
  ${EndIf}
  ; The first folder that no whole version lies in. What an installer has left that was ended half way is written over.
  StrCpy $Folder "${VERSION}"
  ${For} $1 2 9
    ${IfNot} ${FileExists} "$INSTDIR\$Folder\files.txt"
      ${Break}
    ${EndIf}
    StrCpy $Folder "${VERSION}_$1"
  ${Next}
  ${If} ${FileExists} "$INSTDIR\$Folder\files.txt"
    !insertmacro GiveUp 14 "There are too many copies of this version in $INSTDIR."
  ${EndIf}

  SetOverwrite try                                          ; It goes on without a file that cannot be written, and says so below.
  ClearErrors
  SetOutPath "$INSTDIR\$Folder"
  File /oname=files.part "${STAGE}\files.txt"
  File /r /x files.txt "${STAGE}\*.*"
  Rename "$INSTDIR\$Folder\files.part" "$INSTDIR\$Folder\files.txt"
  ${If} ${Errors}
    !insertmacro GiveUp 14 "$INSTDIR cannot be written."
  ${EndIf}
  SetOutPath "$INSTDIR"
  StrCpy $2 "--take"
  ${IfNot} ${Silent}
    StrCpy $2 "--take-by-hand"
  ${EndIf}
  ClearErrors
  ExecWait '"$INSTDIR\$Folder\comms-hub.exe" $2' $0
  ${If} ${Errors}
    StrCpy $0 12
  ${EndIf}
  ${If} $0 = 11
    !insertmacro GiveUp 11 "Some files are missing. The disk may be full, or a virus scanner has taken them away."
  ${ElseIf} $0 = 13
    !insertmacro GiveUp 13 "A newer version is installed."
  ${ElseIf} $0 = 14
    !insertmacro GiveUp 14 "$INSTDIR cannot be written."
  ${ElseIf} $0 <> 0
    !insertmacro GiveUp 12 "Windows or a virus scanner does not let this version run."
  ${EndIf}

  ${IfNot} ${Silent}
    Call ClearFlatFolder
  ${EndIf}

  WriteUninstaller "$INSTDIR\uninstall.exe"
  ${IfNot} ${Silent}
  ${OrIfNot} ${FileExists} "$SMPROGRAMS\Comms Hub Native.lnk"
    ; Not at each update: whoever has deleted the shortcut does not want it.
    ReadRegStr $1 HKCU "${UNINST}" "DisplayVersion"
    ${IfNot} ${Silent}
    ${OrIf} $1 == ""
      CreateShortcut "$SMPROGRAMS\Comms Hub Native.lnk" "$INSTDIR\comms-hub.exe"
    ${EndIf}
  ${EndIf}
  WriteRegStr HKCU "${UNINST}" "DisplayName" "${APP}"
  WriteRegStr HKCU "${UNINST}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINST}" "Publisher" "Gary Yang"
  WriteRegStr HKCU "${UNINST}" "DisplayIcon" "$INSTDIR\comms-hub.exe"
  WriteRegStr HKCU "${UNINST}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${UNINST}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINST}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST}" "NoRepair" 1
SectionEnd

; Settings and sign-ins under %LOCALAPPDATA% are the user's and are left alone. The starter removes the versions, each by its own
; list of files, never "everything in the folder".
Section "Uninstall"
  Call un.WaitForClose
  ExecWait '"$INSTDIR\comms-hub.exe" --remove-all'
  Delete "$INSTDIR\comms-hub.exe"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Comms Hub Native.lnk"
  DeleteRegKey HKCU "${UNINST}"
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "CommsHubNative"
SectionEnd
