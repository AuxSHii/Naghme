# Naghme

Naghme is a lightweight terminal music player written in C11.

i coded it because i got tired of keeping a browser tab open or running heavy GUI apps just to listen to music. Naghme plays tracks from your local folders and streams audio from YouTube directly in the terminal, keeping memory usage low and the interface out of your way.

---

## naghme tui :

### Main / Now Playing
<img width="633" height="520" alt="playin_song" src="https://github.com/user-attachments/assets/e7ff0dc5-cca8-4782-8b4a-63ed217afc29" />

### Search
<img width="630" height="515" alt="searching" src="https://github.com/user-attachments/assets/9cc3127e-160a-4fd2-8de3-b4ef9531f05f" />

### Preferences
<img width="636" height="519" alt="preff" src="https://github.com/user-attachments/assets/dc73872b-9ca0-4021-8e87-aa0f8293366d" />

### Memory Usage
<img width="847" height="139" alt="stats" src="https://github.com/user-attachments/assets/bf023e53-2af5-4dce-8fac-9a08b4cb5b80" />

---

## what It Does

* **Local + YouTube playback** - plays local audio files directly from disk and streams YouTube tracks without opening a browser.
* **fast terminal search** - searches your local library instantly and pulls YouTube results in the background. Pure-audio tracks (local files, YouTube `- Topic` channels, and Official Audio uploads) are marked with a `*` so you can spot clean audio quickly.
* **minimal TUI** — built around an Obsidian / Midnight Rose look with rounded box borders, clean play/pause indicators (`▸` / `‖`), and no extra UI clutter.
* **sensible volume control** - starts at `35%` volume by default so it never blasts your ears on launch, with `2%` fine-grained volume steps.
* **saved preferences** — remembers your theme, source order, local music folder, and live recommendation settings in `naghme.cfg`.
* **low footprint** — written in plain C with a custom diff-rendered terminal engine, so it only redraws what actually changed on screen.

---

## how it works under the hood [for geeks]

Naghme avoids heavy frameworks and keeps the pipeline simple:

### 1. Audio Engine (`miniaudio`)
Audio output is handled by `miniaudio`, a single-header C library.
* **Local files** are opened and decoded directly by `miniaudio` with zero external process overhead.
* **YouTube streams** are decoded into raw 16-bit stereo PCM (`s16le`, 44.1 kHz) by `ffmpeg` and piped straight into `miniaudio` for playback.

### 2. Search & Stream Resolution (`yt-dlp` + `ffmpeg`)
* When you search, Naghme checks your local library first for instant matches.
* For YouTube, it runs `yt-dlp` with `--flat-playlist` and `--print` to pull tab-separated metadata (`title`, `channel`, `id`, `duration`). This skips heavy JSON parsing and keeps search fast.
* When you pick a YouTube track, a background thread resolves the direct audio stream URL using `yt-dlp -g` so the UI never freezes while loading. Resolved URLs are cached in memory during the session for faster replay.
* Both `yt-dlp.exe` and `ffmpeg.exe` are automatically resolved from `build/bin/` first, falling back to the executable directory or system `PATH`.

### 3. Terminal UI module (`tui.c`)
Instead of pulling in `ncurses` or a web wrapper, Naghme uses its own cell-buffer renderer:
* Every frame is drawn to an in-memory buffer first.
* On flush, it compares the new buffer against the previous frame and only writes changed cells to the terminal. This stops flickering and keeps CPU usage near zero while a song is playing.

### 4. Configuration (`naghme.cfg`)
Settings are stored in a plain-text config file (`naghme.cfg`) next to the binary. Whenever you change a preference inside the app, it writes the updated config immediately.

---

## Built With

* **Language:** C11 (`gcc`)
* **Audio:** [miniaudio](https://miniaud.io/)
* **External Tools:** `yt-dlp` (metadata & stream URL resolution), `ffmpeg` (stream decoding to PCM)
* **Platform:** Built and tested on Windows (`Win32` console & pipes), with platform abstraction for Unix/Linux support.

---

## Project Structure

``` text
NAGHME/
├── src/
│   ├── main.c         # App loop, input handling, background playback threads, config
│   ├── tui.c          # Custom diff-rendered TUI engine and views
│   ├── providers.c    # Local library matching, yt-dlp search, stream resolution
│   ├── audio.c        # miniaudio playback and ffmpeg PCM pipe handling
│   └── platform.c     # OS-specific paths, pipes, and binary resolution
├── build/
│   └── bin/           # Place yt-dlp.exe and ffmpeg.exe here
├── build.bat          # Windows build script (gcc)
└── naghme.cfg         # Saved user preferences (generated automatically)

```
