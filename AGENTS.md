# AGENTS.md

Instructions for AI coding agents working in this repository.

## Project

Simple Video Cutter — a minimal desktop application that cuts a fragment out of a video on keyframes, without
re-encoding. `SPEC.md` is the reference for its behaviour.

## Current phase

- The functionality is being described: `SPEC.md` is a draft and there is no code yet. Do not start implementing
  until the user approves the specification.
- `SPEC.md` describes only what the application does. Do not implement new features without the user's approval;
  an approved feature is added to `SPEC.md` as a requirement.

## Key decisions (see `SPEC.md`, section 0)

- Stack: C++20 core, Qt 6 / QML UI (UI logic in JavaScript), libmpv for playback, FFmpeg libraries for cutting.
- Free software, GPL-3.0-or-later. Use only open source technologies and libraries with compatible licenses.
- Target platforms: Windows, Linux and macOS.
- The sibling project AF Video Player (`../af-video-player-v2`) uses the same stack: reuse its solutions for the
  libmpv integration, dependencies, packaging and CI where they fit.

## Files

- `SPEC.md` — specification: principles and decisions (`P-xx`), functionality (`F-xx`), technology stack,
  questions to confirm (`Q-xx`).
- `AGENTS.md` — this file.

## Documentation rules

- All documentation, code, code comments and commit messages are in **English**.
- The documentation must not promise any warranty or guarantee from the developer: describe behaviour and goals,
  not guarantees.
- IDs in `SPEC.md` are never renumbered or reused; add new items with the next free number. Obsolete items may be
  removed, leaving a gap in the numbering.
- When a decision is made in a discussion, record it in `SPEC.md`.

## Git

- Commit logically complete changes with meaningful messages.
- Never push and never suggest pushing; push only on an explicit request.
