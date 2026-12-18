# Chop Sampler (VST3)

A slice sampler for FL Studio and other DAWs. Load a loop or song, chop it across 16 pads, and play the chops from MIDI.

## Get the Windows plugin (no coding needed)
1. Create a free GitHub account and a new repository.
2. Upload this whole folder (including the hidden `.github` folder) to it.
3. Open the Actions tab, run "Build VST3 (Windows)" and wait a few minutes.
4. Download the `ChopSampler-VST3-Windows` artifact and unzip it. You get a folder called `Chop Sampler.vst3`.

## Or build locally
Install Visual Studio 2022 (Desktop C++) and CMake, then:

    cmake -S . -B build -G "Visual Studio 17 2022" -A x64
    cmake --build build --config Release --target ChopSampler_VST3

## Install in FL Studio
1. Copy `Chop Sampler.vst3` into `C:\Program Files\Common Files\VST3`.
2. In FL: Options > Manage plugins > Find installed plugins.
3. Add it from the Plugin database (Installed > Generators) or the channel rack "+" menu.

## Using it
- Drop an audio file on the window or press Load audio.
- Pads 1-16 map to MIDI notes starting at the Root note (default C3 in FL naming, MIDI 36). Play them from the piano roll, a MIDI keyboard or the pads.
- Pad velocity controls volume. Per slice: pitch, volume, reverse, and mode (one-shot, gate, loop).
- Chop 16 equal / Chop at hits set the slices. Drag slice edges to trim, Shift+drag to redraw.
- Drag MIDI to DAW (or Save MIDI) exports the slices as notes at their original positions, so dropping it in the piano roll replays your loop. Rearrange the notes to make a new beat.
- The audio (up to 3 minutes) is saved inside your FL project.
