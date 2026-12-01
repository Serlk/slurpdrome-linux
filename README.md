<p align="center"><img src="assets/slurpdrome.svg" width="96" alt="Slurpdrome icon"></p>
<h1 align="center">Slurpdrome for Linux</h1>
<p align="center">A music player for your own <a href="https://www.navidrome.org/">Navidrome</a> server, for Linux phones and desktops —<br>
keyboard-first, touch-friendly. The Linux sibling of <a href="https://github.com/Serlk/slurpdrome">Slurpdrome for Android</a>.</p>
<p align="center"><b>English</b> · <a href="README.ru.md">Русский</a></p>

C++20 · Qt 6 Quick/QML · SQLite · FFmpeg · PipeWire. Written for the Unihertz Titan 2 running Linux
(a 1440 × 1440 screen with a hardware keyboard), but nothing in it is specific to that phone.

## What works
- **One library from many sources** — music on the device (tags and covers read with FFmpeg) and any number of
  Navidrome (Subsonic / OpenSubsonic) servers, mirrored into a
  local SQLite catalogue and merged: the same album on two servers is one entry. Browsing and search work offline.
- **Player** — own audio pipeline: FFmpeg decoding, gapless joins between tracks, sample-accurate seeking,
  ReplayGain (attenuation only), native PipeWire output (role *Music*). A track that fails on one server is
  played from another one that has it.
- **Offline** — a stream cache with a size limit (a track is played from the file while it is still arriving, and
  costs no traffic the next time); downloads by hand, "keep offline" rules for albums, artists and playlists,
  optional auto-download of favourites (off by default), Wi-Fi-only downloads, an offline mode.
- **Mixes, radio, smart playlists** — an on-device recommendation engine over the local listening log (My Mix,
  Discovery, Forgotten hits, genre mixes, artist radios), instant mixes from a song, album or artist, endless
  continuation when the queue runs out (your own playlists stop), and rule-based smart playlists with the same
  rules and JSON as on Android.
- **Lyrics** (synced when the server has them, kept for offline), **sleep timer** with a fade-out, **ratings**,
  **genres**, **server playlist editing** (create, add, remove, rename, delete, save the queue), and on an
  artist's page the most played tracks and similar artists.
- **Equaliser** — parametric, with built-in profiles, your own, and headphone corrections from the
  [AutoEq](https://github.com/jaakkopasanen/AutoEq) catalogue; a profile can be bound to an output device and
  is switched on with it. A limiter keeps boosts from clipping.
- **Crossfade** between tracks (albums stay gapless) and **playback speed** ×0.5 … ×3 with the pitch kept.
  Silence inside a track can be skipped.
- Pauses when the headphones go away; keeps the device from suspending while music plays.
- **Album images** — a long FLAC with an embedded cue sheet (or, for local files, a `.cue` next to it) becomes
  an album of separate tracks; the file is read once and never shown as one hour-long song.
- **Audiobooks** — by genre or by shape (albums of long tracks): the place in every book is remembered and
  shared with other clients through the server's bookmarks, "Continue listening" on the home page, a speed
  of their own, a short rewind after a long pause, bookmarks with notes inside chapters.
- **Playlists on the device** — tracks of any source side by side, reordered freely, kept offline; a server's
  playlist can be copied here and a device playlist sent to a server (as that server's copies of the tracks).
- **Playing on another device** — DLNA / UPnP renderers on the network (receivers, speakers, TVs) are found
  and driven from the app: the queue stays here, the renderer is given the current track and the next one.
- **A seek bar that knows the track** — how much of the file is on the device, and its loudness profile as a
  waveform once all of it is.
- **Queue** — reorder, remove, play next, shuffle and un-shuffle, repeat; survives a restart with its position.
- **MPRIS** — the shell, the lock screen, headset buttons and Bluetooth remotes control it.
- **Stars and play counts** go to the server; what was done offline is sent when the server is back.
- **Keyboard and D-pad** everywhere: arrows, Enter, `M` for an item's actions, and the same hotkeys as on Android
  (`?` or F1 lists them). Touch works too.
- **Two faces**, picked by the machine: on a phone a bottom bar and sheets that slide up; on a computer a side
  bar, menus at the pointer (right click), a scroll bar to drag, the volume in the player bar and the queue
  standing beside the open player. The choice
  follows the chassis systemd reports (`hostnamectl chassis`), then whether there is a touch screen; Settings →
  Interface or `SLURPDROME_UI=phone|desktop` override it.
- Light / dark theme following the system, accent colours; English and Russian.

Not here (the Android version has it): Chromecast.

## Build
```sh
cmake -G Ninja -B build && ninja -C build
./build/slurpdrome                    # --home <dir> keeps a separate profile under <dir>
ctest --test-dir build                # see "Tests" below
```
Needs Qt ≥ 6.8 (Core, Gui, Quick, QuickControls2, Network, Sql with the SQLite driver, DBus, Test), FFmpeg
(libavformat, libavcodec, libavutil, libswresample) and libpipewire-0.3. Qt's `lrelease` is optional: without
it the UI is English only.

| | packages |
|---|---|
| Arch | `qt6-base qt6-declarative qt6-tools ffmpeg libpipewire cmake ninja` |
| Alpine / postmarketOS | `qt6-qtbase-dev qt6-qtbase-sqlite qt6-qtdeclarative-dev qt6-qttools-dev ffmpeg-dev pipewire-dev cmake samurai build-base` |

`cmake --install build` puts the binary, a desktop entry and the icon under the prefix.
On Arch, `cd packaging/arch && makepkg -si` builds and installs a pacman package from the checkout.

## Where things are kept
| | |
|---|---|
| `~/.local/share/slurpdrome/library.db` | the catalogue, the queue, pending offline actions |
| `~/.config/slurpdrome/sources.json` | servers and their login tokens (mode 0600; the password itself is never stored) |
| `~/.config/slurpdrome/settings.ini` | preferences |
| `~/.config/slurpdrome/equalizer.json` | equaliser profiles and which device uses which |
| `~/.local/share/slurpdrome/downloads/` | downloaded tracks |
| `~/.cache/slurpdrome/covers/`, `stream/` | cover art, the stream cache |

## Architecture
- `src/api` — blocking Subsonic client for worker threads (token auth, retries for idempotent calls, a switch
  to fresh connections when a proxy breaks reused ones).
- `src/data` — the SQLite schema (same tables and columns as the Android app's Room database), `Store` (row
  reads and writes), `SyncJob` / `SyncManager` (adaptive paging, per-source failure isolation), `Deduper`
  (merge keys across sources), `Library` / `LibraryModel` (what QML shows; rows are fetched lazily), `Covers`.
- `src/net` — `Fetch`: a download that can be read while it grows (the stream cache and downloads are built on it;
  `src/data/offline` holds `StreamCache` and `Downloads`).
- `src/dlna` — `Upnp` (SSDP replies, device descriptions, SOAP calls to AVTransport and RenderingControl) and
  `DlnaBackend`, which plays on a renderer behind the same `Backend` interface the local engine implements.
- `src/player` — `Decoder` (FFmpeg → 48 kHz stereo float), `Engine` (a decode thread fills a ring buffer;
  markers in the ring tell the reader at which frame the audible track changes, so joins are gapless and
  positions are those of what is heard), `AudioOutput` (PipeWire), `Player` (the queue, which copy to stream,
  failover, scrobbling, persistence), `Mpris`.
- `qml` — the UI. Global ids are `<sourceId>~<rawId>` everywhere, as on Android.

## Tests
`core` (ids, text repair, URLs, the database, duplicate merging), `sync` and `ui` (against a small in-process
Subsonic server: paging, a dead server, two servers merging, offline actions; the real QML rendered offscreen,
driven from the keyboard, with playback, failover and a restart — screenshots land in `build/screens`),
`engine` (generated tones: gapless joins, seeking, CUE clips, a muted run through the real PipeWire output),
`live` (a full sync against demo.navidrome.org; skips itself offline). The audio tests need the `ffmpeg`
command-line tool.

## License
[GPL-3.0-or-later](LICENSE).
