@echo off
rem Build SkyhoundSpeech.exe (the Skyhound Speech Server) and kokoro_say.exe (64-bit, static CRT)
rem into the repository folder (two folders up) and copy the 64-bit sherpa-onnx DLLs there. Stop the server first.
rem vcvars needs vswhere (VS Installer folder) to find the Windows SDK and rc.exe
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
set SDK=..\..\sdk64\sherpa_onnx
set OUT=%~dp0..\..
if not exist obj mkdir obj
rc /nologo /fo obj\SkyhoundSpeech.res SkyhoundSpeech.rc
if errorlevel 1 exit /b 1
cl /nologo /MT /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /I"%SDK%\include" /Foobj\ /Fe"%OUT%\SkyhoundSpeech.exe" SkyhoundSpeech.c obj\SkyhoundSpeech.res /link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup "%SDK%\lib\sherpa-onnx-c-api.lib" winmm.lib advapi32.lib
if errorlevel 1 exit /b 1
cl /nologo /MT /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /Foobj\ /Fe"%OUT%\kokoro_say.exe" kokoro_say.c /link winmm.lib
if errorlevel 1 exit /b 1
copy /y "%SDK%\lib\sherpa-onnx-c-api.dll" "%OUT%" >nul
copy /y "%SDK%\lib\onnxruntime.dll" "%OUT%" >nul
echo Built SkyhoundSpeech.exe and kokoro_say.exe in %OUT%
