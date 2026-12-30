# AGENTS.md

Instructions for AI coding agents working in this repository.

## Project

Simple Video Cutter — a minimal desktop application that cuts a fragment out of a video on keyframes, without
re-encoding (only an area of the picture is encoded again). `SPEC.md` is the reference for its behaviour.

## Current phase

- The whole of `SPEC.md` is implemented.
- `SPEC.md` describes only what the application does. Do not implement new features without the user's approval;
  an approved feature is added to `SPEC.md` as a requirement.

## Code layout

- `src/core` — static library `svc_core`, Qt Core only: marker rules, fragment file names, time format, keyboard
  layouts, areas of the picture. Testable logic without FFmpeg lives here.
- `src/media` — `svc_media`: `KeyframeFinder`, `cutFragment` (`VideoCropper` encodes an area of the picture)
  and `exportAudio` on the FFmpeg libraries.
- `src/app` — the executable: `MpvObject` (libmpv render API in Qt Quick), `AppController` (QML singleton `App`), QML
  in `src/app/qml`. QML/JavaScript holds presentation logic only.
- `tests` — Qt Test unit tests (one executable per area); sample videos in `tests/data`, made by
  `tests/data/make-samples.sh`.
- `scripts` — preparing Windows dependencies, packaging; `.github/workflows` — CI and releases.
- `third-party` — the libmpv build for Windows; the comment in `scripts/fetch-deps-windows.ps1` says how to update it.
- UI strings are English, wrapped in `qsTr()` (SPEC P-08).

## Build and test

- Windows: `scripts/fetch-deps-windows.ps1` once, then with `QT_ROOT_DIR` set to the Qt MSVC kit:
  `cmake --preset windows`, `cmake --build --preset windows`, `ctest --preset windows`. The executables are in
  `build/windows/RelWithDebInfo`.
- On the developer's machine `cmake` is often not on `PATH`: after the first configuration `CMAKE_COMMAND` in
  `build/windows/CMakeCache.txt` gives its folder (`ctest` is there too). Qt is in `C:/Qt/<version>/msvc2022_64`.
- Linux / macOS: the `unix` presets; libmpv and FFmpeg come from system packages (pkg-config).
- Run `ctest` after changing code or QML; add data-driven tests for new logic. The `qmllint` test fails on any
  qmllint warning in `src/app/qml`.
- Unit tests do not cover how mpv behaves. After a change in seeking or markers, run the application on
  `tests/data/sample.ts` as well as on an MP4 or MKV: containers without an index behave differently.
- The pre-commit hook (`.githooks/pre-commit`, enabled by `git config core.hooksPath .githooks`) builds and runs
  `ctest` before each commit that changes more than documentation; fix a failure instead of `--no-verify`.

## Key decisions (see `SPEC.md`, section 0)

- Stack: C++20 core, Qt 6 / QML UI (UI logic in JavaScript), libmpv for playback, FFmpeg libraries for cutting.
- Free software, GPL-3.0-or-later. Use only open source technologies and libraries with compatible licenses.
- Target platforms: Windows, Linux and macOS.
- The sibling project AF Video Player (`../af-video-player-v2`) uses the same stack: reuse its solutions for the
  libmpv integration, dependencies, packaging and CI where they fit.

## Files

- `README.md` — project overview.
- `SPEC.md` — specification: principles and decisions (`P-xx`), functionality (`F-xx`), technology stack.
- `THIRD-PARTY.md` — third-party libraries in the release packages and their licenses; installed next to `LICENSE`.
  Update it when the bundled libraries or their sources change.
- `AGENTS.md` — this file.

## Documentation rules

- All documentation, code, code comments and commit messages are in **English**.
- The documentation must not promise any warranty or guarantee from the developer: describe behaviour and goals,
  not guarantees.
- IDs in `SPEC.md` are never renumbered or reused; add new items with the next free number (new questions start at
  `Q-06`). Obsolete items may be removed, leaving a gap in the numbering.
- When a decision is made in a discussion, record it in `SPEC.md`.

## Versioning

- The version is `project(VERSION ...)` in the root `CMakeLists.txt`.
- After every code change, increment the build number (the last number of the version) in the same commit.
  Documentation-only changes do not bump it.
- Each time the version changes, tell the user the new value in chat.
- Each new version gets a lightweight tag `v<version>` (for example `v1.2.3`) on the commit that sets it, created
  right after that commit.

## Git

- Commit logically complete changes with meaningful messages.
- Never push and never suggest pushing; push only on an explicit request.
- When pushing the branch, push the tag of the latest version with it: `git push origin <branch> v<version>`. Push
  only that tag, not `--tags`. A pushed `v*` tag starts the Release workflow (a GitHub release with the packages).
