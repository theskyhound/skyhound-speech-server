@echo off
rem Build kokoro_test.exe (32-bit, static CRT) and copy the sherpa-onnx DLLs next to it.
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars32.bat" >nul
cd /d "%~dp0"
set SDK=..\..\sdk\sherpa_onnx
cl /nologo /MT /O2 /W3 /I"%SDK%\include" kokoro_test.c /link "%SDK%\lib\sherpa-onnx-c-api.lib" winmm.lib
if errorlevel 1 exit /b 1
copy /y "%SDK%\lib\sherpa-onnx-c-api.dll" . >nul
copy /y "%SDK%\lib\onnxruntime.dll" . >nul
echo Built kokoro_test.exe
