# Third-party notices

This document covers code, bundled assets and published methods directly
incorporated into or adapted for s3g Thru. It also records source provenance
for adaptations from other s3g projects.

## Schwung plugin ABI

The minimal ABI declaration in `include/thru_schwung_abi.h` follows the
MIT-licensed Schwung `plugin_api_v1.h` structure prefix.

- Project: https://github.com/charlesvestal/schwung
- Copyright: Schwung contributors
- License: MIT

## s3g-dsp code and methods

s3g Thru adapts code and methods from [s3g-dsp](https://github.com/s3g/s3g-dsp).

Copyright (c) 2026, Shawn Greenlee. BSD-3-Clause; the complete license is
reproduced in `LICENSE`.

The adaptations include:

- **Sample engines:** Thru's native sample engine in
  `include/sample_motion_app.h` develops the s3g-dsp Sample family's code and
  methods. It is maintained as part of Thru.
- **Stereo effects:** the Fracture, Shred, buffer-processing, drive, math and
  realtime kernels in `include/s3g_fx/`. Layers Pitch/Detune in
  `include/thru_layers_pitch_rotary.h` adapts the overlapping sample-reader
  method from s3g-dsp's `dsp/s3g_macro_pitch.h`.
- **Percussion and resonator models:** the synthesis and shared utility
  headers in `include/s3g_drum/`, including Concert Bass and the retained
  Membrane Kick, Modal and Medium renderers for earlier saved recipes.
- **Lowform:** Foundation, Harmonic Body and Texture construction from
  `dsp/s3g_processor_lowform.h`, adapted in `include/thru_lowform_voice.h`
  for Thru's voice management and output processing.

The initial stereo-effects import used s3g-dsp commit
`ed75ef2646c574fe8f9f3f66628b0c4c290ff562`. The adapted kernels use Thru's stereo
routing, bounded processing and prepared buffers. Shared math and realtime
helpers are reused across the effect and percussion cores.

## Dattorro reverb method

The Plate algorithm in `include/thru_reverb.h` implements the network topology
and delay-time constants described in Jon Dattorro, “Effect Design, Part 1:
Reverberator and Other Filters”, JAES 45(9), 1997. The C++ implementation is
original to Thru and uses this repository's BSD-3-Clause license.

Method source: https://www.convexoptimization.com/TOOLS/EffectDesignPart1.pdf

## miniz ZIP archive library

`include/vendor/miniz` contains the upstream miniz 3.1.2 amalgamation, used
for portable `.thru` project archives.

- Source: https://github.com/richgel999/miniz/releases/tag/3.1.2
- Source archive SHA-256: `f0446d863f9c19926ad9483c523fdc42e42b8d4a6a431d27e09d49c79a140d9a`

Copyright 2013-2014 RAD Game Tools and Valve Software
Copyright 2010-2014 Rich Geldreich and Tenacious Software LLC

All Rights Reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.

## s3g-mc offline sample rendering

The Pluck, Subharmonic, Hybrid, RSYN Trace and shared Events implementations adapt
the Karplus Field, Subharmonic Bank, Fata Morgana Resynth, Partial Trace Resynth,
Modal Terrain and Mass Partial Field processes in s3g-mc. This includes retained
renderers for earlier saved recipes. They are bounded stereo C++ implementations
integrated with Thru's renderer; Python, NumPy,
REAPER and the original multichannel host scripts are not required on Move.
Pluck uses Thru's imported fractional allpass delay; Subharmonic uses
an editable sine bank of harmonic multipliers and undertone dividers. RSYN retains its stereo-linked
analysis for the original linked mode. Hybrid sources are embedded in WAVs.

Source: https://github.com/s3g/s3g-mc, Scripts/s3g-mc/s3g_numpy_render.py
SHA-256: `b3f381e2ef23a9abd7e15ef08db17bce46cbc6b5090b0beaccf1fcaac8efbb1f`

Original s3g-mc license:

Zero-Clause BSD
===============

Permission to use, copy, modify, and/or distribute this software for
any purpose with or without fee is hereby granted.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL
WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES
OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE
FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY
DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN
AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT
OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

## IBM Plex Mono

The browser composer bundles the unmodified IBM Plex Mono Regular font.
Copyright © 2017 IBM Corp., Reserved Font Name “Plex”. Licensed under the
SIL Open Font License 1.1; the complete license is installed alongside the font
in `assets/composer/fonts/OFL.txt`.

## FluCoMa offline sample analysis

The sample builders use FluCoMa Core's MelBands, DCT and SpectralShape algorithms
and supporting tensor headers, revision `2770434b8e93acfa4fc798367ba67184fd8146c8`.
Copyright University of Huddersfield. BSD-3-Clause.

- Source: https://github.com/flucoma/flucoma-core
- Vendored source and license: `third_party/flucoma-core/`
- Binary distribution license: `assets/licenses/flucoma-BSD-3-Clause.txt`

`FluidMemory.hpp` has a Thru adapter using ordinary C++ allocation for offline
workers. The algorithms retain their upstream implementation and notices.
Thru supplies the segmentation policy, corpus matching, rendering and marker
writing. No FluCoMa host, Max package or external runtime is required.

## Eigen

FluCoMa's analysis uses Eigen 3.4.0 headers. Eigen is primarily licensed under
MPL-2.0, with identified permissively licensed portions. This build defines
`EIGEN_MPL2_ONLY`, excluding LGPL-covered components from the executable.

- Source: https://gitlab.com/libeigen/eigen/-/tree/3.4.0
- Complete corresponding included headers and license files: `third_party/eigen/`
  in the s3g Thru source repository, https://github.com/s3g/s3g-thru
- Binary distribution license texts: `assets/licenses/eigen-COPYING.*.txt`

The Eigen headers are unmodified. Their copyright and license notices remain
in place. MPL-covered source files remain under MPL-2.0; this does not change
the license of Thru's separate source files.

## Timing Warp methods

Timing Warps implements normalized exponential ramps, regional blending and Euclidean pulse-count timing maps described in *Functional Iterative Sequence Warping: An Open Framework for Exploring Warped Ramps, Exponential and Euclidean Rhythms, and Multi-Part Swing*, Morgan Jenks and Jeffrey M. Morris, ICMC 2025. Thru uses an independent C++ and JavaScript implementation with monotonic timing bounds. The authors’ Max/JavaScript and Python implementations are not included. Reference: https://github.com/morganjenks/IterativeFunctionalSwing .
