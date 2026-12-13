  ___ _                  _     ___  ___   ___           ___ _       ___      _      _
 | _ \ |_  ___  ___ _ _ (_)_ _| _ \/ __| | _ )_  _ __ _| __(_)_ __ | _ \__ _| |_ __| |_  ___ _ _
 |  _/ ' \/ _ \/ -_) ' \| \ \ /   / (__  | _ \ || / _` | _|| \ \ / |  _/ _` |  _/ _| ' \/ -_) '_|
 |_| |_||_\___/\___|_||_|_/_\_\_|_\\___| |___/\_,_\__, |_| |_/_\_\ |_| \__,_|\__\__|_||_\___|_|
 | |__ _  _   __ _ __| |_   ____  _ _ _  __| |__ _|___/   / _| |_  _ ___ _ _
 | '_ \ || | / _| '_ \  _| (_-< || | ' \/ _` / _` | || | |  _| | || / -_) '_|
 |_.__/\_, | \__| .__/\__| /__/\_,_|_||_\__,_\__,_|\_, | |_| |_|\_, \___|_|
       |__/     |_|                                |__/         |__/

Phoenix RC BugfixPatcher @VERSION@
==================================

Community bug fixes for the RC flight simulator Phoenix RC 5.x and 6.0.
No Phoenix program file is modified, and everything can be undone.


WHAT IT FIXES
-------------
- Device lost fix (v5, v6): missing textures and "ghost" aircraft in multiplayer
  after a Windows UAC prompt, a VMRC window or Ctrl+Alt+Del while flying.
- Input fix (v6): the frame rate drops after flying online for a while.
- OpenAL sound (v5, v6): switches the sound codec from XAudio to OpenAL against
  random crashes to desktop.
- Security fix (v5, v6, new in 1.1): recommended.


HOW TO USE
----------
1. Close Phoenix RC.
2. Start "Phoenix RC BugfixPatcher @VERSION@.exe" from this folder
   (keep X3DAudio1_7.dll next to it). It needs administrator rights.
3. Tick the fixes you want for each Phoenix version and click "Apply".
4. For the sound fix click "Use OpenAL sound".

Phoenix installations are found automatically. If yours is not listed,
use "Add folder...".


UNDO
----
Untick everything and click "Apply". The fix DLL and its settings file are
removed. The sound setting stays on OpenAL; you can change it in the Phoenix
settings afterwards.


WHAT IS CHANGED
---------------
In each Phoenix folder:  X3DAudio1_7.dll (the fix) and PhoenixFix.ini (settings).
With the sound fix:      Documents\PhoenixRC\Settings\options.sim (XAudio -> OpenAL).
Log file:                Documents\PhoenixRC\d3d9proxy.log
The patcher and the fix have no network access and collect no data.


VIRUS WARNINGS
--------------
The patcher and the fix DLL are code-signed (Open Source Developer Schraemli
Martin). Windows SmartScreen or a virus scanner may still warn about the
patcher, because it puts a DLL into a program folder. This is a false
positive. SmartScreen:
"More info" -> "Run anyway". The full source code is public (see below).


MORE INFORMATION
----------------
Source code, details and bug reports:
  https://github.com/graemmli/PhoenixRC_BugFixPatcher

Phoenix RC online servers:
  https://www.flugsimulatoren.ch/

Unofficial, not affiliated with the makers of Phoenix RC. Use at your own risk.
MIT License. (c) 2026 Martin Schraemli (cpt sunday flyer)
