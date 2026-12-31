@echo off
rem start ShowCool and boot the InFact OS straight away
cd /d "%~dp0"
if not exist bin\showcool.exe (
  echo showcool.exe not found - run build.bat first
  exit /b 1
)
bin\showcool.exe --boot
