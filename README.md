# FrequenSee

A lightweight VST3 / AU metering plugin: spectrum, a 3D view of the stereo field, and the
loudness numbers you need for mastering, in one window. Audio passes through untouched.

![FrequenSee](docs/screenshot.png)

## What it shows

**Spectrum** – log-frequency analyser with peak hold. Stereo, Left / Right or Mid / Side;
2048 – 8192 point FFT; adjustable response, 1/6 or 1/3 octave smoothing, tilt (flat, 3 or
4.5 dB/oct) and range. Hover for frequency, musical note and level.

**Stereo field (3D)** – one ridge per frequency band, bass at the front and air at the back.

- *Where* a ridge sits, left to right, is where that band sits between the speakers.
- Its *height* is the band's level.
- Its *spread* is how decorrelated the band is: mono content is a needle, wide content a hill.
- It turns to the warning colour when the band is *out of phase*.

So a glance answers "is my low end mono?", "what is hanging off to one side?" and "which band
will cancel in mono?". Drag to orbit, double-click to reset.

**Loudness and levels**

| Readout | Meaning |
| --- | --- |
| Momentary / Short term / Integrated | ITU-R BS.1770-4 / EBU R 128 loudness (400 ms, 3 s, gated programme), with the highest momentary and short-term values and the distance to your target |
| Range | EBU Tech 3342 loudness range (LRA) |
| True peak | Inter-sample peak (4x oversampled), held until reset; amber above -1 dBTP, red at 0. Counts every time the signal goes over -1 dBTP, the ceiling most streaming services ask for |
| PLR | Peak-to-loudness ratio (true peak minus integrated) |
| PSR | Peak-to-short-term ratio: how squashed the last three seconds are |
| Correlation / Width | Phase correlation, side-to-total energy and left / right balance |
| Low end | Correlation below 120 Hz (80 / 150 / 200 Hz in Settings): mono, wide or out of phase. Also shown as a badge on the stereo field |

Plus L / R true-peak bars and a loudness history against the target line: the last 1, 2 or
5 minutes, or the **whole song** since the last reset (up to 30 minutes) with the loudest
section, the integrated level and every true-peak over marked.

**Streaming** – how much Spotify (Normal and Loud), Apple Music, YouTube, Tidal, Amazon Music
and Deezer turn your track up or down, from its integrated loudness and true peak: Spotify
raises quiet tracks only until the peak reaches −1 dBTP, YouTube and Tidal only turn loud
tracks down, and Spotify Loud flags when its limiter will catch peaks. Click **LISTEN** on a row
to hear the track at that level: the plugin's output changes while listening, and goes back to
normal when you click again or close the window. Values were checked in December 2026; those
marked ≈ are reported by engineers rather than published by the service.

**Goniometer** – the classic vectorscope: mono is a vertical line, a wide mix a broad cloud,
and anything spreading sideways is out of phase.

**Phase by frequency** – correlation per band, so you can see exactly which part of the
spectrum is wide or out of phase.

These three are off by default; switch them on from the top bar (or the **PANELS** menu when
the window is too narrow to show a switch for every panel).

**Waveform** – the last 17 seconds, coloured by frequency content the way DJ software does
it: red where the lows dominate, green for mids, blue for highs, and blends in between (a
kick with a hat on top reads magenta). Switch it to theme colours in Settings.

**Oscilloscope** – a triggered trace of the last 5 – 100 ms, locked to a zero crossing so a
steady tone stands still. Follows the spectrum's channel mode (sum, left / right, mid / side).

**Spectrogram** – a scrolling heat map of the last 13 seconds: frequency across, time running
down, level as colour.

**VU meters** – a pair of classic needle meters with the analogue scale and 300 ms
ballistics. 0 VU is a sine at -18 dBFS by default (-14 or -20 in Settings).

These three are off by default; switch them on from the top bar.

![All nine panels](docs/panels.png)

**K-system meters** – Settings → Meters → Level meters switches the level meters from true
peak to K-20, K-14 or K-12: average (RMS) level with 0 at -20, -14 or -12 dBFS, amber up to +4
and red above, with each channel's peak as a thin line. The highest true peak since reset is
shown above the bars in every mode.

**Mastering checks** – a checklist of the whole measurement, each item passed, worth a look or
failed, with a line of advice: loudness, true peak, clipping, dynamics (PLR), loudness range, mono
compatibility, low end, balance, DC offset and tonal balance. **Check for** (click the panel's
corner caption, or Settings → Checks) sets the limits used: a mix going to mastering (headroom,
-3 dBTP), a streaming master (target ±1 LU, -1 dBTP), a loud club master or broadcast delivery
(EBU R128, ±0.5 LU).

Hover a check for when things happened: the times of overs, clips, stretches out of phase and
the loudest 3 seconds (since reset), so you know where to listen. The exported report lists the
same moments.

**Dynamics** – a histogram of PSR (true peak of the last 3 s minus short-term loudness) over
the whole song, so you can see at a glance how much of a track is squashed, plus crest factor,
PLR, sample peak, RMS, DC offset and a clip counter (passages of three or more samples at full
scale, or any sample over it). Click the histogram to switch it to short-term loudness: how much of the song sat at each
level, with your target (dashed) and the integrated loudness (solid) marked.

**Tonal balance** – the average spectrum in six broad bands (sub, bass, low mids, mids,
presence, air) against a target range. With a reference loaded the target is the reference;
otherwise one of four rough curves (Balanced, Bass heavy, Warm, Bright) in Settings → Checks.
Levels are relative to the middle of the spectrum, so loudness does not matter.

![Checks, tonal balance and dynamics](docs/checks.png)

**Reference compare** – with a reference loaded, this track against it in the same six bands:
**tone** (level difference with loudness matched), **width** (difference in the side share of
each band, so you can see where your mix is wider or narrower) and **punch** (difference in how
far each band's loud moments rise above its typical level, a sign of compression). Zero means
the same as the reference. A file reference carries all three; a captured one too.

![Reference compare](docs/compare.png)

**Loudness targets** – Spotify / YouTube (-14 LUFS), Apple Music (-16), EBU R128 (-23),
ATSC A/85 (-24), club (-9) and loud master (-11), in Settings → Loudness.

**Loudness report and export** – click the readouts for **Copy loudness report**: integrated,
range, true peak, overs, PLR, maxima, sample peak, clips, DC offset, the checks and the tonal
balance as text, ready to paste into notes or an email to a client. The same menu can
**Export report…** to a text file, **Export loudness timeline (CSV)…** (momentary, short-term
and true peak every 100 ms since reset, for a spreadsheet), **Export moments (CSV)…** (each over,
clip, out-of-phase stretch and the loudest part with start and end times, handy for placing DAW
markers) and **Save window snapshot (PNG)…**.

**Reference spectrum** – compare your track's tonal balance against another one:

1. **Drop an audio file** (WAV, AIFF, FLAC, OGG, MP3, or M4A on macOS) anywhere on the FrequenSee
   window, or choose **REF → Load reference file…**. It is analysed in the background with
   the same measurements the plugin uses live, so it lines up exactly, and its integrated
   loudness is shown next to the curve.

   Or capture a track instead: put FrequenSee on the reference track, play it for a while,
   then choose **REF → Capture this track's average**. This captures the long-term average
   spectrum, not a single moment.
2. Every FrequenSee in the session now shows it as a dashed line, for example the one on your
   master. Hovering the spectrum shows how many dB you are above or below it at that frequency.
3. **Match level** (on by default) shifts the reference to your track's level, so a louder
   reference shows differences in tone, not volume.

4. **Listen (A/B)** – with a reference loaded from a file, click **A/B** in the top bar (or
   **REF → Listen to the reference**) to hear the reference through the plugin instead of your
   track, at the same loudness when Match level is on, so you compare by ear without the louder
   one winning. While the host plays, the reference follows the song position (bar 1 lines up with
   its start); an amber strip along the top shows when you are hearing it. The meters keep
   measuring your track. Click again to go back; the switch crossfades in 30 ms.

5. **Monitor** – the MONITOR button in the top bar lets you listen in mono, to the side signal
   only (what disappears in mono), left or right only, or solo one of the six tonal bands. You can
   also click a band in the Tonal balance or Reference compare panel to solo it. It works on the
   reference during A/B too, so you can compare just the lows of both. Only the output changes;
   switching fades over 20 ms and everything returns to normal when you close the window.

The reference is saved with the project. **RESET** restarts the loudness measurement and the
average together.

![Reference overlay](docs/reference.png)

**Tooltips** – hover any readout, panel title, top-bar button or setting for a short
explanation of what it shows and what a good value looks like. Turn them off in
Settings → Appearance once you know your way around.

## Arranging the window

**LAYOUT** in the top bar switches between ready-made arrangements: Default, Mixing (spectrum,
spectrogram, stereo field, oscilloscope), Mastering (loudness first, readouts as a block, the
waveform along the bottom), Minimal, Meters (VU, loudness history, readouts) and Everything.
**Save current layout…** stores your own arrangement, with its panel switches, under a name;
saved layouts are kept in your user folder and are available in every project.

![Default, Mixing, Mastering, Minimal, Meters and Everything](docs/layouts-presets.png)


- **Resize a panel:** drag the gap between two panels, sideways or up and down.
- **Move a panel:** drag it by its top edge (a small grip appears) and drop it on the left,
  right, top or bottom half of another panel, or on the very top or bottom of the window to
  give it a full-width row. The readouts reflow into a strip, a block or a sidebar.
- **Show or hide a panel:** click its name in the top bar (SPEC, SGRAM, WAVE, SCOPE, FIELD,
  GONIO, PHASE, TONAL, HIST, VU, PEAK, DYN, STATS, CHECK, STREAM); an underline marks the ones that are on. The same switches are
  in Settings → Panels, where **Reset layout** puts everything back.
- **Pop a panel out:** hover its top edge and click the small window icon in its top-right
  corner. The panel moves into a floating window of its own that you can resize and put on
  another screen; closing that window docks it again.

Pop-out windows stay open when the host hides or closes the plugin window, so a meter can
stay on screen while you work on other tracks. **Keep on top** (Settings → Pop-out windows,
on by default) holds them above other windows. The host owns the main plugin window, so
that one can only be kept on top by the host itself (or in the standalone app, where the
setting applies to it too).

The arrangement is saved with the project, like every other setting.

![Two custom arrangements](docs/layouts.png)

## Customising

**Settings** (top right):

- six themes: Midnight, Aurora, Ember, Neon, Mono, Paper
- seven spectrum styles: Filled, Line, Bars, Segments (LED matrix), Mirror (level grows out
  from a centre line; with two channels one takes each half), Stems and Steps
- six stereo-field styles: Ridges, Mesh (see-through wireframe), Pins (a dot per band on a
  bar as wide as the band), Arcs (listener at the front, bass close, air far away), Glass
  (translucent ridges, so nothing hides behind the bass) and Blocks
- waveform colour: spectral or theme
- glow, frame rate, every analyser option above, field drift, loudness target
  (-9, -14, -16, -23 LUFS) and reset-on-play

![Styles](docs/styles.png)
 The window is freely resizable.
Everything is saved with the project.

![Paper theme, Mid / Side](docs/screenshot-paper.png)

## Performance

- The audio thread only runs the loudness filters, the true-peak interpolator, the waveform
  bands and a lock-free copy: about 0.2-0.3 % of one core at 48 kHz stereo, with no allocation
  and no locks. Gating uses histograms, so memory is fixed however long the session runs.
- FFTs run on the UI thread, and only while a FrequenSee window is open.
- Drawing is plain vector graphics with no OpenGL context. Static parts (grids, the VU dials,
  the shading under the spectrum) are cached as images, numbers repaint only when their text
  changes, and nothing repaints while the input is silent.
- The oscilloscope, spectrogram and 3D field are the most expensive panels to draw. With
  everything on, **Frame rate → 30 fps** halves the drawing work and **Glow → Off** trims it
  further; hiding panels you are not using helps most.

`FrequenSeeTests` prints the cost of one repaint of every panel when run with
`AF_PAINT_TIMES=1`.

## Installing

Download the build for your system from the **Artifacts** at the bottom of a successful run
on the repository's **Actions** page.

**macOS:** open `FrequenSee-macOS` and double-click **FrequenSee.pkg**. It installs the VST3 and
the AU into `/Library/Audio/Plug-Ins` and removes any copies you installed by hand into your
own plug-in folders, so there are no duplicates. The package is not notarised, so the first
time macOS refuses to open it: go to **System Settings → Privacy & Security**, click
**Open Anyway** next to the FrequenSee message, and open it again. Then restart your DAW and
rescan plug-ins.

**Windows:** copy `FrequenSee.vst3` into `C:\Program Files\Common Files\VST3`.

**Linux:** copy `FrequenSee.vst3` into `~/.vst3`.

## Building

Requires CMake 3.22+ and a C++17 compiler (Xcode, Visual Studio 2022, or GCC / Clang).
JUCE 8 is downloaded automatically.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

The plugins end up in `build/FrequenSee_artefacts/Release/` (`VST3/`, and `AU/` on macOS;
a standalone app is built too). Add `-DAF_COPY_AFTER_BUILD=ON` to install them into your user
plugin folders as part of the build. For a universal macOS binary add
`"-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"`.

On Linux install the JUCE dependencies first:

```sh
sudo apt install libasound2-dev libx11-dev libxext-dev libxrandr-dev libxinerama-dev \
                 libxcursor-dev libfreetype6-dev libfontconfig1-dev
```

Every pull request and every push to `main` is also built for macOS, Windows and Linux by
GitHub Actions. Each build then checks the plugins the way a host would before publishing them:

- the meter self-test below;
- [pluginval](https://github.com/Tracktion/pluginval) at its strictest level (10) on every
  plugin format: loading, processing at different sample rates and block sizes, saving and
  restoring state, opening and closing the editor, and threading;
- on macOS, the installer package is built, installed on the build machine and the AU is checked
  with Apple's `auval`, so the package itself is tested.

pluginval's logs are kept as a separate artifact for each platform.

### Tests

`-DAF_BUILD_TESTS=ON` builds `FrequenSeeTests`, which checks the meter against the EBU
Tech 3341 / 3342 reference cases and can render the editor to a PNG with a synthetic mix:

```sh
FrequenSeeTests                      # meter checks
FrequenSeeTests shot.png 3 2 1 0 1040 640 2   # + snapshot: theme, spectrum style,
                                                # channels, settings open, width, height, field style
```

## Licence note

FrequenSee is built on [JUCE](https://juce.com), which is dual-licensed (AGPLv3 or a
commercial JUCE licence). Distributing binaries means complying with one of the two.
