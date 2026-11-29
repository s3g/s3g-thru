# s3g Thru 0.34.3

LFO visualization, broader modulation and more predictable slice editing.

- **LFO Scope:** view all eight LFOs in banks of four, or enlarge a selected trace. See actual smoothed modulation, fast-rate min/max bands and emitted Slice Number hit markers with a LAST HIT readout. Open Capture + Menu → Performance → LFO Scope.
- **Expanded modulation:** Sequence Note Offset, Velocity and Duration work across all 22 engines; Slices also gains per-hit Slice Number modulation. More synthesis, band-level and event controls are available, including synth Tune, FM hit controls, SCANNED excitation, NOISE/PARTIALS levels and Glitch, Texture, Motion and Pulsar controls.
- **Clearer Slices:** CNT shows the active map’s count and MAP identifies its source. CNT is editable for Equal; imported, detected and edited boundaries retain their own count. Non-Equal sources play their complete regions, with POS/FLD reserved. Saved window settings return when Equal is selected.
- **Live browser editor:**

  - LFO destinations use grouped full names and follow the target part and engine. Unavailable saved routes remain identifiable.
  - LFO panels explain part setup versus trig locks and provide an Edit LFO setup shortcut.
  - The waveform follows the latest actual triggered slice without selecting a step. Corrected an extra-slice display error in edited maps ending before the file’s end.
- **Editing and reliability:** fixed held-step encoder routing so NOTE edits cannot fall through to lane RATE. Matched Slices TRIG/BURST spacing, removed the duplicate slice caption and retained missing-slice warnings. Corrected saving/recalling synth-filtered LFO assignments and smoothed NOISE bank normalization during band-level changes.
- **Manual and help:** updated modulation coverage, Slices workflows, Scope instructions and screen illustrations.

Update through Schwung Manager using the catalog entry or `https://github.com/s3g/s3g-thru`, or install this release’s `s3g-thru-module.tar.gz`. Reopen Thru and hard-refresh the browser editor after updating.

Existing projects remain supported. See the [Projects guide](https://s3g.github.io/s3g-thru/projects.html) for backup and restore.
