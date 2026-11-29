# Spectral EQ filter and character update

Date: 2026-11-29
Branch: `masterlabpro-development`

## Behavior added

Each of the 16 EQ bands can select Bell, Low Shelf, High Shelf, High Pass (12 dB/oct), Low Pass (12 dB/oct), or Notch. The selected band type is a host-automatable parameter. High/Low Pass and Notch do not use Gain; the editor disables that control and the node remains at 0 dB while its frequency is dragged. The graph response and the DSP use the same coefficient designer in `sdk/masterlabpro_spectral_eq_filter.h`.

The EQ has a Digital Q / Analog Q character switch. Digital Q uses the selected Q directly. Analog Q applies proportional-Q behavior to Bell and shelf filters by scaling Q as gain changes. It is a defined filter behavior, not a circuit model or a claim to reproduce a hardware equalizer. The earlier MasterLabX source has six filter shapes, but its Analog/Digital selector belongs to dynamics/compressor, not the EQ; this EQ character control is a new feature.

## Compatibility

- Existing EQ mode parameter 49 keeps its previous 0..2 range and meaning.
- Filter types use IDs 50..65; EQ character uses ID 66.
- Existing serialized 49-parameter EQ states load with the new controls at defaults.
- ABI minor is 1. Host parameter indices 0..639 remain stable; newly added parameters are appended at 640..659.

## Verification

- `spectral_eq_processor` covers actual tone responses for all six filter types, Digital/Analog Q response, prior mode range, and migration of the previous state size.
- Native editor regression exercised the filter selector, Low Pass parameter gesture, disabled Gain behavior, return to Bell, character switch, and a rendered editor capture.
- Latest local Release CTest run: 26/26 passed. Native plugin editor regression passed. These checks were run on Linux; Windows host automation and FL Studio were not verified.

## Historical source inspected

Local old-project source at `/workspace/work/masterlabx/repo/Source/Dsp.h` defines Bell, LowShelf, HighShelf, HighPass, LowPass, and Notch. `/workspace/work/masterlabx/repo/Source/Editor.h` documents fixed 12 dB/oct slopes and provides a per-band selector. The old dynamics UI/source, not the old EQ, contains the Analog/Digital mode. This is a local source inspection; no external web source was used for this implementation.
