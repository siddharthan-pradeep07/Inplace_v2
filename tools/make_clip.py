#!/usr/bin/env python3
"""Convert your own video and MIDI file into the two files the Rick Roll
player on the INPLACE V2 reads: data/clip.vid and data/clip.snd.

Setup (once):
    pip install numpy mido imageio-ffmpeg

Usage:
    python tools/make_clip.py video  my_video.mp4  --fps 10
    python tools/make_clip.py sound  my_tune.mid   --track 1
    python tools/make_clip.py both   my_video.mp4  my_tune.mid

Then upload the data folder to the board:
    pio run -t uploadfs
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys

import numpy as np

WIDTH, HEIGHT = 128, 64
FRAME_BYTES = WIDTH * HEIGHT // 8
FLASH_BUDGET = 2_400_000


def find_ffmpeg():
    path = shutil.which("ffmpeg")
    if path:
        return path
    try:
        import imageio_ffmpeg
        return imageio_ffmpeg.get_ffmpeg_exe()
    except ImportError:
        sys.exit("ffmpeg not found. Install it, or run: pip install imageio-ffmpeg")


def bayer_matrix(size):
    if size == 1:
        return np.array([[0]])
    smaller = bayer_matrix(size // 2)
    return np.block([[4 * smaller + 0, 4 * smaller + 2],
                     [4 * smaller + 3, 4 * smaller + 1]])


def to_bits(gray, method, contrast, invert):
    frame = gray.astype(np.float32)
    if contrast:
        low, high = np.percentile(frame, (2, 98))
        frame = np.clip((frame - low) / max(high - low, 1.0), 0, 1)
    else:
        frame = frame / 255.0
    if invert:
        frame = 1.0 - frame
    if method == "threshold":
        return frame > 0.5
    matrix = (bayer_matrix(8) + 0.5) / 64.0
    tiled = np.tile(matrix, (HEIGHT // 8, WIDTH // 8))
    return frame > tiled


def pack_frame(bits):
    pages = bits.reshape(8, 8, WIDTH).astype(np.uint8)
    shifts = (1 << np.arange(8, dtype=np.uint8))[None, :, None]
    return (pages * shifts).sum(axis=1).astype(np.uint8).tobytes()


def convert_video(source, output, fps, method, contrast, invert):
    ffmpeg = find_ffmpeg()
    scale = (f"fps={fps},scale={WIDTH}:{HEIGHT}:force_original_aspect_ratio=decrease,"
             f"pad={WIDTH}:{HEIGHT}:(ow-iw)/2:(oh-ih)/2:black,format=gray")
    command = [ffmpeg, "-v", "error", "-i", source, "-vf", scale,
               "-f", "rawvideo", "-pix_fmt", "gray", "-"]
    process = subprocess.Popen(command, stdout=subprocess.PIPE)
    max_frames = min((FLASH_BUDGET - 8) // FRAME_BYTES, 65535)
    frames = []
    while len(frames) < max_frames:
        data = process.stdout.read(WIDTH * HEIGHT)
        if len(data) < WIDTH * HEIGHT:
            break
        gray = np.frombuffer(data, dtype=np.uint8).reshape(HEIGHT, WIDTH)
        frames.append(pack_frame(to_bits(gray, method, contrast, invert)))
    process.kill()
    if len(frames) >= max_frames:
        print(f"Stopped at {max_frames} frames (flash budget). Lower --fps for a longer clip.")
    os.makedirs(os.path.dirname(output) or ".", exist_ok=True)
    with open(output, "wb") as handle:
        handle.write(b"V1B1" + struct.pack("<HH", fps, len(frames)))
        for frame in frames:
            handle.write(frame)
    seconds = len(frames) / fps
    print(f"{output}: {len(frames)} frames at {fps} fps = {seconds:.1f} s, "
          f"{os.path.getsize(output) / 1024:.0f} KB")


def convert_sound(source, output, track, transpose, voice):
    import mido
    midi = mido.MidiFile(source)
    tracks = [midi.tracks[track]] if track is not None else midi.tracks
    tempo = 500000
    clock = 0.0
    events = []
    for message in mido.merge_tracks(tracks):
        clock += mido.tick2second(message.time, midi.ticks_per_beat, tempo)
        if message.type == "set_tempo":
            tempo = message.tempo
        elif message.type in ("note_on", "note_off") and getattr(message, "channel", 0) != 9:
            is_on = message.type == "note_on" and message.velocity > 0
            events.append((clock, is_on, message.note))

    active = set()
    segments = []
    last_time = 0.0
    last_note = None
    for time, is_on, note in events:
        if time > last_time:
            segments.append((last_time, time, last_note))
            last_time = time
        if is_on:
            active.add(note)
        else:
            active.discard(note)
        if active:
            last_note = max(active) if voice == "high" else min(active)
        else:
            last_note = None

    notes = []
    for start, end, note in segments:
        duration = int(round((end - start) * 1000))
        if duration <= 0:
            continue
        frequency = 0 if note is None else int(round(440 * 2 ** ((note + transpose - 69) / 12)))
        if notes and notes[-1][0] == frequency:
            notes[-1][1] += duration
        else:
            notes.append([frequency, duration])
    notes = [[f, min(d, 65535)] for f, d in notes if d >= 15 or f == 0]
    while notes and notes[0][0] == 0:
        notes.pop(0)

    os.makedirs(os.path.dirname(output) or ".", exist_ok=True)
    with open(output, "wb") as handle:
        handle.write(b"SND1" + struct.pack("<H", len(notes)))
        for frequency, duration in notes:
            handle.write(struct.pack("<HH", frequency, duration))
    total = sum(d for _, d in notes) / 1000
    print(f"{output}: {len(notes)} notes, {total:.1f} s")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="mode", required=True)

    def add_video_options(p):
        p.add_argument("--fps", type=int, default=10, help="frames per second (default 10)")
        p.add_argument("--dither", choices=["bayer", "threshold"], default="bayer")
        p.add_argument("--no-contrast", action="store_true", help="skip automatic contrast stretch")
        p.add_argument("--invert", action="store_true")

    def add_sound_options(p):
        p.add_argument("--track", type=int, default=None, help="use only this MIDI track number")
        p.add_argument("--transpose", type=int, default=0, help="semitones")
        p.add_argument("--voice", choices=["high", "low"], default="high")

    video = sub.add_parser("video")
    video.add_argument("video")
    video.add_argument("--out", default="data/clip.vid")
    add_video_options(video)
    sound = sub.add_parser("sound")
    sound.add_argument("midi")
    sound.add_argument("--out", default="data/clip.snd")
    add_sound_options(sound)
    both = sub.add_parser("both")
    both.add_argument("video")
    both.add_argument("midi")
    both.add_argument("--out-dir", default="data")
    add_video_options(both)
    add_sound_options(both)

    args = parser.parse_args()
    if args.mode in ("video", "both"):
        output = args.out if args.mode == "video" else os.path.join(args.out_dir, "clip.vid")
        convert_video(args.video, output, args.fps, args.dither, not args.no_contrast, args.invert)
    if args.mode in ("sound", "both"):
        output = args.out if args.mode == "sound" else os.path.join(args.out_dir, "clip.snd")
        convert_sound(args.midi, output, args.track, args.transpose, args.voice)


if __name__ == "__main__":
    main()
