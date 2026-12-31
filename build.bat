@echo off
rem -------------------------------------------------------------------
rem  build ShowCool (the InFact VM terminal), the kernel and the examples
rem -------------------------------------------------------------------
setlocal
cd /d "%~dp0"
if not exist bin mkdir bin
if not exist disk mkdir disk

echo [1/3] compiling showcool ...
g++ -std=c++17 -O2 -Wall -Wextra -o bin\showcool.exe ^
    src\isa.cpp src\vm.cpp src\host.cpp src\asm.cpp src\disasm.cpp src\showcool.cpp ^
    -static-libgcc -static-libstdc++
if errorlevel 1 goto :fail

echo [2/3] assembling the kernel ...
bin\showcool.exe --asm os\kernel.inf disk\kernel.bin
if errorlevel 1 goto :fail

echo [3/3] assembling the examples ...
for %%f in (examples\*.inf) do (
  bin\showcool.exe --asm "%%f" "disk\%%~nf.bin"
  if errorlevel 1 goto :fail
)

echo.
echo build ok.  start it with:  bin\showcool.exe --boot
exit /b 0

:fail
echo.
echo build FAILED
exit /b 1
