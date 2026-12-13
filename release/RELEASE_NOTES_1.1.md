# Phoenix RC BugfixPatcher 1.1

**Code-signed:** the patcher and the fix DLL are signed by *Open Source Developer Schraemli Martin* (certificate by Certum, with timestamp). The files are built from this repository and signed by the owner, see the [Code signing policy](https://github.com/graemmli/PhoenixRC_BugFixPatcher/blob/main/CODE_SIGNING_POLICY.md).

Fix DLL version 2.8. For Phoenix RC 5.x and 6.0.

- Fixes missing textures / "ghost" aircraft after UAC prompts and VMRC windows (v5, v6)
- Fixes FPS drops in multiplayer after flying online for a while (v6)
- Optional: switch the sound codec from XAudio to OpenAL against random crashes to desktop (v5, v6)
- **New: Security fix (v5, v6).** Recommended for everyone, especially if you install models.

**Update recommended.** Run the new patcher once and click **Apply**: it updates the fix DLL to 2.8 and ticks the security fix. Your other settings stay as they are.

**Extract the ZIP** (it contains the folder `Phoenix RC BugfixPatcher 1.1`) and run `Phoenix RC BugfixPatcher 1.1.exe` in that folder (see also readme.txt) (needs administrator rights).
Everything can be undone with the patcher.

The [Phoenix RC Toolbox](https://github.com/graemmli/PhoenixRC_Toolbox) 1.0.4 contains the same patcher and fix DLL.

Because the patcher puts a DLL into a program folder, a virus scanner or SmartScreen may still warn until it is better known; this is a false positive (full source code in this repository).

SHA-256:
- `Phoenix_RC_BugfixPatcher_1.1.zip`: `6bdf317a27c0ca6c8df00b73e6a118bea125b7fa9edf707a5708fcaeebecc1d4`
- `Phoenix RC BugfixPatcher 1.1.exe`: `9ab87e0436174781bc890d7f068744f8ffd5b90b5b7c2a8866dc3aa023fa17d5`
- `X3DAudio1_7.dll`: `2748447c0fd6b7920d39f32fa091c5e94fa33a2214cdafb8aa8b2eff7e4a28dd`
