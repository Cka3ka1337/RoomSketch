@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
set QT=C:\Qt\6.8.3\msvc2022_64
if not exist build mkdir build
if not exist build\obj mkdir build\obj
rc /nologo /fo build\obj\ezroom.res res\ezroom.rc || exit /b 1
cl /nologo /O2 /MD /EHsc /std:c++17 /permissive- /Zc:__cplusplus /utf-8 /W3 /wd4267 /wd4244 /DNDEBUG /DQT_NO_DEBUG /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /guard:cf /GS ^
 /I%QT%\include /I%QT%\include\QtCore /I%QT%\include\QtGui /I%QT%\include\QtWidgets /Ithird_party\openvr ^
 /Fobuild\obj\ /Febuild\RoomSketch.exe ^
 src\main.cpp src\vrsys.cpp src\overlays.cpp src\model.cpp src\log.cpp src\ui\theme.cpp src\ui\widgets.cpp src\ui\mapview.cpp src\ui\mainwindow.cpp src\ui\lang.cpp ^
 /link /SUBSYSTEM:WINDOWS /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA /GUARD:CF /MANIFESTUAC:"level='asInvoker' uiAccess='false'" /ENTRY:mainCRTStartup %QT%\lib\Qt6Core.lib %QT%\lib\Qt6Gui.lib %QT%\lib\Qt6Widgets.lib ^
 third_party\openvr\openvr_api.lib build\obj\ezroom.res d3d11.lib dxgi.lib d3dcompiler.lib user32.lib shell32.lib || exit /b 1
copy /y third_party\openvr\openvr_api.dll build\ >nul
if not exist build\fonts mkdir build\fonts
copy /y fonts\*.ttf build\fonts\ >nul
rem VC++ runtime next to the exe: PCs without "VC++ Redistributable" could not start the app
copy /y "%VCToolsRedistDir%x64\Microsoft.VC143.CRT\msvcp140*.dll" build\ >nul
copy /y "%VCToolsRedistDir%x64\Microsoft.VC143.CRT\vcruntime140*.dll" build\ >nul
if not exist build\Qt6Core.dll %QT%\bin\windeployqt.exe --release --no-translations --no-system-d3d-compiler --no-opengl-sw build\RoomSketch.exe >nul
rem ---- single-file RoomSketch.exe (dist\): only the files the app needs, LZMS-packed into a launcher ----
if exist build\stage rmdir /s /q build\stage
mkdir build\stage\platforms build\stage\imageformats build\stage\styles build\stage\fonts
for %%f in (RoomSketch.exe openvr_api.dll Qt6Core.dll Qt6Gui.dll Qt6Widgets.dll msvcp140.dll msvcp140_1.dll msvcp140_2.dll vcruntime140.dll vcruntime140_1.dll) do copy /y build\%%f build\stage\ >nul || exit /b 1
copy /y build\platforms\qwindows.dll build\stage\platforms\ >nul || exit /b 1
copy /y build\styles\qmodernwindowsstyle.dll build\stage\styles\ >nul
for %%f in (qgif.dll qjpeg.dll qico.dll) do copy /y build\imageformats\%%f build\stage\imageformats\ >nul
copy /y build\fonts\*.ttf build\stage\fonts\ >nul
cl /nologo /O2 /MT /EHsc /std:c++17 /utf-8 /DUNICODE /D_UNICODE /Fobuild\obj\ /Febuild\obj\pack.exe launcher\pack.cpp /link cabinet.lib || exit /b 1
build\obj\pack.exe build\stage build\obj\pack.bin || exit /b 1
rc /nologo /i res /fo build\obj\launcher.res launcher\launcher.rc || exit /b 1
if not exist dist mkdir dist
cl /nologo /O2 /MT /EHsc /std:c++17 /utf-8 /DUNICODE /D_UNICODE /guard:cf /GS /Fobuild\obj\ /Fedist\RoomSketch.exe launcher\launcher.cpp ^
 /link /SUBSYSTEM:WINDOWS /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA /GUARD:CF /MANIFESTUAC:"level='asInvoker' uiAccess='false'" build\obj\launcher.res cabinet.lib shell32.lib ole32.lib user32.lib || exit /b 1
rem ---- only dist\RoomSketch.exe is the release: drop the unpacked copy from build\ (obj\ stays) ----
del /q build\*.exe build\*.dll build\*.vrmanifest 2>nul
for %%d in (stage platforms imageformats styles fonts) do if exist build\%%d rmdir /s /q build\%%d
del /q build\obj\pack.bin build\obj\pack.exe 2>nul
echo OK
