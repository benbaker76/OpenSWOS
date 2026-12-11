@echo off
rem Build the static Slint OpenSWOS Setup links (openswos-setup.exe), in
rem one go: Slint's source, the patch for Windows 10 before 1607, configure, build, install.
rem
rem   scripts\build_slint_static.bat [install folder] [source folder]
rem
rem   install folder  where the setup looks for it (SLINT_STATIC_ROOT); default SLINT_STATIC_ROOT,
rem                   else the setup's own default D:\Projects\GitHub\slint\install\windows-x64-static
rem   source folder   Slint's checkout; default the install folder with -src after it. Made by a
rem                   clone when missing; one already there must be at v%SLINT_VERSION%.
rem
rem Run it in an "x64 Native Tools Command Prompt for VS" (2022 or 2026). Needs Git, CMake and Rust
rem (https://rustup.rs, stable-x86_64-pc-windows-msvc). Run it again any time: a patched checkout
rem and a configured build stay, only what changed is built. Then build the setup as always, with
rem SLINT_STATIC_ROOT set to the install folder. Background: docs\SLINT_STATIC.md.
setlocal EnableDelayedExpansion

set SLINT_VERSION=1.17.1
set PATCH=%~dp0..\tools\swosdata\patches\slint-%SLINT_VERSION%-windows-1511.patch
for %%I in ("!PATCH!") do set PATCH=%%~fI

set INSTALL=%~1
if "!INSTALL!"=="" set INSTALL=%SLINT_STATIC_ROOT%
if "!INSTALL!"=="" set INSTALL=D:\Projects\GitHub\slint\install\windows-x64-static
for %%I in ("!INSTALL!") do set INSTALL=%%~fI
set SRC=%~2
if "!SRC!"=="" set SRC=!INSTALL!-src
for %%I in ("!SRC!") do set SRC=%%~fI

echo build_slint_static: Slint %SLINT_VERSION%
echo   source:  !SRC!
echo   install: !INSTALL!
echo.

rem ---- what it needs ----
if "%VCINSTALLDIR%"=="" (
  echo build_slint_static: run this in an "x64 Native Tools Command Prompt for VS" ^(Start menu^).
  exit /b 1
)
for %%T in (git cmake cargo) do (
  where %%T >nul 2>&1
  if errorlevel 1 (
    echo build_slint_static: %%T not found.
    if "%%T"=="cargo" echo   Rust: https://rustup.rs ^(stable-x86_64-pc-windows-msvc^), then open a new prompt.
    exit /b 1
  )
)
if not exist "!PATCH!" (
  echo build_slint_static: no patch at !PATCH!
  exit /b 1
)
set GENERATOR=
if "%VisualStudioVersion%"=="17.0" set GENERATOR=Visual Studio 17 2022
if "%VisualStudioVersion%"=="18.0" set GENERATOR=Visual Studio 18 2026
if "!GENERATOR!"=="" (
  echo build_slint_static: Visual Studio %VisualStudioVersion% unknown here: 2022 ^(17.0^) or 2026 ^(18.0^).
  exit /b 1
)

rem ---- Slint's source, at the version ----
if not exist "!SRC!\.git" (
  echo == cloning Slint v%SLINT_VERSION%
  git clone --depth 1 --branch v%SLINT_VERSION% https://github.com/slint-ui/slint "!SRC!"
  if errorlevel 1 exit /b 1
)
set TAG=
for /f "delims=" %%V in ('git -C "!SRC!" describe --tags --exact-match 2^>nul') do set TAG=%%V
if not "!TAG!"=="v%SLINT_VERSION%" (
  echo build_slint_static: !SRC! is not at v%SLINT_VERSION% ^(it is at "!TAG!"^).
  echo   Use another source folder, or: git -C "!SRC!" checkout v%SLINT_VERSION%
  exit /b 1
)

rem ---- the patch ----
set LIBRS=!SRC!\internal\backends\winit\lib.rs
findstr /c:"SystemParametersInfoForDpiFn" "!LIBRS!" >nul 2>&1
if errorlevel 1 (
  echo == applying !PATCH!
  git -C "!SRC!" apply --ignore-whitespace "!PATCH!"
  if errorlevel 1 (
    echo build_slint_static: the patch does not apply to !SRC!.
    exit /b 1
  )
) else (
  echo == the patch is in already
)
findstr /c:"SystemParametersInfoForDpiFn" "!LIBRS!" >nul 2>&1
if errorlevel 1 (
  echo build_slint_static: !LIBRS! is still unpatched.
  exit /b 1
)

rem ---- configure (once), build, install ----
if not exist "!SRC!\build-static\CMakeCache.txt" (
  echo == configuring ^(!GENERATOR!^)
  cmake -S "!SRC!" -B "!SRC!\build-static" -G "!GENERATOR!" -A x64 ^
    -DBUILD_SHARED_LIBS=OFF ^
    -DSLINT_FEATURE_BACKEND_WINIT=ON -DSLINT_FEATURE_BACKEND_QT=OFF ^
    -DSLINT_FEATURE_RENDERER_FEMTOVG=ON -DSLINT_FEATURE_RENDERER_SOFTWARE=ON ^
    -DSLINT_FEATURE_RENDERER_SKIA=OFF ^
    -DSLINT_FEATURE_COMPILER=ON -DSLINT_FEATURE_INTERPRETER=OFF ^
    -DSLINT_FEATURE_ACCESSIBILITY=ON
  if errorlevel 1 exit /b 1
)
echo == building ^(Rust compiles all of Slint: the first time takes a while^)
cmake --build "!SRC!\build-static" --config Release
if errorlevel 1 exit /b 1
echo == installing
cmake --install "!SRC!\build-static" --config Release --prefix "!INSTALL!"
if errorlevel 1 exit /b 1
if not exist "!INSTALL!\lib\slint_cpp.lib" (
  echo build_slint_static: no !INSTALL!\lib\slint_cpp.lib after the install.
  exit /b 1
)

echo.
echo build_slint_static: done, Slint %SLINT_VERSION% patched in !INSTALL!
echo Next:
echo   set SLINT_STATIC_ROOT=!INSTALL!
echo   rmdir /s /q tools\swosdata\build_win_static        ^(once: the old link^)
echo   then build the setup as always. Its build checks the .exe itself.
endlocal
