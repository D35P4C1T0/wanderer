# Wanderer Saturation

A mono and stereo saturation plugin for macOS (VST3, AU), Linux (VST3, LV2), and Windows (VST3).

| Style | Character |
|---|---|
| Bloom | Warm dynamic saturation with a bright top end |
| Silk | Subtle dynamic saturation with a gentler top end |
| Tape | Smooth, symmetric compression |
| Valve | Asymmetric breakup with even harmonics |
| Clip | Hard clipping for sharp edges |
| Fold | Wavefolding for complex overtones |

**Controls:** Drive, Amount, Bias, Tone, Mix, Output, and Bypass. Double-click a knob to reset, or click its readout to type a value.

## Build

Requires CMake 3.22+ and a C++17 compiler (JUCE 8.0.10 is fetched automatically, or pass `-DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE`).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

Built plugins are placed in `build/Wanderer_artefacts/Release`:

- **macOS:** copy `.vst3` to `~/Library/Audio/Plug-Ins/VST3` and `.component` to `~/Library/Audio/Plug-Ins/Components`
- **Linux:** install ALSA, FreeType, Fontconfig, OpenGL, and X11 dev packages; copy `.vst3` to `~/.vst3` and `.lv2` to `~/.lv2`
- **Windows:** copy `.vst3` to `C:\Program Files\Common Files\VST3`
