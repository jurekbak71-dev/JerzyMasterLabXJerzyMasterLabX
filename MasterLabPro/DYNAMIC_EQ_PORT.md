# Dynamic EQ port from MasterLabX

## Scope

MasterLabPro now exposes the existing eight-band Dynamic EQ as a dynamically loaded DSP module and a dedicated rack editor. This is a port of the behavior in `../../masterlabx/repo/Source/ModularDsp.h` and its parameter mapping in `../../masterlabx/repo/Source/Processor.h` (the inspected legacy worktree); it does not add another Dynamic EQ to the Spectral EQ module.

## Parameters and DSP behavior

Each band has Frequency, Static Gain, Q, Threshold, Dynamic Range, Attack, Release and Enabled parameters. The 64 parameter IDs retain the legacy band-major order (eight parameters per band). The first three bands are enabled by default; the remaining five are disabled. Frequency, Q, attack and release use logarithmic automation ranges.

The side-chain detector is a notch residual, linked across left and right by selecting the greater absolute residual. An attack/release envelope drives a clamped threshold amount. The signed Dynamic Range is added to Static Gain according to that amount, and a peaking biquad applies the resulting gain. Coefficients refresh at a fixed 32-sample cadence and are smoothed; band enable changes are blended over 20 ms. The module adds no latency and allocates no memory in `process`.

The rack panel selects among all eight bands with a band selector and an explicit Band Active button. Its LED is green when enabled and red when disabled. Seven horizontal sliders edit the selected band. The left response plot draws all eight individual filter responses plus the summed response; the selected filter is highlighted gold, and each band readout shows its measured dynamic action in dB. Frequency response, spectrum, transfer, and time-domain traces share rounded continuous strokes. Module Focus expands the plot and controls, and Remove uses the rack's normal module removal path.

## Host integration

The module descriptor and optional telemetry symbol are defined in `sdk/masterlabpro_dynamic_eq.h`. `ModuleLoader` resolves `masterlabpro_read_dynamic_eq_v1` as an optional export, so modules without this telemetry function remain loadable. The rack editor maps parameter IDs through the existing 64-parameter automation lane. The Windows G3 workflow stages and installs `mlp_z_dynamic_eq.dll` beside the other DSP modules.

## Verification performed

- `masterlabpro_dynamic_eq_test`: 8 bands, positive and negative dynamic range, static gain, threshold transparency, disabled-band transparency, state validation, partition invariance, four sample rates, telemetry, and allocation audit.
- `masterlabpro_plugin_editor_regression`: eight-band selector, Band Active gesture/LED, slider host automation, host-path audio reduction, and GUI PNG render.

The local Windows x64 VST3 build and installer have not yet been run for this change. Listening in FL Studio with this new build remains necessary before calling the port accepted.
