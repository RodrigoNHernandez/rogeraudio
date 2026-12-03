# Roger

By Roher Audio. VST3 analysis plugin (it is not an EQ and it only changes the audio while you use the frequency solo) that shows where the track it is
inserted on overlaps in frequency with another track chosen through the sidechain. SPAN-inspired display.

## How to read it

- **Blue curve**: spectrum of the track the plugin is on. **Magenta curve**: spectrum of the sidechain track.
- **Area under both curves**: heat map (blue -> yellow -> red) showing how severe the collision is.
- **Bar under the graph**: collision severity per frequency, at a glance.
- **Overlaps button** (top right): opens/closes the panel with the 5 worst zones, ranked, with their level
  (MILD / MODERATE / CRITICAL) and peak frequency. It is hidden by default.
- **Zoom**: click on the graph, hold and drag **up** to zoom in / **down** to zoom out on the frequency axis
  (centred on the point you clicked). The mouse wheel also zooms. **Double-click** resets.
- **Live / Average buttons** (top right): *Live* shows what is playing now. *Average* shows the long-term average of the
  whole section; only the moments when both tracks sound are counted, so collisions that repeat over time stand out.
  **Reset** clears the average. The average keeps accumulating in the background, even with the window closed.
- **Snapshot button**: captures the current curves and keeps them on screen as dashed lines, to compare before and after
  a change (for example an EQ cut). Click again to remove them.
- **Peak labels**: the main spectral peaks of each track are labeled with frequency, note and cents (A4 = 440 Hz), measured
  with a long FFT (about 1.5 Hz per bin at 48 kHz). They can be switched off in Settings.
- **Which track dominates**: each zone in the Overlaps panel says which source it collides with, which track is louder there and by how many dB.
- **Reference mode** (the *Reference* button, top right): compares the track Roger is on, usually the mix bus, with a reference
  song, like a tonal balance meter. Press *Load...* and choose a WAV, AIFF or FLAC file (others depend on what your system can
  decode); Roger measures its integrated loudness (BS.1770) and its average Mid and Side spectra, using only the parts above the
  loudness gate. The reference is saved with the project.
  - *Level matching*, chosen in the drop-down: *To mix (auto)* keeps the reference at the loudness of your mix; *To mix (press
    Match)* does it once when you press *Match*; *Both to -14 / -16 / -23 LUFS* brings both to a target loudness (display only).
    The gain slider adds a manual offset.
  - The graph shows the reference with a +-3 dB band; orange where the mix has more energy, blue where it has less. The panel
    shows four broad bands (Low, Low-mid, High-mid, High) and the biggest differences. *Live* or *Average* picks which mix curve is used.
- **LUFS meter**: bottom left, momentary / short-term / integrated loudness of the track Roger is on (*Reset* restarts the integrated value).
- **Channel** (Mid or Side): which part of the stereo signal is analysed, for the overlaps between tracks and for the reference.
  Mid is L+R (the same as mono); Side is L-R. Switching it restarts the averages.
- **Frequency solo**: hold **Shift** (same key on Windows and macOS) and click on the graph, keep the mouse button
  pressed to listen only to that frequency region; move the mouse sideways to sweep. Release to go back to the normal sound.
  While soloing, the output of the track is replaced by a band-pass of the chosen region.
- **Settings button** (top right): text size (100-175%), what the solo listens to (this track + all sidechains / this track only /
  all sidechains only / one specific sidechain, alone or with this track), the solo bandwidth (1/6, 1/3 or 2/3 octave) and the
  peak labels. Settings are saved for all instances.
- Hovering the graph shows frequency, level of each track and collision %.
- Hover any control to get a tooltip explaining it.

## Controls

- **Slope**: tilts the display in dB/oct so normal music looks flat (0 = flat, 4.5 = SPAN-style). It also affects how collisions are measured.
- **Smoothing**: averages neighbouring frequencies into 1/N-octave bands. 1/3 and 1/2 = smooth; 1/24 or Off = detailed but jagged. Wider smoothing merges narrow peaks into broader zones.
- **Range**: visible level range (60/90/120 dB). Display only.
- **Sensitivity**: how far below the quieter track's peak an overlap still counts as a collision (10-60 dB).
  Low = only the loudest overlaps; high = quieter overlaps are flagged too.
- **Decay**: how fast the curves fall after a peak (dB/s).

## How severity is calculated

1. 8192-point FFT (Hann window) of each source, smoothed to 1/N octave, with slope compensation (like SPAN).
2. At each frequency the **lower** of the two levels is used: there is only a conflict if **both** are loud.
3. That level is measured against the reference = the peak of the quieter of the two tracks. **Sensitivity** sets the window (dB).
4. It is reduced if one track is much louder than the other, and averaged over time (fast rise, ~1 s fall),
   so an isolated hit weighs less than a sustained clash.
5. Contiguous zones with severity > 0.30 are grouped, ranked and classified: peak >= 0.70 critical, >= 0.50 moderate, otherwise mild.

Thresholds live in `Source/SpectrumEngine.cpp` (`computeSeverity` and `findZones`).

## Build

Needs CMake 3.22+ and a C++17 compiler. JUCE 8.0.6 is downloaded automatically.

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

The VST3 ends up in `build/Roger_artefacts/Release/VST3/`. The workflow `.github/workflows/build.yml`
builds for Windows and macOS on every push; get the plugin from *Actions -> Artifacts*.

Offline tests (synthetic signals): `cmake -B build -DROGER_BUILD_TESTS=ON && cmake --build build --target EngineTest ProcessorTest`
(`EngineTest` checks the analysis, loudness meter and reference analysis; `ProcessorTest` runs the whole plugin processor with
several sidechain inputs, Mid/Side, a reference file and the saved state).

### Install

- Windows: copy `Roger.vst3` to `C:\Program Files\Common Files\VST3` (delete any old `OverlapScope.vst3` first)
- macOS: copy to `~/Library/Audio/Plug-Ins/VST3` and, since the binary is unsigned:
  `xattr -cr Roger.vst3 && codesign --force --deep -s - Roger.vst3`

## Sidechain in the host

Roger has **up to four sidechain inputs** (Sidechain 1 to 4), so this track can be compared with several other tracks at once.
Enable the plugin's sidechain input in your DAW and choose which track feeds it; the exact steps are different in every DAW
(see its manual under "sidechain").

- Any DAW that supports plugin sidechains can feed **Sidechain 1**.
- **Several sources at once** only works in DAWs that let you enable more than one sidechain input on a plugin. If yours offers
  just one, compare one source at a time and use the Snapshot button to keep the earlier comparison on screen.
- Every source is drawn in its own color (1 magenta, 2 orange, 3 green, 4 yellow) and gets its own collision measurement.

## Fonts

The UI uses Poppins Italic and Poppins SemiBold Italic (embedded, SIL Open Font License 1.1; see `Assets/OFL.txt`).

## License

JUCE is distributed under AGPLv3 or a commercial license. If you plan to sell or distribute the plugin closed-source, you need a commercial JUCE license.
Company name and plugin/manufacturer codes are set in `CMakeLists.txt` (`COMPANY_NAME "Roher Audio"`).

## Ideas for next versions

- Stereo / Mid-Side analysis
- Output level compensation for the frequency solo
- Phase / coherence view between the two tracks (low end)
- Several references averaged into one curve, and saved target curves
- Listening to the reference through Roger (A/B with level matching)
- Freeze and compare snapshots, export the zone ranking
- Percentile-based severity reference instead of peak (more robust to isolated peaks)
