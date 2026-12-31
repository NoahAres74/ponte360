@echo off
cd /d "%~dp0"
if "%XEDK%"=="" (echo SDK nao encontrado: variavel XEDK vazia & goto fim)
set "PATH=%XEDK%\bin\win32;%PATH%"
set "INCLUDE=%CD%\xkelib;%CD%;%XEDK%\include\xbox"
set "LIB=%CD%\xkelib;%XEDK%\lib\xbox"
if not exist saida mkdir saida
cl /nologo /c /O2 /Ob2 /Oi /Ot /GF /Gy /GS- /MT /GL /D NDEBUG /D _XBOX /D LTCG /Fosaida\ main.cpp Detours.cpp
if errorlevel 1 goto fim
link /nologo /DLL /BASE:0x81F00000 /XEX:NO /LTCG /OPT:REF /OPT:ICF /RELEASE /MAP:saida\ponte360.map /OUT:saida\ponte360.exe saida\main.obj saida\Detours.obj xkelib.lib xapilib.lib xboxkrnl.lib
if errorlevel 1 goto fim
imagexex /nologo /config:xex.xml /out:saida\ponte360.xex saida\ponte360.exe
if errorlevel 1 goto fim
if exist xextool.exe (xextool.exe -r a -m r saida\ponte360.xex) else (echo AVISO: falta xextool.exe)
echo PRONTO: saida\ponte360.xex
:fim
pause
