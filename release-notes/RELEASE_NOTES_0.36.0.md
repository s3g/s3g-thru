# s3g Thru 0.36.0

- **Sequence Schwung instruments.** Choose **Engine → ALG → MIDI OUT** on any Sequence lane and match **CHAN** to the receiving slot. Each clip remembers all four lane assignments. Other lanes can play Thru engines in the same sequence.
  - Trig pitch, velocity, duration, Burst and timing edits drive the receiving instrument. **TX** shows which steps sent the last two notes. Hold a step while stopped to audition it.
  - With **Performance → Timing → SYNC** set to **INT**, **CLK** sends MIDI Clock at 24 pulses per quarter note plus Start and Stop. Switch CLK off to send notes alone.
- **Edit a Schwung slot during playback.** With Schwung shortcuts set to **Both**, hold **Shift**, touch **Volume** and tap **Back** to suspend Thru. Use **Shift + Volume touch + the slot’s track button** to edit its sound. Release Volume, then hold **Shift + Step 13** for about half a second to return at the current sequence position.
- **Polyphonic MIDI input.** Fast releases and retriggers of the same pitch retain their order, including when they arrive together over USB. Single mode has all eight voices available to Part A.
- **External LFO control.** The MIDI destination range includes BORE engine parameters.
- **Move display.** Sequence TRIG and BURST align their graphics and encoder rows. Parameter values fit their columns alongside lock and automation indicators. Page counters, list rows and save messages use consistent positions.

**Project compatibility.** Existing projects open in 0.36.0. To keep a copy you can reopen in 0.35.2, export a `.thru` backup before upgrading. Projects saved in 0.36.0 use clip format 80 to store MIDI routing.
