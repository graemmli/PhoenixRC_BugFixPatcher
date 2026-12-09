# Code signing policy

Releases are signed with a [Certum](https://www.certum.eu) Open Source Code Signing certificate issued to
Martin Schraemli (Open Source Developer), the owner of this repository ([graemmli](https://github.com/graemmli)).

## What is signed

Only files built from the source code in this repository are signed:

- `Phoenix RC BugfixPatcher <version>.exe` – the patcher
- `X3DAudio1_7.dll` – the fix DLL

They are built by the GitHub Actions workflow [`.github/workflows/build.yml`](.github/workflows/build.yml)
when a release tag (`v*`) is pushed. The owner downloads these files, signs them personally
(with a timestamp) and attaches them to the GitHub release.
No third-party binaries are included.

## Team roles

This is a one-person project. All roles are held by the repository owner:

- Committers and reviewers: [graemmli](https://github.com/graemmli)
- Approvers: [graemmli](https://github.com/graemmli)

Changes from other people (pull requests) are reviewed by the owner before they are merged.

## Privacy

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it.

Neither the patcher nor the fix DLL has any network access. The DLL writes a local log file
(`Documents\PhoenixRC\d3d9proxy.log`) and nothing else leaves the computer.

## System changes

The patcher only changes files after the user clicks **Apply** or a sound button, and every
change can be undone in the patcher. See [What the patcher changes](README.md#what-the-patcher-changes).
