# Skyhound Speech Server

A small Windows program that turns text into speech with the Kokoro-82M voice model
(through the sherpa-onnx C API). Apps send text over a named pipe and get the sound back,
sentence by sentence, as soon as each is made.

## Folder layout

| Path | What |
|---|---|
| `SkyhoundSpeech.exe`, `kokoro_say.exe`, DLLs | built program and test client (not in git) |
| `kokoro-multi-lang-v1_0\` | the full Kokoro model (not in git) |
| `kokoro-int8-multi-lang-v1_0\` | the smaller int8 model, test only (not in git) |
| `sdk\`, `sdk64\` | sherpa-onnx 1.13.8 SDK, 32- and 64-bit (not in git) |
| `download\` | the original downloads (not in git) |
| `src\server\` | `SkyhoundSpeech.c`, `SkyhoundSpeech.rc` (version info), `kokoro_say.c`, `build.bat` |
| `NOTICES.txt` | the parts and their licenses |
| `install\` | `SkyhoundSpeech.nsi` (the installer script), `licenses\` (full license texts), `art\` (icon and welcome picture, drawn by `make_art.py`); builds `SkyhoundSpeechSetup.exe` (not in git) |
| `src\test\` | `kokoro_test.c` (timing and sound test), `build.bat` (32-bit), `build64.bat` |

## Build

Visual Studio 2026, 64-bit, static runtime. Stop the server first, then run `src\server\build.bat`;
it writes `SkyhoundSpeech.exe` and `kokoro_say.exe` here and copies the two sherpa-onnx DLLs.

Installer: NSIS 3.04, `"C:\Program Files (x86)\NSIS\makensis.exe" install\SkyhoundSpeech.nsi` (about 2
minutes; 332 MB). It installs to `C:\Program Files\Skyhound\Speech Server` with only the model files the
server loads (no Chinese or British-English files), creates the auto-start service `SkyhoundSpeech` and
an Apps & Features entry. Installing again stops the service, replaces the files and keeps the idle
setting; the uninstaller removes the service and the folder. The released installer is signed.

## Run

- `SkyhoundSpeech [threads] [play] [service] [idle<minutes>]` (default threads: the logical processors, at most 6)
- Startup: the pipe opens at once and the model loads in the background, then makes one silent
  sentence, because the first sentence after a Windows start is slow. Speech asked for meanwhile
  waits; `STATUS` tells when it is done. Measured 2026-12-03, first speech after a Windows start
  without this: 3.9 s on a fast desktop (i7-8700K, NVMe), 8.4 s on a slow laptop (Ryzen 5 3500U,
  8 GB, SATA SSD).
- Idle unload: the model unloads after the idle time without speech (default 2 hours; 0 = never).
  Loaded: about 655 MB; unloaded: about 32 MB. The first speech after an unload waits for the
  model to load again: 1.4 s on the desktop, 3 s on the laptop.
  The `IDLE` request changes it and saves it in `SkyhoundSpeech.ini` next to the exe
  (`[Server] IdleMinutes`), shared by every app.
- `idle<minutes>`: for testing, uses that idle time for this run instead of the saved one
  (`idle` alone: 120; `idle0`: never).
- As a Windows service (administrator):
  `sc create SkyhoundSpeech binPath= "<folder>\SkyhoundSpeech.exe service" start= auto DisplayName= "Skyhound Speech Server"`
  then `sc start SkyhoundSpeech`.
- Log: `SkyhoundSpeech.log` next to the exe, started fresh at each start. Speech requests are logged by voice, speed
  and length only, not the text (every user can read the file).
- Test client: `kokoro_say [-save file.wav] [-quiet] [-server] [voice_id] [speed] "text"`, or
  `kokoro_say stop | ping | status | quit | version | voices | idle [<minutes>]`. `-quiet` gets the audio without playing it
  and prints how long the reply took.

## Protocol

Message-mode named pipe `\\.\pipe\SkyhoundSpeech`, one request per message:

- `AUDIO <voice_id> <speed> <text>`: replies `FORMAT <rate> 16 1`, then one message per sentence
  (`PCM\n` + 16-bit little-endian samples), then `DONE`, `STOPPED` or `ERROR <reason>`.
- `SPEAK <voice_id> <speed> <text>`: only when started with `play`; the server plays it.
- `IDLE [<minutes>]`: with minutes (0 = never, up to 1440) sets and saves the idle time; replies
  `IDLE <minutes>`, or `ERROR ...` when it can't be saved. Alone: replies `IDLE <minutes>`.
- `STATUS`: the startup load: replies `STATUS LOADING` (speech waits for it), `STATUS READY`
  (also after an idle unload) or `STATUS ERROR <reason>`.
- `STOP`, `PING`, `VERSION`, `VOICES`, `QUIT` (refused as a service). The `VERSION` reply ends
  with `SERVER <version>`.

Text arrives in the Windows code page and is converted to UTF-8.

## Status

Renamed to the Skyhound Speech Server (was kokoro_server). SkyTools 4.1 downloads the installer from
https://www.skyhound.com/dl/speech/SkyhoundSpeechSetup.exe (Speech tab, "Download and install..."). Source: https://github.com/theskyhound/skyhound-speech-server (created, still empty; the source goes up before
the public release, for the GPL-3 espeak-ng part). Still to do: a full
protocol document.
