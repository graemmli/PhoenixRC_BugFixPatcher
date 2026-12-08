#!/bin/sh
# Builds with Zig 0.13.0 (in tools/; other Zig: ZIG=/path/zig.exe ./build.sh)
#   X3DAudio1_7.dll                        - release fix DLL (no profiler), shipped next to the patcher
#   dev/X3DAudio1_7.dll                    - development DLL with measuring mode (d3d9proxy_profile.txt)
#   dinput8.dll                            - alternative loader name (v6 only, not used)
#   "Phoenix RC BugfixPatcher 0.6 beta.exe" - GUI, loads X3DAudio1_7.dll from its own folder
#   dist/Phoenix_RC_BugfixPatcher_0.6_beta.zip - exe + DLL for download
cd "$(dirname "$0")"
Z="${ZIG:-tools/zig-windows-x86_64-0.13.0/zig.exe}"
[ -x "$Z" ] || Z=zig   # fall back to zig on PATH
F="-target x86-windows-gnu -O2 -s"
PATCHER="Phoenix RC BugfixPatcher 0.6 beta.exe"
ZIP="dist/Phoenix_RC_BugfixPatcher_0.6_beta.zip"
mkdir -p dev dist
"$Z" cc $F -shared -Wno-dll-attribute-on-redeclaration -DPROXY_X3DAUDIO d3d9fix.c fixdll.rc x3daudio1_7.def -o X3DAudio1_7.dll -lwinmm || exit 1
"$Z" cc $F -shared -Wno-dll-attribute-on-redeclaration -DPROXY_X3DAUDIO -DFIX_PROFILER d3d9fix.c fixdll.rc x3daudio1_7.def -o dev/X3DAudio1_7.dll -lwinmm || exit 1
"$Z" cc $F -shared -Wno-dll-attribute-on-redeclaration d3d9fix.c dinput8.def -o dinput8.dll -lwinmm || exit 1
"$Z" cc $F -municode -Wl,--subsystem,windows patcher.c patcher.rc -o "$PATCHER" -lshell32 -lole32 -lgdi32 -luser32 || exit 1
rm -f *.lib *.pdb dev/*.lib dev/*.pdb
rm -f "$ZIP"
powershell -NoProfile -Command "Compress-Archive -Path '$PATCHER','X3DAudio1_7.dll' -DestinationPath '$ZIP'" || exit 1
ls -l "$ZIP"
