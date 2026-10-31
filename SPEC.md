# Simple Video Cutter specification

> Status: **draft**. The functionality is under discussion, there is no code yet.

The document has these parts:

0. [Principles and decisions](#0-principles-and-decisions)
1. [Functionality](#1-functionality) — what the application does.
2. [Out of scope](#2-out-of-scope) — what it deliberately does not do.
3. [Technology stack](#3-technology-stack) — the chosen stack and technical notes.
4. [Questions to confirm](#4-questions-to-confirm) — defaults that still need the user's decision.

Items are numbered (`P-xx`, `F-xx`, `Q-xx`) so that they can be referenced. Numbers are never reused, so the
numbering may have gaps.

---

## 0. Principles and decisions

- **P-01. Purpose.** A minimal desktop application: open a video, mark the start and the end of a fragment, save
  the fragment to a new file.
- **P-02. No re-encoding.** Streams are copied as they are, so the fragment has the same codecs and the same
  quality as the source, and cutting takes about as long as copying the data.
- **P-03. Keyframes only.** Both ends of a fragment lie on keyframes of the video stream. Frame-accurate cutting
  is not supported, because it would need re-encoding (P-02).
- **P-04. Cross-platform.** Windows, Linux and macOS.
- **P-05. Free software.** GPL-3.0-or-later, the same as AF Video Player: libmpv is GPL. Only open source
  technologies and libraries with compatible licenses are used.
- **P-06. Stack.** The same as in AF Video Player where possible: C++20, Qt 6 / QML, libmpv, FFmpeg. See section 3.
- **P-07. Distribution.** Portable builds without an installer, as in AF Video Player: zip for Windows, AppImage
  for Linux, zip with an `.app` for macOS.
- **P-08. The interface language is English.** Strings are wrapped in `qsTr()`.
- **P-09. No settings.** The application has no settings dialog and keeps no history of files.

---

## 1. Functionality

### 1.1. Opening a video

- **F-01. Opening a file:** the "Open video…" button / `Ctrl+O`, dropping a file onto the window, or a path on
  the command line: `simple-video-cutter movie.mkv`.
- **F-02. Without an open video** the window shows the "Open video…" button and a hint about drag & drop.
- **F-03. Unsupported files.** A file without a video stream, or one that cannot be read, is not opened: the
  application shows a message, and the video that was open stays open.
- **F-04. Opening another video** resets the markers (F-13).

### 1.2. Viewing

- **F-05. The video** is shown in the window, keeping its aspect ratio. After opening it is paused on its first
  frame.
- **F-06. Controls:** play/pause, a timeline, the time `current / total`, volume and mute.
- **F-07. Seeking:** a click on the timeline or dragging along it; `←` / `→` seek 5 s back / forward.
- **F-08. Keyframe navigation:** `Ctrl+←` / `Ctrl+→` go to the previous / next keyframe.
- **F-09. Audio** is the default audio track of the file. Subtitles are not shown.

### 1.3. Selecting the fragment

- **F-10. The start marker:** the "Set start" button / `I` puts it on the nearest keyframe at or before the
  current position.
- **F-11. The end marker:** the "Set end" button / `O` puts it on the nearest keyframe at or after the current
  position. After the last keyframe of the video, the marker goes to the end of the video.
- **F-12. Snapping** moves the markers outwards, so that the fragment always contains everything the user saw
  between the two positions. The current position itself does not change.
- **F-13. Initial state:** the start marker is at the first keyframe, the end marker is at the end of the video.
- **F-14. Markers on the timeline:** the two markers are shown on the timeline and the part between them is
  highlighted. Next to the timeline are the start time, the end time and the duration of the fragment; they show
  the actual positions after snapping. A click on the start or end time moves the current position there.
- **F-15. Crossing markers:** if the start marker is set at or after the end marker, the end marker goes back to
  the end of the video; if the end marker is set at or before the start marker, the start marker goes back to the
  first keyframe. An empty fragment is therefore impossible.

### 1.4. Cutting

- **F-16. The "Cut" button / `C`** saves the fragment. It is disabled while the fragment is the whole video.
- **F-17. In the background.** Cutting does not block the window. A progress bar and a "Cancel" button are shown
  meanwhile; the markers and opening another video are unavailable.
- **F-18. No partial files.** After a cancellation, an error or closing the window during a cut, no file of the
  fragment is left. Data is written to a temporary file next to the target, which gets its final name when the cut
  has finished.
- **F-19. Result message.** After a successful cut the window shows the name of the new file. The markers stay
  where they were, so that the next fragment can be set from them.
- **F-20. The source file** is never changed.
- **F-21. Errors** (a read-only folder, no free space, a container that cannot be written) are shown as a message
  in the window.

### 1.5. The resulting file

- **F-22. Same codecs and container.** The fragment has the same container and the same codecs as the source.
- **F-23. Streams.** All video, audio and subtitle streams are copied, in the same order and with their language
  and title. Attachments (for example fonts in MKV) are copied too. Chapters are not copied.
- **F-24. Location:** the same folder as the source.
- **F-25. Name:** `<name>-<number>.<extension>`, where `<name>` and `<extension>` are those of the source:
  `movie.mkv` → `movie-1.mkv`, `movie-2.mkv`, …; `movie.part1.mkv` → `movie.part1-1.mkv`.
- **F-26. Number:** the smallest positive integer for which the file does not exist yet, without leading zeros.
  An existing file is never overwritten.
- **F-27. Time:** the fragment starts at time 0. The end keyframe (F-11) is not included: it is the first frame
  after the fragment.

### 1.6. Hotkeys

| Key | Action |
|-----|--------|
| `Space` | Play / pause |
| `←` / `→` | Seek 5 s back / forward |
| `Ctrl+←` / `Ctrl+→` | Previous / next keyframe |
| `↑` / `↓` | Volume |
| `M` | Mute |
| `I` | Set start |
| `O` | Set end |
| `C` | Cut |
| `Ctrl+O` | Open video |

- **F-28.** Letter keys also work with a Russian or Ukrainian keyboard layout.

---

## 2. Out of scope

- Re-encoding, conversion to another format, frame-accurate cutting (P-02, P-03).
- Several fragments in one operation, joining fragments, batch processing of files.
- Filters, cropping, rotation and any other change of the picture or sound.
- Removing or choosing streams, editing metadata.
- Audio-only files.

---

## 3. Technology stack

- **Language:** C++20. All testable logic (naming, marker rules) is in a library without a UI, as in AF Video
  Player.
- **UI:** Qt 6 / QML, presentation logic only in QML/JavaScript.
- **Playback:** libmpv through its render API in Qt Quick.
- **Cutting and keyframe search:** FFmpeg libraries (`libavformat`, `libavcodec`, `libavutil`), used in-process;
  the `ffmpeg` command line tool is not needed.
- **Build:** CMake with presets; on Windows the prebuilt libmpv and FFmpeg are fetched by a script, on Linux and
  macOS they come from system packages.
- **Tests:** Qt Test.
- **Releases:** GitHub Actions builds the packages for the three platforms.

### Technical notes

- **Main video stream.** Keyframes are taken from the stream selected by `av_find_best_stream`.
- **Finding a keyframe.** Container indexes do not always list every keyframe (Matroska cues may be sparse), so a
  marker position is found by seeking back to an indexed point and reading packet flags forward. Packets are not
  decoded.
- **Cutting** is a remux: read packets, shift their timestamps, write them to a muxer of the same format with
  stream parameters copied (`avcodec_parameters_copy`).
- **Container of the output** is the format detected on reading, not the file extension. Some formats can be read
  but not written; such a file is reported before cutting starts (F-21).
- **Open GOP.** Frames that follow the start keyframe in decoding order but precede it in display order refer to
  the previous group of pictures, so they are dropped.
- **Audio** is cut on packet boundaries, so it may start or end a few tens of milliseconds away from the video.
- **Rotation** and other stream side data are copied with the stream parameters.

---

## 4. Questions to confirm

Each question has a default that the rest of this document already follows.

- **Q-01. Name of the result.** Default: a hyphen before the number, `movie-1.mkv` (F-25). Without a separator a
  name that ends in a digit becomes ambiguous: `clip2.mkv` → `clip21.mkv`.
- **Q-02. Snapping.** Default: outwards (F-12), the fragment is never shorter than the selection, but it can be
  longer by up to one group of pictures on each side. The alternative is the nearest keyframe in either direction.
- **Q-03. Location of the result.** Default: next to the source (F-24), without a dialog. The alternative is a
  folder chosen by the user.
- **Q-04. Streams.** Default: all streams are kept (F-23). The alternative is a choice of tracks before cutting,
  for example to keep one audio track of several.
- **Q-05. Preview of the fragment.** Default: none. The alternative is a command that plays the part between the
  markers and stops at the end marker.
