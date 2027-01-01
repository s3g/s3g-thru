# s3g THRU

s3g THRU is a stereo sample and synthesis instrument for
[Ableton Move](https://www.ableton.com/move/). It runs as a
[Schwung](https://github.com/charlesvestal/schwung) takeover module, with four lanes, 23 playback and synthesis engines, eight
polyphonic voices, and performance-data looping. Single uses one four-lane stack; Split and Shared Dual offer
two independent instruments; Quad offers four instruments with one lane each.
Bank pairs a four-lane instrument with sixteen saved stereo sample pads.
Layers pairs one note keyboard with four independent parallel stereo effects.
Sequence provides four polymetric lanes with Normal, Euclidean and Onset patterns.
Material plays related slices across the full pad grid, with independent lane
engines, levels, and pan.

Read the illustrated [s3g THRU manual](https://s3g.github.io/s3g-thru/) for the
complete control map, recording workflow, playback-engine reference, effects,
performance loops, and shortcuts.

## Install with Schwung

Install [Schwung](https://github.com/charlesvestal/schwung) 1.7.3 or newer on
Move. Open [Schwung Manager → Modules](http://move.local:7700/modules) on
the same network and find **s3g THRU** in the catalog. Choose **Install** the
first time or **Update** under Installed when a new version is available.

For a manual install, expand **Install Custom Module** on the Modules page.

- **Install from File** — [download the module tarball](https://s3g.github.io/s3g-thru/downloads.html#module)
  and select `s3g-thru-module.tar.gz` without extracting it.
- **Install from GitHub** — enter `https://github.com/s3g/s3g-thru` under
  **From GitHub URL**. Manager reads [release.json](release.json) to find the package.

Restart Move if prompted. Open Overtake on Move and select **s3g THRU**.
See [Downloads](https://s3g.github.io/s3g-thru/downloads.html) for the current
release, checksums and older versions.

For on-device help, leave takeover, hold **Shift**, touch the volume knob and
press **Step 2** for Global Settings. **Shift + main encoder click** opens its
section picker: choose **System → Help → Modules → s3g THRU**. Inside THRU,
**Shift + Menu** opens the diagnostic reports and shortcut reminder.

Version 0.36.0 lets each Sequence lane play a Schwung instrument slot. Suspend
THRU to edit the receiving instrument while the sequence keeps playing, then
resume at the current step. See the [release notes](release-notes/RELEASE_NOTES_0.36.0.md).
Use the manual's [Projects guide](https://s3g.github.io/s3g-thru/projects.html)
for backup and restore.

Controller examples are in [controllers/](controllers/). The readable
[E16 Remote](controllers/oxi-e16/) and native
[E16 + Monolit relative-CC scene](controllers/oxi-e16-monolit/) are separate
options. See the [MIDI guide](docs/midi.html) for setup and the full address map.

## Build from source

Requirements are Node.js 18 or newer, Lua 5.3 or newer and a native C++17
compiler for tests, and an
AArch64 Linux C++ cross-compiler for the Move package.

On macOS:

```sh
brew tap messense/macos-cross-toolchains
brew install aarch64-unknown-linux-gnu lua
npm test
npm run build
```

On Linux, use an AArch64 toolchain with a glibc 2.34-or-earlier sysroot.
Release CI uses a pinned toolchain with a verified checksum, documented in
[the release workflow](.github/workflows/release.yml). A current distribution’s
default cross-compiler may target a newer glibc and will be rejected by the
Move ABI check.

The installable is written to `dist/s3g-thru-module.tar.gz`. Run
`npm run docs:serve` to preview the manual locally and `npm run release:check`
before creating a version tag.

## AI assistance

s3g THRU is developed with AI assistance for code and documentation. Instrument
design draws largely on s3g’s prior work in environments such as Max/MSP. s3g
directs design, hardware testing, and release decisions, conducts code review,
and edits documentation.

AI-assisted content may contain errors and bugs. Please keep this in mind for
your intended use. Functionality may change in new releases.

## License

The software is provided **“as is,” without express or implied warranties**,
under the BSD 3-Clause [LICENSE](LICENSE). See the license for the full warranty
disclaimer and limitation of liability, and
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party notices.
