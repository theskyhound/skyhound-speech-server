;
; Skyhound Speech Server installer: SkyhoundSpeechSetup.exe
;
; Installs the server (64-bit) with the Kokoro voice model into Program Files\Skyhound\Speech Server
; and runs it as the Windows service SkyhoundSpeech (starts with Windows). Installing over an earlier
; copy stops the service, replaces the files and starts it again; the idle setting (SkyhoundSpeech.ini)
; is kept. The uninstaller removes the service and everything in the folder.
;
; Build: "C:\Program Files (x86)\NSIS\makensis.exe" SkyhoundSpeech.nsi   (build the server first)
; Files come from the repository folder (one folder up). The released installer is signed.
;

Unicode true
SetCompressor /SOLID lzma

!define PRODUCT "Skyhound Speech Server"
!define VERSION "1.0.0"
!define COMPANY "Skyhound"		; the folder in Program Files
!define PUBLISHER "Skyhound LLC"
!define SERVICE "SkyhoundSpeech"
!define SRC ".."
!define MODEL "kokoro-multi-lang-v1_0"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\SkyhoundSpeech"

; its own look: drawn by art\make_art.py
!define MUI_ICON "art\speech.ico"
!define MUI_UNICON "art\speech.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "art\speech_welcome.bmp"
!define MUI_UNWELCOMEFINISHPAGE_BITMAP "art\speech_welcome.bmp"

; started from SkyTools after the administrator prompt: come to the front
!define MUI_CUSTOMFUNCTION_GUIINIT GuiInit

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"

Name "${PRODUCT}"
OutFile "SkyhoundSpeechSetup.exe"
InstallDir "$PROGRAMFILES64\${COMPANY}\Speech Server"
RequestExecutionLevel admin
ShowInstDetails show
ShowUninstDetails show

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${PRODUCT}"
VIAddVersionKey "CompanyName" "${PUBLISHER}"
VIAddVersionKey "FileDescription" "${PRODUCT} Setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Copyright (C) 2026 ${PUBLISHER}"

;--------------------------------------
; Pages

!define MUI_ABORTWARNING

!define MUI_WELCOMEPAGE_TITLE "${PRODUCT} ${VERSION}"
!define MUI_WELCOMEPAGE_TEXT "The Skyhound Speech Server gives SkyTools 4.1 natural-sounding Kokoro voices. It runs in the background and starts with Windows.$\r$\n$\r$\nIt needs a 64-bit Windows, about 390 MB of disk space, and about 650 MB of memory while its voices are loaded: from Windows start until 2 hours pass without speech. You can change the time in SkyTools (Setup > Preferences > Speech).$\r$\n$\r$\nClick Next to continue."
!insertmacro MUI_PAGE_WELCOME

!define MUI_LICENSEPAGE_TEXT_TOP "The Skyhound Speech Server is free software under the GNU GPL."
!define MUI_LICENSEPAGE_BUTTON "&Next >"
!define MUI_LICENSEPAGE_TEXT_BOTTOM "The full license texts are installed in the licenses folder."
!insertmacro MUI_PAGE_LICENSE "${SRC}\NOTICES.txt"

!insertmacro MUI_PAGE_INSTFILES

!define MUI_FINISHPAGE_TITLE "${PRODUCT} installed"
!define MUI_FINISHPAGE_TEXT "The Skyhound Speech Server is running. SkyTools uses the Kokoro voices on its Speech tab (Setup > Preferences)."
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

;--------------------------------------
; The service

; Waits up to 15 seconds for the service to stop (or for there to be none), then up to 30 seconds more
; until SkyhoundSpeech.exe can be written: the file stays locked for a few seconds after the stop
!macro WaitServiceStopped UN
Function ${UN}WaitServiceStopped
   Push $0
   Push $1
   StrCpy $1 0
   ${Do}
      nsExec::Exec '"$SYSDIR\cmd.exe" /c "$SYSDIR\sc.exe" query ${SERVICE} | "$SYSDIR\findstr.exe" "RUNNING PENDING"'
      Pop $0
      ${If} $0 != 0
         ${Break}	; stopped, or not installed
      ${EndIf}
      Sleep 500
      IntOp $1 $1 + 1
   ${LoopUntil} $1 >= 30
   StrCpy $1 0
   ${Do}
      ${IfNot} ${FileExists} "$INSTDIR\SkyhoundSpeech.exe"
         ${Break}	; not installed
      ${EndIf}
      ClearErrors
      FileOpen $0 "$INSTDIR\SkyhoundSpeech.exe" a
      ${IfNot} ${Errors}
         FileClose $0
         ${Break}	; free
      ${EndIf}
      Sleep 500
      IntOp $1 $1 + 1
   ${LoopUntil} $1 >= 60
   Pop $1
   Pop $0
FunctionEnd
!macroend
!insertmacro WaitServiceStopped ""
!insertmacro WaitServiceStopped "un."

Function .onInit
   ${IfNot} ${RunningX64}
      MessageBox MB_OK|MB_ICONSTOP "The ${PRODUCT} needs a 64-bit version of Windows."
      Abort
   ${EndIf}
   SetRegView 64
FunctionEnd

Function GuiInit
   BringToFront
FunctionEnd

Function un.onInit
   SetRegView 64
FunctionEnd

;--------------------------------------
; Install

Section "Install"
   SetOutPath "$INSTDIR"

   ; an earlier copy: stop it so its files can be replaced
   DetailPrint "Stopping the ${PRODUCT} (if it is running)"
   nsExec::ExecToLog '"$SYSDIR\sc.exe" stop ${SERVICE}'
   Pop $0
   Call WaitServiceStopped

   SetOverwrite on
   File "${SRC}\SkyhoundSpeech.exe"
   File "${SRC}\sherpa-onnx-c-api.dll"
   File "${SRC}\onnxruntime.dll"
   File "${SRC}\NOTICES.txt"

   SetOutPath "$INSTDIR\licenses"
   File "licenses\*.txt"	; every license text in install\licenses

   ; the model: only what the server loads (US English)
   SetOutPath "$INSTDIR\${MODEL}"
   File "${SRC}\${MODEL}\model.onnx"
   File "${SRC}\${MODEL}\voices.bin"
   File "${SRC}\${MODEL}\tokens.txt"
   File "${SRC}\${MODEL}\lexicon-us-en.txt"
   File "${SRC}\${MODEL}\LICENSE"
   File "${SRC}\${MODEL}\README.md"
   File /r "${SRC}\${MODEL}\espeak-ng-data"

   SetOutPath "$INSTDIR"
   WriteUninstaller "$INSTDIR\Uninstall.exe"

   ; the service: create it, or point an existing one at this copy
   nsExec::Exec '"$SYSDIR\sc.exe" query ${SERVICE}'
   Pop $0
   ${If} $0 == 0
      DetailPrint "Updating the ${SERVICE} service"
      nsExec::ExecToLog '"$SYSDIR\sc.exe" config ${SERVICE} binPath= "\"$INSTDIR\SkyhoundSpeech.exe\" service" start= auto DisplayName= "${PRODUCT}"'
      Pop $0
   ${Else}
      DetailPrint "Creating the ${SERVICE} service"
      nsExec::ExecToLog '"$SYSDIR\sc.exe" create ${SERVICE} binPath= "\"$INSTDIR\SkyhoundSpeech.exe\" service" start= auto DisplayName= "${PRODUCT}"'
      Pop $0
   ${EndIf}
   ${If} $0 != 0
      MessageBox MB_OK|MB_ICONEXCLAMATION "The ${SERVICE} service could not be set up (error $0)."
   ${EndIf}
   nsExec::ExecToLog '"$SYSDIR\sc.exe" description ${SERVICE} "Kokoro voices for SkyTools."'
   Pop $0
   nsExec::ExecToLog '"$SYSDIR\sc.exe" failure ${SERVICE} reset= 86400 actions= restart/60000/restart/60000//'
   Pop $0

   DetailPrint "Starting the ${PRODUCT}"
   nsExec::ExecToLog '"$SYSDIR\sc.exe" start ${SERVICE}'
   Pop $0

   ; Apps & Features
   WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayName" "${PRODUCT}"
   WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
   WriteRegStr HKLM "${UNINSTALL_KEY}" "Publisher" "${PUBLISHER}"
   WriteRegStr HKLM "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
   WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\SkyhoundSpeech.exe"
   WriteRegStr HKLM "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
   WriteRegStr HKLM "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
   WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoModify" 1
   WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoRepair" 1
   WriteRegDWORD HKLM "${UNINSTALL_KEY}" "EstimatedSize" 393000	; KB
SectionEnd

;--------------------------------------
; Uninstall

Section "Uninstall"
   DetailPrint "Stopping the ${PRODUCT}"
   nsExec::ExecToLog '"$SYSDIR\sc.exe" stop ${SERVICE}'
   Pop $0
   Call un.WaitServiceStopped
   nsExec::ExecToLog '"$SYSDIR\sc.exe" delete ${SERVICE}'
   Pop $0

   RMDir /r "$INSTDIR\${MODEL}"
   RMDir /r "$INSTDIR\licenses"
   Delete "$INSTDIR\SkyhoundSpeech.exe"
   Delete "$INSTDIR\sherpa-onnx-c-api.dll"
   Delete "$INSTDIR\onnxruntime.dll"
   Delete "$INSTDIR\NOTICES.txt"
   Delete "$INSTDIR\SkyhoundSpeech.ini"
   Delete "$INSTDIR\SkyhoundSpeech.log"
   Delete "$INSTDIR\Uninstall.exe"
   RMDir "$INSTDIR"
   RMDir "$INSTDIR\.."	; Skyhound, when nothing else is in it

   DeleteRegKey HKLM "${UNINSTALL_KEY}"
SectionEnd
