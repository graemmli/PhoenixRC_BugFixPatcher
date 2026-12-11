# Phoenix RC BugfixPatcher 1.0.1

**Code-signed:** the patcher and the fix DLL are signed by *Open Source Developer Schraemli Martin* (certificate by Certum, with timestamp). The files are built from this repository by GitHub Actions and signed by the owner, see the [Code signing policy](https://github.com/graemmli/PhoenixRC_BugFixPatcher/blob/main/CODE_SIGNING_POLICY.md).

Fix DLL version 2.7 (same fixes as 1.0). For Phoenix RC 5.x and 6.0.

- Fixes missing textures / "ghost" aircraft after UAC prompts and VMRC windows (v5, v6)
- Fixes FPS drops in multiplayer after flying online for a while (v6)
- Optional: switch the sound codec from XAudio to OpenAL against random crashes to desktop (v5, v6)

**New in 1.0.1**
- Code-signed
- Recognises Phoenix installations with the Emu enabled (simulator renamed to PhoenixRC.exe)

**Extract the ZIP** (it contains the folder `Phoenix RC BugfixPatcher 1.0.1`) and run `Phoenix RC BugfixPatcher 1.0.1.exe` in that folder (see also readme.txt) (needs administrator rights).
Everything can be undone with the patcher. If you already use fix version 2.7, nothing needs to be reinstalled.

Because the patcher puts a DLL into a program folder, a virus scanner or SmartScreen may still warn until it is better known; this is a false positive (full source code in this repository).

SHA-256:
- `Phoenix_RC_BugfixPatcher_1.0.1.zip`: `597dd7f74d35a94eee21a1928e3f3eddc9b0d6eaa802ba52437bd333fce228d8`
- `Phoenix RC BugfixPatcher 1.0.1.exe`: `503e9c4280656144d80e4013f2a1c59c0b50f230b6e7406c99e78dbdc406257c`
- `X3DAudio1_7.dll`: `4cfad3ea24628cbb2080ad2356049adeb2121fefc4eb6a329931735112d2f4af`
