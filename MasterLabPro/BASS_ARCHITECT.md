# Bass Architect

Module M5 in the [MasterLabPro development specification](https://app.notion.com/p/4235fed1901b81b08df0e02b4422a493). Main rack and editor keep the approved [GUI 02](../docs/gui/MASTERLABPRO_APPROVED_GUI_02.md) artwork and positions.

The [MasterLabX predecessor](../Source/BassArchitect.h) uses fixed first-order bands and a tanh enhancement path whose linear term is not fully cancelled. Pro uses a separate sub shelf, lower-frequency rumble shelf, linked transient and sustain control, and independent even and odd harmonic paths. Mono Bass is controlled by Stereo Architect. Existing processors and presets retain their IDs.

- **Sub Bass** controls a ±9 dB low shelf. **Tightness** controls a second shelf at 56% of the Frequency value for excess energy below the working band.
- **Punch** increases or decreases the attack of the linked low band using short and long power envelopes. **Dynamics** attenuates sustained low-end energy above its internal threshold.
- **Harmonics** prioritizes the second harmonic. **Warmth** adds a bounded odd component. Both use a fourth-order low-pass input, DC rejection and an output low-pass. The synthesis is at the host rate. These filters reduce the energy available to alias, but the implementation has no certification or oversampling claim.
- **Frequency** controls the low-end processing range. **Mix** and **Bypass** interpolate dry and processed samples. The minimum-phase filters retain their frequency-dependent phase response. The module reports zero algorithmic latency and has no peak ceiling.
- The dedicated rack editor uses JUCE parameter attachments and measured BEFORE / AFTER / DELTA audio. It does not plot an invented transfer curve for the level-dependent processor.

## Engineering checks

The module regression generates 60 Hz and 3 kHz tones and measures each bin independently. A +6 dB Sub Bass setting at 90 Hz produces roughly +4.97 dB at 60 Hz and less than 0.001 dB change at 3 kHz. At full Harmonics the generated 120 Hz component is approximately 0.032 FS for a 0.3 FS fundamental. Additional probes check Tightness, Dynamics, Warmth, signed Punch, transparent bypass, block-size invariance, state round-trip and finite output across supported sample rates.

The native editor regression drives the hosted Sub Bass slider, measures the output, checks the live analyzer and records screenshots at 1586 × 992 and 800 × 500. Production acceptance still requires level-matched music, FL Studio and user review.

Function references reviewed: [iZotope Low End Focus](https://www.izotope.com/community/blog/mastering-bass-with-low-end-focus) for transient versus sustained low-end contrast and [Waves Renaissance Bass guide](https://assets.wavescdn.com/pdf/plugins/renaissance-bass.pdf) for original bass and generated harmonics as separate controls. The DSP is independent of those products.
