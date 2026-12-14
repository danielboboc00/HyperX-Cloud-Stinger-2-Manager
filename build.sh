#!/usr/bin/env bash
# Builds build/CloudStinger2Battery.exe and, if NSIS is there, the installer build/CloudStinger2Battery-Setup.exe.
#   Ubuntu / WSL:  sudo apt install g++-mingw-w64-x86-64 nsis
set -euo pipefail
cd "$(dirname "$0")/src"

cxx=${CXX:-x86_64-w64-mingw32-g++}
windres=${WINDRES:-x86_64-w64-mingw32-windres}
command -v "$cxx" >/dev/null || { echo "mingw-w64 not found. On Ubuntu: sudo apt install g++-mingw-w64-x86-64" >&2; exit 1; }

mkdir -p ../build
"$windres" -c 65001 app.rc -O coff -o ../build/app.res
"$cxx" -std=c++17 -D_WIN32_WINNT=0x0A00 -DNOMINMAX -DUNICODE -D_UNICODE -municode -mwindows \
    -Wall -Wextra -Wno-missing-field-initializers \
    -Os -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -Wl,--gc-sections -s -static \
    main.cpp draw.cpp hid.cpp audio.cpp soundtest.cpp ../build/app.res -o ../build/CloudStinger2Battery.exe \
    -lgdiplus -lwinmm -lhid -lsetupapi -lcfgmgr32 -lshcore -lshell32 -lole32 -luuid -ladvapi32 -lgdi32 -luser32
rm -f ../build/app.res
cp ../LICENSE.txt ../build/  # the MIT license has to travel with the exe

cd ..
if command -v makensis >/dev/null; then
    makensis -V2 installer.nsi
else
    echo "NSIS not found, so no installer was built. On Ubuntu: sudo apt install nsis" >&2
fi
ls -l build/
