# Simple Video Cutter specification

> Status: **implementation**. Everything described here is implemented.

The document has these parts:

0. [Principles and decisions](#0-principles-and-decisions)
1. [Functionality](#1-functionality) — what the application does.
2. [Out of scope](#2-out-of-scope) — what it deliberately does not do.
3. [Technology stack](#3-technology-stack) — the chosen stack and technical notes.

Items are numbered (`P-xx`, `F-xx`) so that they can be referenced. Numbers are never reused, so the numbering may
have gaps. Questions Q-01…Q-05 are resolved and recorded in the items below; new questions are numbered from Q-06.

---

## 0. Principles and decisions

- **P-01. Purpose.** A minimal desktop application: open a video, mark the start and the end of a fragment, save
  the fragment to a new file or its audio tracks to audio files.
- **P-02. No re-encoding.** Streams are copied as they are, so the fragment has the same codecs and the same
  quality as the source, and cutting takes about as long as copying the data. The one exception is a selected area of
  the picture (F-40): a part of the picture cannot be saved without encoding the video again.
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
- **P-10. No choosing another video.** To work with another video, the user closes the application and starts it
  again. The only file opened in a running application is a new fragment (F-19).
- **P-11. Application icon.** Scissors cutting a film strip, the same on all platforms. The source is
  `packaging/icons/simple-video-cutter.svg`; the icons of the platforms are generated from it and committed.

---

## 1. Functionality

### 1.1. Opening a video

- **F-01. Opening a file:** a file is chosen only when the application starts: the open file dialog is shown
  right away. With a path on the command line, `simple-video-cutter movie.mkv`, the dialog is skipped. There is no
  command, button or hotkey for opening a file afterwards.
- **F-02. Cancelling the dialog** closes the application.
- **F-03. Unsupported files.** A file without a video stream, or one that cannot be read, is not opened: the
  application shows a message, then the open file dialog.

### 1.2. Viewing

- **F-05. The video** is shown in the window, keeping its aspect ratio. After opening it is paused on its first
  frame.
- **F-33. Window title:** the name of the open file, then the name and the version of the application:
  `movie.mkv — Simple Video Cutter 1.2.3`. Without an open file, only the name and the version.
- **F-06. Controls:** play/pause, a timeline, the time `current / total`, volume and mute.
- **F-07. Seeking:** a click on the timeline or dragging along it.
- **F-32. Frame preview:** while the mouse is over the timeline or drags along it, a picture above the timeline
  shows the keyframe at or before the time under the mouse, with that time below the picture. The longer side of the
  picture is 192 px.
- **F-08. Keyframe navigation:** `←` / `→` go to the previous / next keyframe. The arrow keys do not seek in any
  other way.
- **F-09. Audio** is the default audio track of the file. Subtitles are not shown.

### 1.3. Selecting the fragment

- **F-10. The start marker:** the "Set start" button / `I` puts it on the keyframe nearest to the current position.
- **F-11. The end marker:** the "Set end" button / `O` puts it on the keyframe nearest to the current position. The
  end of the video counts as a possible position of this marker, as if it were a keyframe.
- **F-12. Snapping** looks in both directions; at an equal distance the earlier keyframe is taken. The fragment can
  therefore be shorter or longer than the selection. The current position itself does not change.
- **F-13. Initial state:** the start marker is at the first keyframe, the end marker is at the end of the video.
- **F-14. Markers on the timeline:** the two markers are shown on the timeline and the part between them is
  highlighted. Next to the timeline are the start time, the end time and the duration of the fragment; they show
  the actual positions after snapping. A click on the start or end time moves the current position there.
- **F-31. Keyframes on the timeline:** every keyframe is a thin tick in the lower half of the timeline bar, so that
  the fragment stays visible where the ticks merge. The ticks appear from left to
  right while the file is read in the background; the window can be used meanwhile.
- **F-15. Crossing markers:** if the start marker lands after the end marker, the end marker goes back to the end
  of the video; if the end marker lands before the start marker, the start marker goes back to the first keyframe.
- **F-30. Markers on the same keyframe:** if the end marker would land on the start marker, it goes to the next
  keyframe or the end of the video; if the start marker would land on the end marker, it goes to the previous
  keyframe. An empty fragment is therefore impossible.
- **F-29. Playing the fragment:** the "Play fragment" button / `P` moves the current position to the start marker,
  starts playback and pauses at the end marker. Pausing or seeking during this playback ends it: the end marker no
  longer stops the video.

### 1.4. Cutting

- **F-16. The "Cut" button / `C`** saves the fragment. It is disabled while the fragment is the whole video and no area
  of the picture is selected (F-40).
- **F-17. In the background.** Cutting does not block the window. A progress bar and a "Cancel" button are shown
  meanwhile; the markers are unavailable.
- **F-18. No partial files.** After a cancellation, an error or closing the window during a cut, no file of the
  fragment is left. Data is written to a temporary file next to the target, which gets its final name when the cut
  has finished.
- **F-19. Opening the fragment.** After a successful cut the new file replaces the source in the application: it
  is opened as described in F-05, the markers are reset (F-13) and the window shows the name of the new file. After
  a cancellation or an error the source stays open and the markers stay where they were.
- **F-20. The source file** is never changed.
- **F-21. Errors** (a read-only folder, no free space, a container that cannot be written) are shown as a message
  in the window.

### 1.5. The resulting file

These items describe a cut without a selected area; section 1.8 says what an area changes.

- **F-22. Same codecs and container.** The fragment has the same container and the same codecs as the source.
- **F-23. Streams.** All video, audio and subtitle streams are copied, in the same order and with their language
  and title. Attachments (for example fonts in MKV) and cover art are copied too. Chapters are not copied.
- **F-24. Location:** the same folder as the source.
- **F-25. Name:** `<name>-<number>.<extension>`, where `<name>` and `<extension>` are those of the source:
  `movie.mkv` → `movie-1.mkv`, `movie-2.mkv`, …; `movie.part1.mkv` → `movie.part1-1.mkv`. A fragment cut from a
  fragment (F-19) follows the same rule: `movie-1.mkv` → `movie-1-1.mkv`.
- **F-26. Number:** the smallest positive integer for which the file does not exist yet, without leading zeros.
  An existing file is never overwritten.
- **F-27. Time:** the fragment starts at time 0. The end keyframe (F-11) is not included: it is the first frame
  after the fragment.

### 1.6. Exporting audio

- **F-34. The "Export audio" button / `A`** saves each audio track of the video to its own audio file, which has no
  other streams. Unlike "Cut", it works when the fragment is the whole video too. It is disabled when the video has no
  audio track.
- **F-35. Range:** the audio of the fragment, between the markers, cut on packet boundaries. When the start marker is
  on the first keyframe, the audio is taken from the start of the file; when the end marker is at the end of the
  video, up to the end of the file: in some files the audio starts before the first keyframe. A track that has no
  audio between the markers gives no file; when no track has any, the export fails with a message.
- **F-36. Format:** no re-encoding (P-02); the container is chosen by the codec of the track: AAC and ALAC → `.m4a`,
  MP3 → `.mp3`, MP2 → `.mp2`, AC-3 → `.ac3`, E-AC-3 → `.eac3`, DTS → `.dts`, TrueHD → `.thd`, FLAC → `.flac`,
  Opus → `.opus`, Vorbis → `.ogg`, PCM → `.wav`, other codecs → Matroska audio, `.mka`. The language and the title
  of the track and the metadata of the file (title, artist and so on) are copied.
- **F-37. Names:** in the folder of the video, `<name>-<number>.<extension>`, where `<name>` is that of the video
  (F-25) and `<extension>` comes from F-36: `movie.mkv` → `movie-1.m4a`. With several audio tracks, the number of
  the track among the audio tracks of the video, from 1, is added: `movie-1-track1.m4a`, `movie-1-track2.ac3`. The
  number is the smallest positive integer for which none of these files exists yet; an existing file is never
  overwritten (F-26).
- **F-38. In the background,** as cutting (F-17, F-18, F-20, F-21): a progress bar and a "Cancel" button are shown,
  the markers are unavailable, and after a cancellation, an error or closing the window no audio file is left. The
  video stays open and the markers stay where they were; the message lists the saved files.
- **F-39. Picture:** the audio files that can hold a picture (`.m4a`, `.mp3`, `.flac`, `.opus`, `.ogg`, `.mka`) get
  one. It is the cover art of the video when the video has a JPEG or PNG one, copied as it is; otherwise the frame
  shown in the window when the export starts, as JPEG, turned as the player shows it, at the size of the video but
  at most 1920 px on the longer side. Only the picture is encoded; the audio is still copied (P-02). The other
  formats have no place for a picture, and a frame that cannot be decoded gives no picture.

### 1.7. Hotkeys

| Key | Action |
|-----|--------|
| `Space` | Play / pause |
| `←` / `→` | Previous / next keyframe |
| `↑` / `↓` | Volume |
| `M` | Mute |
| `I` | Set start |
| `O` | Set end |
| `P` | Play the fragment |
| `C` | Cut |
| `A` | Export audio |

- **F-28.** Letter keys also work with a Russian or Ukrainian keyboard layout.

### 1.8. An area of the picture

- **F-40. Selecting an area:** the button with scissors and a dashed square, next to "Cut", turns the selection on;
  then dragging the mouse over the video draws a rectangle. The rest of the picture is dimmed. Dragging again replaces
  the area, a click without dragging leaves it as it is, and an area with a side shorter than 32 px of the video is
  ignored. Pressing the button again removes the area and turns the selection off. The area is removed when another
  file is opened (F-19), and cannot be changed during a cut or an audio export.
- **F-41. Saving the area:** with an area, "Cut" saves only this part of the picture, for the whole video too; what is
  outside it is not in the file. The edges of the area go to the nearest even pixels, in interlaced video to a multiple
  of 4 rows. The place and the names of the files are the same as without an area (F-24 – F-26).
- **F-42. Encoding:** only the main video stream is encoded again, with a constant quality close to that of the source;
  this is much slower than copying. The other streams are copied (F-23). The codec is that of the source; when the
  FFmpeg of the package has no suitable encoder for it, H.264; when the container does not take H.264 either, the cut
  fails with a message. Keyframes of the source stay keyframes, so the fragment can be cut at the same places.
- The area does not change the audio export or its picture (F-39).

---

## 2. Out of scope

- Re-encoding other than for an area of the picture (F-42), conversion of a video to another format, frame-accurate
  cutting (P-02, P-03).
- Several fragments in one operation, joining fragments, batch processing of files.
- Choosing another video in a running application (P-10), drag & drop of files.
- Filters, rotation and any other change of the picture or sound, except saving an area of the picture (F-40).
- Removing or choosing streams, editing metadata.
- Audio-only files.

---

## 3. Technology stack

- **Language:** C++20. All testable logic (naming, marker rules) is in a library without a UI, as in AF Video
  Player.
- **UI:** Qt 6 / QML, presentation logic only in QML/JavaScript.
- **Playback:** libmpv through its render API in Qt Quick.
- **Cutting, audio export, keyframe search and frame previews:** FFmpeg libraries (`libavformat`, `libavcodec`,
  `libavutil`, `libswscale`), used in-process; the `ffmpeg` command line tool is not needed.
- **Build:** CMake with presets; on Windows the prebuilt libmpv and FFmpeg are fetched by a script, on Linux and
  macOS they come from system packages.
- **Tests:** Qt Test.
- **Releases:** GitHub Actions builds the packages for the three platforms.

### Technical notes

- **Main video stream.** Keyframes are taken from the stream selected by `av_find_best_stream`.
- **Time line.** mpv counts from the start time of the file, which is not 0 in some containers (MPEG-TS), so times
  are converted between mpv and the packets. In MPEG-TS the audio may start first, and then the first keyframe is a
  little after the time 0.
- **Finding a keyframe.** Container indexes do not always list every keyframe (Matroska cues may be sparse), so the
  keyframes on both sides of a position are found by seeking back to an indexed point and reading packet flags
  forward. Packets are not decoded.
- **All keyframes** (F-31) come from reading the video packets of the whole file. `AVDISCARD_NONKEY` would make this
  much faster, but with it the MP4 demuxer gets the presentation time of keyframes wrong by a few frames.
- **Containers without an index** (MPEG-TS, MPEG-PS). A seek to a time can land just past the keyframe at that time.
  Searching and cutting go further back when reading finds no keyframe, and exact seeks of mpv start 0.5 s before
  their target (`hr-seek-demuxer-offset`). Other containers do not use this margin: with it, every step to a
  keyframe would decode the whole previous group of pictures.
- **MPEG-PS** gives wrong packet times just after a seek, even for a keyframe. Searching and cutting therefore skip
  the first keyframe they read after a seek, unless reading has started from the beginning of the file. A seek to
  the start time lands past the first keyframe, so reading from the beginning goes to the first byte; a keyframe
  without a time there counts as being at the start of the file.
- **Time of the picture.** mpv can show a keyframe at a slightly later time than its packet says: a few milliseconds
  in Ogg, a few frames in MPEG-PS. While the video stays where a step has brought it, steps and markers use the time
  of the keyframe and not the time of the picture.
- **Frame preview** (F-32). The file is opened by FFmpeg separately from mpv; pictures are made on the image loading
  thread of Qt Quick. The last keyframe at or before the time is found by reading packets as in a keyframe search;
  only that packet is decoded (`libavcodec`) and the picture is scaled by `libswscale` and turned as the display
  matrix of the stream says. Where the keyframes found so far (F-31) include the last one at or before the time,
  the picture is requested for that keyframe; further on, for the time rounded down to a step of 1/400 of the video,
  at least 1 s. Recent pictures are cached (up to 32 MB).
- **Cutting** is a remux: read packets, shift their timestamps, write them to a muxer of the same format with
  stream parameters copied (`avcodec_parameters_copy`).
- **Container of the output** is the format detected on reading, not the file extension. Some formats can be read
  but not written; such a file is reported before cutting starts (F-21).
- **Open GOP.** Frames that follow the start keyframe in decoding order but precede it in display order refer to
  the previous group of pictures, so they are dropped.
- **Audio** is cut on packet boundaries, so it may start or end a few tens of milliseconds away from the video.
- **Audio export** (F-34 – F-38) is a remux as cutting, with an output file for each audio track. Whether the
  container of F-36 accepts the codec is checked with `avformat_query_codec`; one that does not goes to Matroska. AAC
  from MPEG-TS has ADTS headers, which the MP4 muxer removes itself (`aac_adtstoasc`). Audio can be stored ahead of
  the video, so reading starts at the last keyframe at least 5 s before the start of the fragment; after that seek
  the other streams are discarded (`AVDISCARD_ALL`), and the MP4 demuxer does not even read them.
- **Audio packets without a duration** (Matroska may store none) get the duration of their frame, or of the packet
  before them, when they are written, in a cut and in an audio export. Without it the MP4 muxer ends the edit list
  before the last packet of a track, and players drop that packet.
- **Picture of an audio file** (F-39). The frame is decoded by FFmpeg in the background task of the export, from the
  last keyframe at or before the time up to the frame, and not taken from mpv: a screenshot of the render API would
  need the render thread of Qt Quick while the window waits for it. The time is that of a keyframe step while the video
  stays there, as for the markers. In MPEG-PS the frame can be a few frames away: its times are derived and differ
  after a seek. JPEG comes from the `mjpeg` encoder of `libavcodec`. M4A, MP3 and FLAC get an
  attached picture stream, Matroska an attachment `cover.jpg` or `cover.png`, Ogg a `METADATA_BLOCK_PICTURE` comment,
  as the Ogg muxer of FFmpeg takes no picture stream.
- **Rotation** and other stream side data are copied with the stream parameters.
- **Area of the picture** (F-40 – F-42). The window gives the area in fractions of the picture as it is shown; the
  cutter turns it back by the rotation of the stream, which stays in the new file, and adds the borders that the
  container hides (Matroska). The pictures are decoded and encoded by `libavcodec` in the background task of the cut.
  Encoders: `libx264`, `libx265`, `libsvtav1` or `libaom-av1`, `libvpx`, `libvpx-vp9`, `libtheora`, `prores_ks`, and
  the encoders of FFmpeg itself for the other codecs; the Windows package therefore uses a GPL build of FFmpeg. The
  picture is scaled only for MPEG-1 and MPEG-2 with pixels that are not square: these know only a few shapes of the
  whole picture, so it gets square pixels. HDR metadata is kept when the container has it; metadata that is only in the
  video stream, and Dolby Vision and HDR10+, are lost.
