# Flow Music prompt: lossless-encoder stress-test track

Purpose: generate one listenable piece of music that is also a hard, realistic test for a lossless audio encoder (`.7ZLAF`, FLAC and similar). The encoder-stressing properties are listed in section 2 so you can check the result.

Use the prompt in section 1 as-is. If Flow Music lets you set duration, format or quality, use the settings in section 3. Keep the file for local testing and for publishing benchmark numbers; check Flow Music's terms for what you may do with generated audio before publishing the audio itself.

## 1. The prompt (copy and paste)

```
A four-minute cinematic electronic piece with a live-band feel, mastered loud but clean, built as a journey through very different textures. It must sound genuinely musical and polished, not like a test tone.

Structure and sound, in order:

0:00-0:20  Near-silent intro. A single soft felt-piano note with long natural reverb tail fading into almost silence, then two seconds of true silence before the next section starts. Very quiet, intimate, wide and airy.

0:20-0:55  Solo acoustic section. Close-miked fingerstyle nylon guitar and a warm upright bass, very dry, mono-compatible, with natural string noise and room tone. Gentle dynamics, tender and slow, around 72 BPM.

0:55-1:35  Dense orchestral build. Full string section, brass swells, timpani and a choir singing "ah" in wide stereo, with lots of overlapping harmonics and a big hall reverb. Dynamics rise from soft to very loud.

1:35-2:10  Band drop. Hard-hitting live drum kit with bright crash cymbals and open hi-hats, distorted overdriven electric guitars panned hard left and right, a growling synth bass, and a gritty lead synth. Loud, aggressive, full-spectrum, with fast fills and sharp snare cracks. Around 128 BPM.

2:10-2:40  Texture and noise. Granular ambient noise bed: rain, wind, vinyl crackle, shimmering tape hiss and airy white-noise sweeps rising from low rumble to very high frequencies, over a slow evolving synth pad. Wide, shimmering, very detailed.

2:40-3:05  Transient playground. Sparse, precise percussion: rimshots, claves, glass clinks, finger snaps, hand claps and tiny clicks at irregular intervals with clear gaps of silence between them, over a deep sub-bass pulse down to 30 Hz. Crisp and clean.

3:05-3:40  Everything at once. All previous elements return together for the emotional climax: orchestra, band, choir, synths and noise textures, loud and full, hard-panned parts, a few moments of pure mono bass and a few moments of extreme stereo width. A short hard stop on the last downbeat followed by half a second of silence.

3:40-4:00  Quiet outro. A solitary pure sine-like synth tone gliding slowly from low to high with no other sound, then fading to a very quiet tail. Clean, simple, hypnotic.

Production notes: high-fidelity, wide dynamic range overall (very quiet to very loud), full frequency range from deep sub-bass to bright air above 16 kHz, no heavy limiter pumping, no lo-fi filtering, no spoken words, no vocals except the choir "ah". Keep the whole piece coherent in key (A minor) and tempo so it feels like one composition.
```

## 2. Why each part stresses an encoder

| Section | What it exercises |
|---|---|
| Near-silence and true silence | Best case for prediction and run-length style coding; checks handling of digital zero, very low levels and fade tails. |
| Dry solo guitar/bass | Highly predictable, tonal, low-level audio: where long prediction filters pay off. |
| Orchestra and choir | Dense overlapping harmonics, slow dynamics, wide stereo; many partials for predictors to model. |
| Loud band drop | Full-scale content, sharp transients, distortion and clipping-like peaks; large residuals and rapidly changing statistics. |
| Noise and texture bed | Noise-like, high-entropy audio that resists prediction; the hardest realistic material for any lossless codec. |
| Sparse transients over sub-bass | Clicks after silence (block-boundary and window-adaptation behaviour), plus strong low-frequency content. |
| Everything at once | Peak bit-rate; hard-panned and mono/wide stereo passages test stereo decorrelation choices (left/right, mid/side). |
| Pure gliding tone and quiet tail | Near-perfect predictability followed by a very low-level fade, checking low-bit handling at the end of the file. |

Together they cover: very wide dynamic range, full-band spectra, noise, tonal purity, transient density, stereo extremes and long silences, all inside a track a person can enjoy.

## 3. Settings to use

- Length: about 4 minutes (long enough for variety; short enough to test quickly).
- Output: the highest quality and the highest sample rate and bit depth Flow Music offers, ideally WAV or FLAC at 24-bit, 48 kHz or higher. If it only offers a lossy format (MP3/AAC), decode it to WAV first; the lossless test is then on the decoded audio and the result should be labelled as such.
- Keep the original download untouched and name it clearly, for example `flow_stress_test_4min.<ext>`.

## 4. After you have the file

1. Put it in a folder by itself, for example `build\flow_corpus\`.
2. Check the round trip: `7zlaf-cli verify build\flow_corpus\flow_stress_test_4min.wav --tamper`
3. Compare against FLAC: `python scripts\compare_flac.py build\flow_corpus --out docs\benchmarks\flow --title "Flow Music stress-test track"`
4. Listen once through to confirm it sounds good, and note anything odd (clipping, artefacts) in the results file.
