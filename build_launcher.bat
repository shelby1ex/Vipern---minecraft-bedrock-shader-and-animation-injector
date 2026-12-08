@echo off
setlocal
set "ROOT=%~dp0"
set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
  echo [error] vcvars64.bat not found.
  exit /b 1
)
if not exist "%ROOT%src\vendor\imgui\imgui.cpp" (
  echo [error] Missing required source: "%ROOT%src\vendor\imgui\imgui.cpp"
  echo [error] Run this script from the full Vipern folder. Do not copy the .bat by itself.
  exit /b 1
)
if not exist "%ROOT%src\launcher\main.cpp" (
  echo [error] Missing required source: "%ROOT%src\launcher\main.cpp"
  exit /b 1
)
call "%VCVARS%" >nul
if not exist "%ROOT%build\obj" mkdir "%ROOT%build\obj"

rem Application icon resource (Explorer / taskbar / titlebar).
pushd "%ROOT%src\launcher"
rc /nologo /fo "%ROOT%build\obj\vipern.res" "vipern.rc"
if errorlevel 1 (
  popd
  echo [error] icon resource compile failed.
  exit /b 1
)
popd

pushd "%ROOT%"
cl /nologo /std:c++20 /EHsc /O2 /MT /W3 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
  "%ROOT%src\launcher\main.cpp" ^
  "%ROOT%build\obj\vipern.res" ^
  "%ROOT%src\vendor\imgui\imgui.cpp" ^
  "%ROOT%src\vendor\imgui\imgui_draw.cpp" ^
  "%ROOT%src\vendor\imgui\imgui_tables.cpp" ^
  "%ROOT%src\vendor\imgui\imgui_widgets.cpp" ^
  "%ROOT%src\vendor\imgui\backends\imgui_impl_win32.cpp" ^
  "%ROOT%src\vendor\imgui\backends\imgui_impl_dx11.cpp" ^
  /I "%ROOT%src\vendor\imgui" /I "%ROOT%src\vendor\imgui\backends" ^
  /Fo:build\obj\ /Fe:build\Vipern.exe ^
  /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib ole32.lib advapi32.lib d3d11.lib dxgi.lib d3dcompiler.lib windowscodecs.lib dwmapi.lib psapi.lib winhttp.lib
if errorlevel 1 (
  popd
  echo [error] launcher build failed.
  exit /b 1
)
popd
echo [ok] built build\Vipern.exe
