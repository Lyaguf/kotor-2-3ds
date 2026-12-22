@echo off
setlocal
cd /d "%~dp0"
set "target="
if /i "%~1"=="public" (
  set "target=public"
) else if /i "%~1"=="full" (
  set "target=build/EbonHawk-Full.elf romfs/scene.shbin"
) else (
  python tools\pack.py %* || exit /b 1
  set "target=EbonHawk.3dsx"
)
docker run --rm -v "%CD%:/project" -w /project devkitpro/devkitarm@sha256:116afba8df8453961de2936ffab20dd441edf4d682856c1ec8b0e53d7ed0bbf5 make %target% || exit /b 1
