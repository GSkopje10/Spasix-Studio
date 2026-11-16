# SpasiX Studio Roadmap

## Feedback notes (to act on)

### Signature Unplugged Soul preset (2026-10-26, on the old one-mic cover)
Verdict: liked it, keep it as is for now. Revisit after recording with a better studio mic (SM7B).
- [ ] **"Small whispering effects in the background"**: probably the doubler (chorus-like shimmer), the exciter
      (hissy top) and/or the quarter-note echo on a quiet voice. Try doubler off, exciter halved, delay lower / off,
      and A/B each one on its own.
- [ ] **Lacking a bit of depth**: more chest (low shelf around 150 Hz +1 dB more), smaller 315 Hz cut, longer pre-delay
      so the voice stays in front of the reverb.
- [ ] **A bit more reverb, "professional / studio"**: bigger, smoother plate or vocal hall (more send, longer tail,
      darker damping) rather than more echo.
- [ ] Re-tune both Signature presets on a real SM7B + Scarlett take (vocal and guitar on separate tracks).

### Earlier feedback (v0.2.4), done in v0.3
- [x] Delay test you can accept or set by hand, saved for every launch
- [x] Hear yourself on Bluetooth headphones (with delay compensation)
- [x] Clear recording status, step-by-step guide with Next buttons, Cubase-like timeline on every tab
- [x] AI backing vocals and AI band; AI chain button greys out after applying, with listen before / after
- [x] Import Cubase .trackpreset chains; AI picks the best chain for your voice
- [x] Import professional recordings to mix / master; FX on / dry switch
- [x] Confirmation boxes; Scarlett setup panel; Scarlett + Bluetooth headphones together
- [x] Import a video, edit its sound, export the video with the new sound

## Feedback round, 14-15 Nov 2026 (v0.3.24)
Done: natural presets (no echo / chorus / doubler / exciter / tape grit on acoustic guitar; personal vocals echo-free),
bleed cleaner off + "experimental", gentle AI balance, Hands-Free headset warning + Refresh devices, one transport
(Play / Pause / Stop), REC only on the Record tab, export choices (master / mix / dry / separate tracks, WAV / FLAC / MP3),
progress screen with Pause / Cancel / Done, export greys out once done, Undo AI levels, Record tab = this session +
New recording, Pool on Home, Load & play versions, colours per instrument, sound-check advice, in-app updater.

Built in v0.3.29 (15 Nov 2026): timeline editing (select, cut, silence, keep only, fades, undo / redo, zoom / scroll),
one-mic placement coach + two-mic bleed test, Clean up recording (clicks, dropouts, hiss; originals kept), in-app player
with Play / Pause, Pool tabs Dry recordings / Exports + one-click Export dry, "also export dry" option, AI suggestions per
track (your presets first), My sounds profiles, five colour themes.

Still to do:
- [ ] Presets tuned on the dry Lead Vocal.wav + Guitar.wav (waiting for the files)
- [ ] Split / join clips and moving parts in time (today: cut, silence, keep, fades)
- [ ] Hover preview of a preset before applying it

## Next steps
1. **Test v0.3 on the laptop**: Scarlett + Sony headphones, delay set once, record a vocal + guitar take, run AI Producer,
   try Signature Soul Vocal, master, and try one video.
2. **Send back** the first SM7B take (vocal and guitar as separate files) and screenshots of anything confusing.
3. **Sound pass** from the notes above: depth, reverb, remove the whispering, tuned on the SM7B take.
4. **The perfect take**: punch-in over the bars the AI marks, take comping, natural pitch "tighten",
   reference-track matching ("make it sound like this song").
5. **AI arrangement, better instruments**: higher-quality instrument sounds, song sections, plain-words edits
   ("less busy drums in verse 2", "bigger last chorus").
6. **One Mic, separated**: split one-mic recordings into vocal and guitar so each gets its own chain.
7. **Video and social**: record video with the audio, vertical clips, posting to Instagram / TikTok / YouTube.

## Built in the "complete studio" round
- VIP presets made from the singer's own dry takes (4 vocal, 3 guitar), a dynamic EQ for the high-note honk,
  and an automatic tone fit that matches each preset to the recording it goes on
- Multi-instrument songs: bass, drums, keys, sax/horns, backing vocals, electric guitar (DI or amp mic);
  up to 16 tracks; "+ Add a part to this take" records while the take plays; punch-in from the playhead
- Click & tempo: tap tempo, time signature, 1-2 bar count-in, click sounds and volume
- Mastering templates (VIP acoustic, ballad, live, pop, loud, clean, social, vintage) + your own; ceiling and loudness
- AI Producer (trim, clean, VIP presets fitted per track, levels, master, version, export + dry) and hands-free recording
- SpasiX instruments (piano, e-piano, organ, pad, strings, two basses, drums) on MIDI / computer keys / mouse, recordable
- Every interface input is opened; "Detect my instruments" names what's on each input and sets up the tracks
- Export folder choice; small "for Claude" MP3; Dry Original Recordings folder; version shown + Check for updates

## Next: our own production engine (full-band arrangements)
To be designed together: sampled / modelled professional instruments, an arranger that writes parts from the
singer's melody and chords, several styles to choose from, stems + master saved in a "Full band" Pool tab.
