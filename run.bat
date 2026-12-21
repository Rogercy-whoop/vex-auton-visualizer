@echo off
REM See where your autonomous routines go.
REM
REM   double-click this file and choose your VEXcode project folder, or
REM   drag the project folder onto it.
REM
REM Results go to results\<project name>, and open in your browser.
if "%~1"=="" (
  powershell -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0tools\build.ps1" -Run
) else (
  powershell -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0tools\build.ps1" -Run -Project "%~1"
)
if not defined VEXSIM_NOPAUSE pause
