# Phoenix RC BugfixPatcher

Community bug fixes for the RC flight simulator **Phoenix RC** (versions 5.x and 6.0),
which is no longer maintained by its original developer.

The patcher finds your Phoenix installations, installs a small fix DLL next to the
simulator and lets you switch every fix on and off – or remove everything again.
**No Phoenix program file is modified.**

Maintained by cpt sunday flyer, who also runs the revived Phoenix RC online servers –
see [flugsimulatoren.ch](https://www.flugsimulatoren.ch/).

## What it fixes

| Fix | Versions | Problem |
|---|---|---|
| Device lost fix | v5, v6 | After a Windows UAC prompt, a VMRC window or Ctrl+Alt+Del while flying, textures went missing: the sticks disappeared from the transmitter window and other pilots' aircraft turned into "ghosts" in multiplayer (only rotors/propellers visible). |
| Input fix | v6 | The frame rate dropped after flying online for a while (e.g. 160 → 120 FPS). |
| OpenAL sound | v5, v6 | With the XAudio sound codec the simulator sometimes closed without any error message (crash to desktop). The patcher switches the codec to OpenAL. *Feedback welcome – it is not confirmed yet that this removes all of these crashes.* |
| Security fix | v5, v6 | New in 1.1. Recommended for everyone who installs models. |

## Download and use

Download the ZIP from the [Releases](../../releases) page.

1. Close Phoenix RC.
2. Extract the ZIP (it contains the folder `Phoenix RC BugfixPatcher 1.1` with a short `readme.txt`) and run
   `Phoenix RC BugfixPatcher 1.1.exe` in that folder.
   It needs administrator rights, because Phoenix is installed under *Program Files*.
3. Tick the fixes you want for each Phoenix version and click **Apply**.
4. For the sound fix click **Use OpenAL sound**. If XAudio gets selected again later in
   Phoenix, the fix switches it back to OpenAL at the next start.
   **Allow XAudio again** turns this off.

Installations are found automatically (uninstall entry and a scan of the fixed drives).
If yours is somewhere unusual, use **Add folder…**. Several versions on one PC (v5 and v6)
are handled separately.

### Undo
Untick everything and click **Apply**: the DLL and its settings file are removed and the
installation is back to original. The sound setting stays on OpenAL; you can change it in
the Phoenix settings after undoing the patch (or after clicking **Allow XAudio again**).

### Virus warnings
From version 1.0.1 the patcher and the fix DLL are code-signed (publisher: *Open Source Developer
Schraemli Martin*, certificate by Certum), see the [Code signing policy](CODE_SIGNING_POLICY.md).
Because the patcher puts a DLL into a program folder, some virus scanners (Microsoft Defender's
cloud check, Chrome's download check) may still flag it as suspicious until it is better known.
It is a false positive. The full source code is in this repository. If Windows SmartScreen warns
when you start the patcher: *More info → Run anyway*.

## What the patcher changes

In each Phoenix folder it creates:
- `X3DAudio1_7.dll` – the fix DLL (if a different file with this name already exists, it
  is kept as `X3DAudio1_7.dll.orig` and restored on removal)
- `PhoenixFix.ini` – which fixes are on

In `Documents\PhoenixRC\Settings\options.sim` (only with the sound fix) the line
`options.default_soundLibrary = "XAudio"` is changed to `"OpenAL"`. Other values
("Disable sound", DirectSound) are left alone.

The DLL writes a log to `Documents\PhoenixRC\d3d9proxy.log` (overwritten at every start).
It has no network access and collects no data.

`PhoenixFix.ini`:

    [Fixes]
    DeviceLostFix=1
    InputFix=1
    ForceOpenAL=0
    SecurityFix=1

## How it works

Phoenix's `Simulator.exe` imports `X3DAudio1_7.dll`. A copy in the program folder is loaded
instead of the Windows one; its two exports (`X3DAudioInitialize`, `X3DAudioCalculate`) just
jump to the original in the system folder, so sound is unaffected. When loaded, the DLL
redirects two imports of `Simulator.exe`:

- **`d3d9!Direct3DCreate9`** – the main device is created with **Direct3D 9Ex**, which is not
  lost when Windows switches desktops, so Phoenix never runs its broken device-reset code.
  - `D3DPOOL_MANAGED` does not exist in 9Ex; it is emulated with system-memory shadow copies
    (buffers: DEFAULT|DYNAMIC with upload on Unlock; textures: SYSTEMMEM copy + UpdateSurface).
  - `IDirect3DDevice9Ex` is hidden from d3dx9, which would otherwise refuse MANAGED resources.
  - "Occluded" from Present is reported as `S_OK`.
  - d3d9 rewrites device vtables at runtime, so the device functions are hot-patched instead
    of the vtable entries. If an overlay (e.g. RivaTuner) already hooked a function, the fix
    chains behind it.
  - If anything fails, the device is created the normal way (as without the fix).
- **`dinput8!DirectInput8Create`** (v6) – Phoenix calls Acquire/GetDeviceState/Unacquire
  for every controller every frame, which became expensive over time. For game controllers
  Unacquire becomes a no-op and "already acquired" is reported as success. Keyboard and
  mouse are unchanged.

Why not a `d3d9.dll` proxy? A proxy with that name halved the frame rate even when it did
nothing, so the fix loads under a different DLL name.

## Building

Needs [Zig 0.13.0](https://ziglang.org/download/) (used as a C compiler for 32-bit Windows)
and Git Bash:

    ./build.sh                          # Zig in tools/zig-windows-x86_64-0.13.0/
    ZIG=/path/to/zig.exe ./build.sh     # or any other location

Output:
- `X3DAudio1_7.dll` – fix DLL (`d3d9fix.c`)
- `Phoenix RC BugfixPatcher <version>.exe` – patcher GUI (`patcher.c`), loads the DLL from its own folder
- `dist/Phoenix_RC_BugfixPatcher_<version>.zip` – folder with both files and `readme.txt` (from the template `readme.txt`) for distribution
- `dev/X3DAudio1_7.dll` – development build with a sampling profiler
  (create an empty `Documents\PhoenixRC\d3d9proxy_profile.txt` to enable it)

Versions are set in `version.h`. Releases are built by GitHub Actions
([`.github/workflows/build.yml`](.github/workflows/build.yml)) from a `v*` tag.

## Code signing policy

Releases are signed with a Certum Open Source Code Signing certificate issued to
Martin Schraemli (Open Source Developer).
Details, team roles and privacy statement: [Code signing policy](CODE_SIGNING_POLICY.md).

## Disclaimer

Unofficial, not affiliated with the makers of Phoenix RC. Use at your own risk.
Licensed under the MIT License, see [LICENSE](LICENSE).
No Phoenix files are included or modified.

Questions and bug reports: please open an [issue](../../issues), or write to martin@schraemli.com.

— Martin Schraemli (cpt sunday flyer), [flugsimulatoren.ch](https://www.flugsimulatoren.ch/)
