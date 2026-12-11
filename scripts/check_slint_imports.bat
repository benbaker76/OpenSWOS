@echo off
rem A built tool's .exe checked for imports Windows 10 before 1607 lacks (SystemParametersInfoForDpi:
rem Slint 1.17 unpatched). Windows refuses to start such an .exe there ("entry point not found").
rem
rem   scripts\check_slint_imports.bat <exe>
rem
rem Exit 0: fine (or dumpbin missing: said so, not checked). Exit 1: the import is there -- the .exe
rem is deleted, so no build ships it; build the patched Slint with scripts\build_slint_static.bat.
setlocal
if "%~1"=="" (echo check_slint_imports: no .exe given & exit /b 1)
if not exist "%~1" (echo check_slint_imports: no %~1 & exit /b 1)
where dumpbin >nul 2>&1
if errorlevel 1 (
  echo check_slint_imports: no dumpbin on PATH: %~nx1's imports not checked.
  exit /b 0
)
dumpbin /nologo /imports "%~1" | findstr /c:"SystemParametersInfoForDpi" >nul
if errorlevel 1 (
  echo check_slint_imports: %~nx1 starts on Windows 10 before 1607 too.
  exit /b 0
)
echo.
echo ************************************************************************************
echo  %~nx1 imports SystemParametersInfoForDpi: it would not start on Windows 10
echo  before 1607. The static Slint in use is not patched. Run once:
echo      scripts\build_slint_static.bat ^<the folder SLINT_STATIC_ROOT names^>
echo  then delete this tool's build_win_static folder and build again.
echo  The .exe was deleted: %~1
echo ************************************************************************************
del /q "%~1"
exit /b 1
