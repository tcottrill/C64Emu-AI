@echo off
REM =============================================================================
REM run_tests.bat - build and run standalone unit tests for C64Emu.
REM
REM Self-contained: sets up the MSVC dev environment via vcvars64.bat, then
REM compiles each test executable and runs it. Exes are written into tests\.
REM
REM To add a new test: copy a CALL :build_run block below and adjust the exe
REM name and the source list.
REM =============================================================================
setlocal EnableDelayedExpansion

REM --- Locate project root (parent of this tests\ folder) -----------------------
set "TESTS_DIR=%~dp0"
set "ROOT=%TESTS_DIR%.."

REM --- Set up the MSVC build environment ---------------------------------------
set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
    echo ERROR: vcvars64.bat not found at "%VCVARS%"
    exit /b 1
)
call "%VCVARS%" >nul 2>&1
if errorlevel 1 (
    echo ERROR: failed to initialize MSVC environment.
    exit /b 1
)

set "CXXFLAGS=/nologo /std:c++17 /EHsc /I."
set "RESID=resid16\envelope.cc resid16\extfilt.cc resid16\filter.cc resid16\sid.cc resid16\voice.cc resid16\wave.cc"
set "FAILED=0"

pushd "%ROOT%"

REM --- VIA 6522 smoke test -----------------------------------------------------
call :build_run test_via6522 "tests\test_via6522.cpp via6522.cpp sys_log.cpp"

REM --- VIA 6522 full behavior suite (69 checks, shared with the PET project) -----
call :build_run test_via6522_full "tests\test_via6522_full.cpp via6522.cpp"

REM --- 6502 cycle-accurate hook unit tests -------------------------------------
call :build_run test_cycle_accuracy "tests\test_cycle_accuracy.cpp cpu_6502.cpp sys_log.cpp"

REM --- CIA 6526 timer/IFR timing (Lorenz model), regression guard for the Lorenz suite results
call :build_run test_cia "tests\test_cia.cpp cia_6526.cpp"
call :build_run test_cia_serial "tests\test_cia_serial.cpp cia_6526.cpp"
call :build_run test_disk_surface "tests\test_disk_surface.cpp gcr_disk.cpp"
call :build_run test_disk_bits "tests\test_disk_bits.cpp gcr_disk.cpp"
call :build_run test_host_settings "tests\test_host_settings.cpp iniFile.cpp"
call :build_run test_pad_to_joystick "tests\test_pad_to_joystick.cpp host\input\pad_to_joystick.cpp"
call :build_run test_compatibility "tests\test_compatibility.cpp commodore64.cpp commodore1541.cpp c1541_lle.cpp gcr_disk.cpp via6522.cpp cia_6526.cpp VICII.cpp sid_6581.cpp cpu_6502.cpp host\input\padin_xinput.cpp host\input\pad_to_joystick.cpp sys_log.cpp %RESID% xinput.lib"

REM --- VIC-II CPU-visible timing (BA, bad lines, sprite DMA, raster IRQ) vs VICE tables
call :build_run test_vicii "tests\test_vicii.cpp VICII.cpp"

REM --- Klaus Dormann 6502 functional test (NMOS). Auto-points at the sibling
REM 6502_Klaus_tests_c6502 checkout; SKIPs gracefully when KLAUS_BIN is unset.
if exist "%ROOT%\..\6502_Klaus_tests_c6502\6502_65C02_functional_tests-master\bin_files\6502_functional_test.bin" set "KLAUS_BIN=%ROOT%\..\6502_Klaus_tests_c6502\6502_65C02_functional_tests-master\bin_files\6502_functional_test.bin"
call :build_run test_klaus "tests\test_klaus.cpp cpu_6502.cpp sys_log.cpp"

REM --- c1541 boot test ---------------------------------------------------------
REM Auto-point the boot test at the real DOS ROM if present so it validates
REM instead of skipping. The test SKIPs gracefully when DOS1541_ROM is unset.
if exist "%~dp0..\x64\Release\roms\dos1541" set "DOS1541_ROM=%~dp0..\x64\Release\roms\dos1541"
call :build_run test_c1541_boot "tests\test_c1541_boot.cpp c1541_lle.cpp gcr_disk.cpp via6522.cpp cpu_6502.cpp sys_log.cpp"

REM --- IEC ATN-interrupt regression (the OPEN15,8,15 hang) ----------------------
REM Asserts the drive services its VIA1 CA1 (ATN) IRQ and answers on DATA.
call :build_run diag_iec "tests\diag_iec.cpp c1541_lle.cpp gcr_disk.cpp via6522.cpp cpu_6502.cpp sys_log.cpp"

REM --- Full-system end-to-end: real C64 KERNAL talks to real 1541 DOS over IEC.
REM Runs OPEN15,8,15 + read status; expects "73,CBM DOS V2.6 1541,00,00".
REM Needs the DOS ROM (auto-detected above) and links the whole emulator.
if defined DOS1541_ROM call :build_run diag_system "tests\diag_system.cpp commodore64.cpp VICII.cpp sid_6581.cpp %RESID% cia_6526.cpp commodore1541.cpp c1541_lle.cpp gcr_disk.cpp via6522.cpp cpu_6502.cpp sys_log.cpp host\input\padin_xinput.cpp host\input\pad_to_joystick.cpp"

REM --- GCR 4-to-5 codec round-trip + zero-run invariant ------------------------
REM Auto-point the codec test at the real test disk if present so it also runs
REM the D64 mount/track-build section. The test SKIPs gracefully when unset.
if exist "%~dp0..\x64\Release\games\Telengard.d64" set "D64_PATH=%~dp0..\x64\Release\games\Telengard.d64"
call :build_run test_gcr "tests\test_gcr.cpp gcr_disk.cpp sys_log.cpp"

REM --- D64 error-info bytes: FDC error codes stamped into the rebuilt GCR --------
call :build_run test_d64err "tests\test_d64err.cpp gcr_disk.cpp sys_log.cpp"

REM --- Full-system disk read: mount a .d64 and LOAD"$",8; expects a real directory.
if defined DOS1541_ROM if defined D64_PATH call :build_run diag_dir "tests\diag_dir.cpp commodore64.cpp VICII.cpp sid_6581.cpp %RESID% cia_6526.cpp commodore1541.cpp c1541_lle.cpp gcr_disk.cpp via6522.cpp cpu_6502.cpp sys_log.cpp host\input\padin_xinput.cpp host\input\pad_to_joystick.cpp"

REM --- Cartridge banking (ROML/ROMH respect LORAM/HIRAM; Ultimax writes) --------
call :build_run test_cart "tests\test_cart.cpp commodore64.cpp VICII.cpp sid_6581.cpp %RESID% cia_6526.cpp commodore1541.cpp c1541_lle.cpp gcr_disk.cpp via6522.cpp cpu_6502.cpp sys_log.cpp host\input\padin_xinput.cpp host\input\pad_to_joystick.cpp"

REM --- Disk swap: after changing disks the head must serve the NEW disk's GCR ----
if defined DOS1541_ROM if exist "%~dp0..\x64\Release\games\Decathlon (1983)(Activision).d64" call :build_run diag_swap "tests\diag_swap.cpp commodore64.cpp VICII.cpp sid_6581.cpp %RESID% cia_6526.cpp commodore1541.cpp c1541_lle.cpp gcr_disk.cpp via6522.cpp cpu_6502.cpp sys_log.cpp host\input\padin_xinput.cpp host\input\pad_to_joystick.cpp"

REM --- Reset with a fastloader in the drive: the Reset button (hard_reset) must free the drive
if defined DOS1541_ROM if defined D64_PATH call :build_run diag_reset_load "tests\diag_reset_load.cpp commodore64.cpp VICII.cpp sid_6581.cpp %RESID% cia_6526.cpp commodore1541.cpp c1541_lle.cpp gcr_disk.cpp via6522.cpp cpu_6502.cpp sys_log.cpp host\input\padin_xinput.cpp host\input\pad_to_joystick.cpp xinput.lib"

REM --- SAVE round-trip: write a file to a COPY of a .d64 and verify it persists ---
if defined DOS1541_ROM if defined D64_PATH call :build_run diag_save "tests\diag_save.cpp commodore64.cpp VICII.cpp sid_6581.cpp %RESID% cia_6526.cpp commodore1541.cpp c1541_lle.cpp gcr_disk.cpp via6522.cpp cpu_6502.cpp sys_log.cpp host\input\padin_xinput.cpp host\input\pad_to_joystick.cpp"

popd

echo.
if "%FAILED%"=="0" (
    echo ALL TESTS PASSED
    exit /b 0
) else (
    echo SOME TESTS FAILED
    exit /b 1
)

REM =============================================================================
REM :build_run  <exe_name>  "<source list>"
REM Compiles the given sources to tests\<exe_name>.exe and runs it.
REM =============================================================================
:build_run
set "EXE=tests\%~1.exe"
echo.
echo === Building %~1 ===
cl %CXXFLAGS% %~2 /Fe:%EXE% /Fo:tests\ %~3
if errorlevel 1 (
    echo BUILD FAILED: %~1
    set "FAILED=1"
    goto :eof
)
echo === Running %~1 ===
"%EXE%"
REM Exit code 77 = the test could not run (missing input file): skipped, not passed.
if errorlevel 78 goto :test_failed
if errorlevel 77 (
    echo TEST SKIPPED: %~1
    set /a SKIPPED+=1
    goto :eof
)
if errorlevel 1 goto :test_failed
goto :eof
:test_failed
echo TEST FAILED: %~1
set "FAILED=1"
goto :eof
