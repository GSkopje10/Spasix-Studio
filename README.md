# SpasiX Studio

**An AI-powered recording studio for singers and guitarists.** Plug in, press record and get a
finished, mastered song. An AI producer listens to every take and tells you what to fix.

![AI Producer](docs/images/ai-producer.jpg)

## What it does today (v0.1)

| | |
|---|---|
| **01 Setup** | Three ways to record: **Split Rig** (vocal mic + guitar on its own line), **One Mic** (voice and guitar together through one studio mic) and **Quick Sketch** (phone/laptop mic). One-click **Auto Setup** finds your Focusrite/Scarlett and picks the lowest-latency driver. A 6-second **Sound Check** tells you if your gain is right. |
| **02 Record** | Big record button, 1-bar count-in, click, low-latency monitoring through effects, live waveforms. Every take is saved automatically as dry 24-bit WAV, so all processing stays editable. |
| **03 AI Producer** | Listens to each track and reports **clipping, level, background noise, plosive pops, harsh "S" sounds, pitch (flat/sharp notes), timing vs. the click and tonal balance**. Gives a score, a verdict (*Keeper / Punch in / Record again*) and the exact bars to redo. **Apply AI Chain** builds an EQ, de-esser, compressor and gate tuned to what it heard. |
| **04 Mix** | One channel strip per track: 20 presets (*Radio Pop Lead, Warm Plate Ballad, Rock Grit, Big Hall Anthem, Natural Acoustic, Clean Sparkle, Unplugged Session...*), low cut, 4-band musical EQ, compressor, de-esser, gate, warmth, amp sim for electric guitar, "body" for pickup acoustics, tempo-synced delay and room/plate/hall reverb. |
| **05 Master** | Mastering chain (glue, tape warmth, brightness, low end, width, true-peak limiter) to **Spotify, Apple Music, YouTube, Instagram/TikTok or Loud** loudness targets. Exports 24-bit WAV + FLAC. |

### Split Rig: keeping vocals and guitar apart
When the guitar is on its own line input, the guitar signal is captured cleanly, but the guitar
(amp or acoustic body) still leaks into the vocal mic. SpasiX uses the clean guitar line as a
reference and **adaptively cancels the guitar bleed from the vocal mic**. Point the back of the
vocal mic at the guitar and wear headphones for the best separation.

## Get the app (Windows)

1. Open the repository's **Actions** tab on GitHub, then the latest **Build** run.
2. Download **SpasiX-Studio-Windows** at the bottom, unzip it and run `SpasiX Studio.exe`.
   (Windows SmartScreen may warn about an unsigned app: choose *More info, then Run anyway*.)
3. Go to **Setup**, then **Auto Setup**, then **Sound Check**, and record.

Your songs live in `Documents\SpasiX Studio\<Song name>\Take N\`, with exports in `...\Exports\`.

Shortcuts: **Space** play/stop, **R** record.

## Screens

| Setup | Record |
|---|---|
| ![Setup](docs/images/setup.jpg) | ![Record](docs/images/record.jpg) |
| **Mix** | **Master** |
| ![Mix](docs/images/mix.jpg) | ![Master](docs/images/master.jpg) |

## Roadmap

See [docs/ROADMAP.md](docs/ROADMAP.md). Next up: natural pitch correction, punch-in recording,
AI arrangement (drums, bass, keys built from your chords and structure), AI stem split for
One Mic recordings, and video recording with social-media export.

## Project layout

```
core/      Pure C++17 audio engine: DSP, AI take analysis, presets, mastering (no dependencies)
tests/     Core engine tests
app/       JUCE desktop app (Windows first; also builds on macOS/Linux)
docs/      Building, roadmap, screenshots
```

Building from source: [docs/BUILDING.md](docs/BUILDING.md).
