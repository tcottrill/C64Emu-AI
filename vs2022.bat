@echo off
rem Generates a solution for the newest Visual Studio installed and opens it:
rem build\vs2026\C64Emu.slnx (Visual Studio 2026) or build\vs2022\C64Emu.sln (2022).
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\make-vs2022.ps1" -Open %*
