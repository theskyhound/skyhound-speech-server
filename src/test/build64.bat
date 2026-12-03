@echo off
rem Build x64\kokoro_test.exe (64-bit, static CRT) and copy the 64-bit sherpa-onnx DLLs next to it.
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
if not exist x64 mkdir x64
set SDK=..\..\sdk64\sherpa_onnx
cl /nologo /MT /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /I"%SDK%\include" /Fox64\ /Fex64\kokoro_test.exe kokoro_test.c /link "%SDK%\lib\sherpa-onnx-c-api.lib" winmm.lib
if errorlevel 1 exit /b 1
copy /y "%SDK%\lib\sherpa-onnx-c-api.dll" x64 >nul
copy /y "%SDK%\lib\onnxruntime.dll" x64 >nul
echo Built x64\kokoro_test.exe
