#!/usr/bin/env bash
# Regenerates the sample videos of the tests. Needs an ffmpeg with libx264, AAC, libmp3lame, libopus and libvorbis;
# the samples are committed, so this is needed only to change them.
#
# Every sample but audio-tracks.mkv is 6 s long at 25 fps, with B-frames and a keyframe every 2 s: at 0, 2 and 4 s.
set -euo pipefail
cd "$(dirname "$0")"

video=(-f lavfi -i testsrc2=size=64x36:rate=25:duration=6)
audio=(-f lavfi -i sine=frequency=440:duration=6)
encode=(-c:v libx264 -preset veryfast -crf 40 -g 50 -keyint_min 50 -sc_threshold 0 -bf 2 -c:a aac -b:a 24k)
metadata=(-metadata title="Sample" -metadata:s:a:0 language=eng -metadata:s:a:0 title="Main audio")

ffmpeg -y -v error "${video[@]}" "${audio[@]}" "${encode[@]}" "${metadata[@]}" sample.mp4

# Two audio tracks, subtitles and an attached font.
printf '1\n00:00:00,500 --> 00:00:01,500\nfirst\n\n2\n00:00:02,500 --> 00:00:03,500\nsecond\n\n3\n00:00:04,500 --> 00:00:05,500\nthird\n' > cues.srt
printf 'not a real font' > font.ttf
ffmpeg -y -v error "${video[@]}" "${audio[@]}" -f lavfi -i sine=frequency=880:duration=6 -i cues.srt \
    -map 0:v -map 1:a -map 2:a -map 3:s "${encode[@]}" -c:s srt "${metadata[@]}" -metadata:s:a:1 language=ukr \
    -metadata:s:s:0 language=eng -attach font.ttf -metadata:s:t:0 mimetype=font/ttf sample.mkv
rm cues.srt font.ttf

# MPEG-TS starts at a time that is not 0 (1.4 s), which the player does not show.
ffmpeg -y -v error "${video[@]}" "${audio[@]}" "${encode[@]}" sample.ts

# MPEG-PS: most packets have no time of their own. The groups of pictures are 1 s long, so it has more keyframes.
ffmpeg -y -v error "${video[@]}" "${audio[@]}" -c:v mpeg2video -b:v 200k -g 25 -bf 2 -c:a mp2 -b:a 64k sample.mpg

# Open GOP: the keyframes at 2 and 4 s are not IDR frames, and the B-frames before them in display order come after
# them in the file and refer to the previous group of pictures.
ffmpeg -y -v error "${video[@]}" "${audio[@]}" -c:v libx264 -preset veryfast -crf 40 -g 50 -keyint_min 50 \
    -sc_threshold 0 -bf 2 -x264-params open-gop=1 -c:a aac -b:a 24k open-gop.mkv

# Cover art: a stream with one picture in MP4, an attachment in Matroska.
ffmpeg -y -v error -f lavfi -i color=red:size=32x32:duration=0.04 -frames:v 1 cover.jpg
ffmpeg -y -v error -i sample.mp4 -i cover.jpg -map 0 -map 1 -c copy -disposition:v:1 attached_pic cover.mp4
ffmpeg -y -v error -i sample.mp4 -c copy -attach cover.jpg -metadata:s:t:0 mimetype=image/jpeg \
    -metadata:s:t:0 filename=cover.jpg cover.mkv
rm cover.jpg

# The player shows the picture turned by 90° counterclockwise.
ffmpeg -y -v error -display_rotation:v:0 90 -i sample.mp4 -c copy rotated.mp4

# No video stream.
ffmpeg -y -v error "${audio[@]}" -c:a aac -b:a 24k audio-only.m4a

# The audio export (F-36): a track of each codec that has a container of its own, and big-endian PCM, which goes to
# Matroska. Only 2 s long and with low sample rates, so that the PCM tracks stay small.
ffmpeg -y -v error -f lavfi -i testsrc2=size=64x36:rate=25:duration=2 \
    -f lavfi -i sine=frequency=440:sample_rate=8000:duration=2 \
    -f lavfi -i sine=frequency=440:sample_rate=48000:duration=2 \
    -map 0:v -map 1:a -map 1:a -map 1:a -map 1:a -map 1:a -map 1:a -map 1:a -map 2:a \
    -c:v libx264 -preset veryfast -crf 40 -g 50 -bf 2 \
    -c:a:0 libmp3lame -b:a:0 8k -c:a:1 libopus -b:a:1 6k -c:a:2 libvorbis -q:a:2 0 -c:a:3 flac -c:a:4 alac \
    -c:a:5 pcm_s16le -c:a:6 pcm_s16be -c:a:7 ac3 -b:a:7 32k audio-tracks.mkv
