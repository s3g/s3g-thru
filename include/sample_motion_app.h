#pragma once
#include "thru_material.h"
#include "thru_timing_warp.h"

#include "thru_source_motion.h"

#include "thru_stack_path.h"
#include "thru_waveset_map.h"
#include "thru_spectral.h"
#include "thru_formant.h"
#include "thru_stochastic.h"
#include "thru_pulsar.h"
#include "thru_table_voice.h"
#include "thru_scanned_voice.h"
#include "thru_fm_voice.h"
#include "thru_noise_voice.h"
#include "thru_reson_voice.h"
#include "thru_partials_voice.h"
#include "thru_lowform_voice.h"
#include "thru_bore_voice.h"
#include "thru_fm_starts.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace s3g_daisy {

/**
 * Fixed-memory Daisy adaptation of the s3g Sample instrument family.
 *
 * The desktop engine owns decoded vectors, MIDI voices, envelopes, and event
 * schedulers. This embedded version deliberately keeps each engine
 * allocation-free. It accepts storage from the platform so audio can live in
 * external SDRAM, then provides one bounded image with Motion, optionally
 * stretched Lanes, Grains, Weave long-grain, Cutups, and Wavesets renderers.
 * No renderer allocates or performs file I/O in the audio callback.
 */
class SampleMotionApp {
public:
    static constexpr std::size_t kChannels = 4u;
    static constexpr std::size_t kStackLanes = 4u;
    static constexpr std::size_t kLaneChannels = 2u;
    static constexpr std::size_t kNoLane = kStackLanes;
    static constexpr std::size_t kResampleInputOffset = kChannels;
    static constexpr std::size_t kRegionCount = 128u;
    static constexpr std::size_t kRegionBoundaryCount = kRegionCount + 1u;

    enum class PlaybackAlgorithm : std::uint8_t {
        motion,
        lanes,
        grains,
        cutups,
        sample,
        slices,
        glitch,
        longGrains,
        wavesets,
        prism, morph, texture, formant, stochastic, pulsar, table, scanned, fm, noise, reson, partials, lowform, bore,
    };

    static constexpr std::size_t kPlaybackAlgorithmCount = 23u;
    static constexpr bool supportsLiveMemory(PlaybackAlgorithm a) {
        return a == PlaybackAlgorithm::grains || a == PlaybackAlgorithm::longGrains
            || a == PlaybackAlgorithm::glitch || a == PlaybackAlgorithm::cutups
            || a == PlaybackAlgorithm::pulsar || a == PlaybackAlgorithm::texture;
    }
    static constexpr bool sourceFree(PlaybackAlgorithm a){return a==PlaybackAlgorithm::table||a==PlaybackAlgorithm::scanned||a==PlaybackAlgorithm::fm||a==PlaybackAlgorithm::noise||a==PlaybackAlgorithm::reson||a==PlaybackAlgorithm::partials||a==PlaybackAlgorithm::lowform||a==PlaybackAlgorithm::bore;}

    enum class SampleMode : std::uint8_t {
        forward,
        reverse,
        loop,
        pingPong,
    };

    static constexpr std::size_t kSampleModeCount = 4u;

    enum class RegionMode : std::uint8_t {
        equal,
        transients,
        file,
        edited,
        automatic,
    };

    static constexpr std::size_t kRegionModeCount = 5u;
    static constexpr std::size_t kSliceRegionModeCount = 5u;

    enum class MotionMode : std::uint8_t {
        forward,
        reverse,
        hover,
        roundTrip,
        movingLoop,
        mirror,
        zigzag,
        drunk,
    };

    static constexpr std::size_t kMotionModeCount = 8u;

    enum class MotionSound : std::uint8_t {
        continuous,
        packets,
        motor,
        bounce,
        freeze,
        iterate,
        pulser,
        doublets,
    };

    static constexpr std::size_t kMotionSoundCount = 8u;

    enum class MotionRateBasis : std::uint8_t {
        normal,
        hertz,
    };

    static constexpr std::size_t kMotionRateBasisCount = 2u;

    enum class SegmentTrigger : std::uint8_t {
        clock,
        packet,
        turn,
    };

    static constexpr std::size_t kSegmentTriggerCount = 3u;

    enum class SegmentOverlap : std::uint8_t {
        cut,
        layer,
    };

    static constexpr std::size_t kSegmentOverlapCount = 2u;

    enum class LanesMode : std::uint8_t {
        forward,
        reverse,
        pingPong,
    };

    static constexpr std::size_t kLanesModeCount = 3u;

    enum class GrainMode : std::uint8_t {
        scan,
        freeze,
        cloud,
        slice,
    };

    static constexpr std::size_t kGrainModeCount = 4u;

    enum class GrainWindow : std::uint8_t {
        parzen,
        sine,
        hann,
        triangle,
        gaussian,
        bell,
    };

    static constexpr std::size_t kGrainWindowCount = 6u;

    enum class LongGrainShape : std::uint8_t {
        bell,
        hann,
        triangle,
        plateau,
    };

    static constexpr std::size_t kLongGrainShapeCount = 4u;

    enum class CutupsMode : std::uint8_t {
        forward,
        reverse,
        palindrome,
        random,
        walk,
        randomCycle,
    };

    static constexpr std::size_t kCutupsModeCount = 6u;

    enum class LanePath : std::uint8_t {
        down,
        up,
        triangle,
        sine,
        stepsDown,
        stepsUp,
        manual,
        random,
        custom,
    };

    static constexpr std::size_t kLanePathCount = 9u;

    enum class MotorShape : std::uint8_t {
        triangle,
        rounded,
        pulse,
        exponential,
        plateau,
    };

    static constexpr std::size_t kMotorShapeCount = 5u;

    enum class LaneBlendMode : std::uint8_t {
        crossfade,
        jump,
    };

    static constexpr std::size_t kLaneBlendModeCount = 2u;

    enum class LanePathShape : std::uint8_t {
        linear,
        smooth,
        exponential,
        plateau,
    };

    static constexpr std::size_t kLanePathShapeCount = 4u;

    enum class GrainTiming : std::uint8_t {
        regular,
        scatter,
    };

    static constexpr std::size_t kGrainTimingCount = 2u;

    enum class GrainBias : std::uint8_t {
        behind,
        around,
        ahead,
    };

    static constexpr std::size_t kGrainBiasCount = 3u;

    enum class GrainProcess : std::uint8_t {
        ordinary,
        stutter,
        shrink,
        doublets,
        sorter,
    };

    static constexpr std::size_t kGrainProcessCount = 5u;

    enum class GrainAdvance : std::uint8_t {
        scan,
        grain,
    };

    static constexpr std::size_t kGrainAdvanceCount = 2u;

    enum class CutClock : std::uint8_t {
        free,
        tempo,
    };

    static constexpr std::size_t kCutClockCount = 2u;

    enum class CutDivision : std::uint8_t {
        quarter,
        eighth,
        eighthTriplet,
        sixteenth,
        sixteenthTriplet,
        thirtySecond,
    };

    static constexpr std::size_t kCutDivisionCount = 6u;

    enum class CutLaneOrder : std::uint8_t {
        down,
        up,
        palindrome,
        random,
        pairs,
        outsideIn,
        centerOut,
    };

    static constexpr std::size_t kCutLaneOrderCount = 7u;

    enum class CutPolyPath : std::uint8_t {
        together,
        stagger,
        rotate,
        random,
    };

    static constexpr std::size_t kCutPolyPathCount = 4u;

    enum class CutLaneAdvance : std::uint8_t {
        hold, everyCut, twoCuts, threeCuts, fourCuts, eightCuts, sixteenCuts,
    };
    static constexpr std::size_t kCutLaneAdvanceCount = 7u;

    enum class GlitchMode : std::uint8_t {
        repeat,
        stutter,
        scatter,
        divide,
        override,
    };

    static constexpr std::size_t kGlitchModeCount = 5u;

    enum class WavesetAdvance : std::uint8_t {
        stretch,
        preserve,
        hold,
    };

    static constexpr std::size_t kWavesetAdvanceCount = 3u;

    enum class WavesetDirection : std::uint8_t {
        forward,
        reverse,
        pendulum,
        shuffle,
    };

    static constexpr std::size_t kWavesetDirectionCount = 4u;

    enum class WavesetProcess : std::uint8_t {
        repeat = 0u,
        omit = 1u,
        replace = 2u,
        envelope = 3u,
        multiply = 4u,
        // IDs 5 (Average) and 11 (Telescope) are retired. Keep the surviving
        // IDs stable in saved controls and recorded performance gestures.
        interpolate = 6u,
        fractal = 7u,
        harmonic = 8u,
        groupReverse = 9u,
        cycleReverse = 10u,
    };

    static constexpr std::size_t kWavesetProcessCount = 10u;
    static constexpr WavesetProcess kWavesetProcesses[kWavesetProcessCount] {
        WavesetProcess::repeat, WavesetProcess::omit,
        WavesetProcess::replace, WavesetProcess::envelope,
        WavesetProcess::multiply, WavesetProcess::interpolate,
        WavesetProcess::fractal, WavesetProcess::harmonic,
        WavesetProcess::groupReverse, WavesetProcess::cycleReverse,
    };

    static constexpr std::size_t wavesetProcessIndex(WavesetProcess process)
    {
        for (std::size_t index = 0u; index < kWavesetProcessCount; ++index) {
            if (kWavesetProcesses[index] == process) return index;
        }
        return 0u;
    }

    static constexpr WavesetProcess wavesetProcessAt(std::size_t index)
    {
        return index < kWavesetProcessCount
            ? kWavesetProcesses[index] : WavesetProcess::repeat;
    }

    static constexpr WavesetProcess sanitizeWavesetProcess(WavesetProcess process)
    {
        return wavesetProcessAt(wavesetProcessIndex(process));
    }

    enum class WavesetDetail : std::uint8_t {
        raw,
        hz8000,
        hz4000,
        hz1000,
        hz250,
    };

    static constexpr std::size_t kWavesetDetailCount = 5u;

    /** Snapshot used by compact hardware displays. Positions are normalized
     *  either to the complete source or to the currently measured group.
     *  A negative secondary position means that one cursor is sufficient. */
    struct WavesetDisplayState {
        bool active = false;
        bool orderPending = false;
        bool overlap = false;
        bool multipleSources = false;
        bool primaryReversed = false;
        std::size_t groupSize = 1u;
        std::size_t cycleOffset = 0u;
        std::size_t repeatIndex = 0u;
        std::size_t repeats = 1u;
        WavesetDirection direction = WavesetDirection::forward;
        WavesetDirection requestedDirection = WavesetDirection::forward;
        WavesetProcess process = WavesetProcess::repeat;
        float oscillatorPhase = 0.0f;
        float groupPosition = -1.0f;
        float secondaryGroupPosition = -1.0f;
        float sourcePosition = -1.0f;
        float secondarySourcePosition = -1.0f;
    };

    struct EventRegionView {
        const float* points = nullptr;
        std::size_t count = 0;
        bool absolute = false;
    };

    struct Controls {
        std::array<EventRegionView, kStackLanes> eventRegions {};
        s3g_thru_source::Config sourceMotion{};
        s3g_thru_source::View liveSource{};
        bool travelReleased=false;
        s3g_thru_table::Program table;
        s3g_thru_scanned::Program scanned;
        s3g_thru_fm::Program fm;
        s3g_thru_noise::Program noise;
        s3g_thru_reson::Program reson;
        s3g_thru_lowform::Program lowform;
        s3g_thru_bore::Program bore;
        s3g_thru_bore::Gesture boreGesture=s3g_thru_bore::neutral;
        s3g_thru_partials::Program partials;
        float scannedPressure=0;
        int tableEditor=0; // Physical patch lane; transient editor identity.
        float tableNoteHz=261.625565f;
        std::uint32_t tableNoteSeed=1;
        bool resonNoteReleased=false; // Ephemeral per-voice lifetime, never a stored parameter.
        float locus = 0.5f;
        float noteStartOffset = 0.0f; // Cached per-note phase; never a live reader jump.
        float field = 1.0f;
        bool sampleWindowModulation = false; // Ephemeral live window; never a stored parameter.
        float speed = 1.0f;
        float mix = 1.0f;
        float join = 1.0f;
        // Shared note-amplitude envelope. This lives with the controls so
        // performance clips can snapshot and automate it like other shared
        // playback parameters; the sample engines do not apply it directly.
        float ampAttackMs = 3.0f;
        float ampDecayMs = 0.0f;
        float ampSustain = 1.0f;
        float ampReleaseMs = 25.0f;
        PlaybackAlgorithm algorithm = PlaybackAlgorithm::motion;
        MotionMode motion = MotionMode::forward;
        MotionSound motionSound = MotionSound::continuous;
        float motionSoundRateHz = 4.0f;
        MotionRateBasis motionRateBasis = MotionRateBasis::normal;
        float motionPathRate = 1.0f;
        float motionStep = 0.05f;
        float motionSeed = 1.0f;
        float motionTravel = 1.0f;
        float motionJitter = 0.0f;
        float packetDuty = 0.65f;
        float motorRateHz = 1.0f;
        float motorSymmetry = 0.5f;
        MotorShape motorShape = MotorShape::rounded;
        SegmentTrigger segmentTrigger = SegmentTrigger::clock;
        SegmentOverlap segmentOverlap = SegmentOverlap::cut;
        float segmentLayerLimit = 2.0f;
        float segmentRateHz = 4.0f;
        float segmentRepeats = 2.0f;
        float segmentStep = 0.05f;
        float segmentPitchScatter = 0.0f;
        float segmentLevelVariation = 0.15f;
        float segmentIntervalCurve = 0.0f;
        LanesMode lanes = LanesMode::forward;
        GrainMode grains = GrainMode::scan;
        CutupsMode cutups = CutupsMode::forward;
        LanePath lanePath = LanePath::triangle;
        float laneCycles = 1.0f;
        float manualLane = 0.0f;
        float lanePhaseOffset = 0.0f;
        float stackFirstLane = 0.0f, stackLastLane = 3.0f;
        bool laneScanPaused = false;
        bool lanePhaseOverride = false;
        float lanePhaseOverrideValue = 0.0f;
        LaneBlendMode laneBlend = LaneBlendMode::crossfade;
        LanePathShape lanePathShape = LanePathShape::linear;
        float lanePathOffset = 0.0f;
        float lanePathSkew = 0.5f;
        float lanePathCurve = 0.0f;
        s3g_daisy::ThruStackPath stackPath {};
        float laneSlewMs = 20.0f;
        float laneGains[kStackLanes] { 1.0f, 1.0f, 1.0f, 1.0f };
        bool lanesStretch = true;
        float lanesStretchRatio = 1.0f;
        float grainSizeMs = 90.0f;
        float grainDensityHz = 24.0f;
        float grainVoiceLimit = 8.0f;
        float grainPitch = 1.0f;
        // Per-voice keyboard ratio, independent of the SPEED control range.
        float notePitch = 1.0f;
        GrainWindow grainWindow = GrainWindow::bell;
        float grainStereoSpread = 0.0f;
        float grainSpray = 0.0f;
        GrainBias grainBias = GrainBias::around;
        float grainPitchSpray = 0.0f;
        float grainReverseChance = 0.0f;
        float grainSizeVariation = 0.0f;
        float grainLevelVariation = 0.0f;
        GrainTiming grainTiming = GrainTiming::regular;
        float grainTimingScatter = 0.0f;
        float grainEnvelopeSkew = 0.0f;
        GrainProcess grainProcess = GrainProcess::ordinary;
        float grainProcessAmount = 0.5f;
        float grainRegionCount = 16.0f;
        GrainAdvance grainAdvance = GrainAdvance::scan;
        GrainMode longGrainMode = GrainMode::scan;
        float longGrainLengthMs = 2000.0f;
        float longGrainLayers = 2.0f;
        float longGrainPitch = 1.0f;
        LongGrainShape longGrainShape = LongGrainShape::plateau;
        float longGrainEdgeMs = 120.0f;
        float longGrainSpread = 0.5f;
        float longGrainReverseChance = 0.0f;
        float longGrainSpray = 0.0f;
        GrainBias longGrainBias = GrainBias::around;
        float longGrainDurationVariation = 0.0f;
        float longGrainPitchSpray = 0.0f;
        float longGrainLevelVariation = 0.0f;
        float longGrainPhaseSpread = 0.0f;
        GrainAdvance longGrainAdvance = GrainAdvance::scan;
        float prismMode=0,prismBlurMs=80,prismDecayMs=2000,prismPitch=0,prismTilt=0,prismSmear=0;
        float formantPitch=0, formantShift=0, formantSmoothingMs=30;
        float formantTune=0, formantFreeze=0, formantKeytrack=0, formantRough=0, formantSub=0;
        float formantFreezePosition=.5f;
        // Per-note absolute frequency, supplied by the native keyboard/MIDI
        // mapping. Program/state storage holds the musical controls above.
        float formantNoteHz=261.625565f;
        float stochasticSize=2,stochasticAmplitude=.65f,stochasticTiming=.7f,stochasticEvolution=100;
        float stochasticMemory=.8f,stochasticPull=.1f,stochasticLaw=2,stochasticDrift=0;
        float stochasticSourceHold=0,stochasticHoldPosition=.5f;
        // Internal note stream; zero retains fresh, serial-based live variation.
        std::uint32_t pulsarSeed=0;
        float pulsarRate=261.625565f,pulsarForm=500,pulsarSize=4,pulsarWindow=0,pulsarSkew=.5f,pulsarOmit=0,pulsarBurst=0,pulsarJitter=0;
        float pulsarSourceHold=0,pulsarHoldPosition=.5f;
        float pulsarEmitModRate=.13f,pulsarEmitModDepth=0,pulsarFormModRate=1.7f,pulsarFormModDepth=0;
        float pulsarSpray=0,pulsarFormVariation=0,pulsarReverse=0,pulsarKeytrack=0;
        float stochasticCapture=.65f, stochasticListenTarget=0; // Target is transient, not a program value.
        float morphMode=0;
        float morphAmplitude=.5f,morphFrequency=.5f,morphOffset=0,morphBlurMs=40,morphPitch=0;
        float textureMode=0,textureRate=4,textureLengthMs=250,textureScatter=.2f,textureRange=7,textureGroup=4,textureSpread=.5f,textureSeed=1;
        RegionMode textureRegionMode = RegionMode::transients;
        float textureRegionCount = 16;
        std::uint16_t textureScaleMask=4095;
        CutClock cutClock = CutClock::tempo;
        CutDivision cutDivision = CutDivision::sixteenth;
        float cutRateHz = 8.0f;
        float cutTempoBpm = 120.0f;
        float cutSwing = 0.5f;
        const s3g_thru_warp::Map* timingWarp = nullptr;
        double timingWarpBeats = 0;
        float cutTimeVariation = 0.0f;
        float cutGate = 1.0f;
        float cutJoinMs = 10.0f;
        float cutRegionCount = 16.0f;
        float cutRepeats = 1.0f;
        float cutReverseChance = 0.0f;
        float cutPitchVariation = 0.0f;
        float cutLevelVariation = 0.0f;
        CutLaneOrder cutLaneOrder = CutLaneOrder::down;
        CutPolyPath cutPolyPath = CutPolyPath::together;
        CutLaneAdvance cutLaneAdvance = CutLaneAdvance::everyCut;
        float cutPitch = 1.0f;
        float cutVoiceIndex = 0.0f;
        RegionMode cutRegionMode = RegionMode::equal;
        SampleMode sampleMode = SampleMode::forward;
        RegionMode sampleRegionMode = RegionMode::transients;
        float sampleRegionCount = 16.0f;
        float sampleLane = 0.0f;
        float sampleSlice = 0.0f;
        s3g_thru_material::SourceView materialSource{};
        bool sampleRegionOverride = false, sampleRegionAbsolute = false;
        bool sampleEditCrossfade = false;
        float sampleRegionLow = 0, sampleRegionHigh = 1, sampleRegionLead = 0;
        GlitchMode glitchMode = GlitchMode::override;
        CutClock glitchClock = CutClock::tempo;
        CutDivision glitchDivision = CutDivision::sixteenth;
        float glitchRateHz = 8.0f;
        float glitchSliceMs = 32.0f;
        float glitchRepeats = 4.0f;
        float glitchChance = 1.0f;
        float glitchMix = 1.0f;
        float glitchSteps = 11.0f;
        float glitchPulses = 5.0f;
        float glitchRotate = 0.0f;
        float glitchJumpMs = 120.0f;
        float glitchPitch = 7.0f;
        float glitchReverseChance = 0.25f;
        float glitchDecay = 0.9f;
        float glitchSeed = 1.0f;
        bool glitchBufferLocked = false;
        float wavesetGroup = 8.0f;
        float wavesetRepeats = 2.0f;
        float wavesetStride = 1.0f;
        WavesetAdvance wavesetAdvance = WavesetAdvance::stretch;
        WavesetDirection wavesetDirection = WavesetDirection::forward;
        WavesetProcess wavesetProcess = WavesetProcess::repeat;
        float wavesetProcessAmount = 0.0f;
        WavesetDetail wavesetDetail = WavesetDetail::raw;
        float effectTone = 0.0f;
        float effectDrive = 0.0f;
        float effectBits = 0.0f;
        float effectRate = 1.0f;
        float effectDelayMs = 250.0f;
        float effectFeedback = 0.35f;
        float effectWidth = 1.0f;
        float effectMix = 0.0f;
        // Post-delay stereo field and rotary-speaker controls. Cross-pan uses
        // -1 for the original image, 0 for a mono sum, and +1 for swapped L/R.
        // Unsaved Capture controls leave the autonomous scan clock running.
        float performanceLaneFixed = -1.0f;
        float performanceLanePosition = 0.0f;
        float performanceLaneAmount = 0.0f;
        float effectCrossPan = -1.0f;
        float effectRotaryRateHz = 0.8f;
        float effectRotaryDepth = 0.7f;
        float effectRotaryMix = 0.0f;
        float effectRotaryRampMs = 350.0f;
        float effectRotaryBalance = 0.0f;
        float effectRotaryCrossoverHz = 800.0f;
        float effectRotarySpread = 1.0f;
        // Shared post-engine tape stage. Format runs from two-inch mastering
        // tape (0) through compact-cassette-width tape (4). The legacy
        // detailed wow/flutter values remain serialized for compatibility;
        // the Move surface uses the four musical condition/mechanics macros.
        int effectTapeFormat = 0;
        float effectTapeDrive = 0.10f;
        float effectTapeWowRateHz = 0.18f;
        float effectTapeWowDepth = 0.04f;
        float effectTapeFlutterRateHz = 7.0f;
        float effectTapeFlutterDepth = 0.03f;
        float effectTapeHissDb = -72.0f;
        float effectTapeMix = 0.0f;
        float effectTapeAge = 0.0f;
        float effectTapeCrinkle = 0.0f;
        float effectTapeMechanics = 0.05f;
        float effectTapeInertia = 0.0f;
        // Shared post-engine reverb and one atomic serial-routing permutation.
        int effectReverbAlgorithm = 0;
        float effectReverbDecay = 2.5f;
        float effectReverbPre = 0.0f;
        float effectReverbDamp = 8000.0f;
        float effectReverbDiff = 0.7f;
        float effectReverbMod = 0.1f;
        float effectReverbWidth = 1.0f;
        float effectReverbMix = 0.0f;
        int effectOrder = 0;
        float splitBlend = 0.5f, splitLevelA = 1.0f, splitLevelB = 1.0f;
        float splitDelayA = 0.0f, splitDelayB = 0.0f;
        float splitReverbA = 0.0f, splitReverbB = 0.0f;
        int splitCurve = 1;
        float splitLevelC = 1.0f, splitLevelD = 1.0f;
        float splitDelayC = 0.0f, splitDelayD = 0.0f;
        float splitReverbC = 0.0f, splitReverbD = 0.0f;
        // Shared dual-mode priority ducking. Negative priority makes A the
        // key and ducks B; positive priority makes B the key and ducks A.
        // Its magnitude is the maximum gain reduction in decibels.
        float splitPriority = 0.0f;
        float splitDuckThresholdDb = -24.0f;
        float splitDuckAttackMs = 12.0f;
        float splitDuckHoldMs = 40.0f;
        float splitDuckReleaseMs = 220.0f;
        float splitDuckHpfHz = 100.0f;
        float splitDuckKneeDb = 6.0f;
        int splitDuckRoute = 1; // 0 dry only, 1 dry and sends.
        float recordInputGain = 1.0f;
    };

    bool prepare(float outputSampleRate,
                 float* channel0,
                 float* channel1,
                 float* channel2,
                 float* channel3,
                 std::size_t capacityFrames)
    {
        if (!(outputSampleRate > 0.0f) || !channel0 || !channel1 || !channel2
            || !channel3 || capacityFrames == 0u) {
            prepared_ = false;
            return false;
        }

        storage_[0] = channel0;
        storage_[1] = channel1;
        storage_[2] = channel2;
        storage_[3] = channel3;
        capacityFrames_ = capacityFrames;
        laneCapacityFrames_ = capacityFrames_ / kLaneChannels;
        (void)s3g_daisy::ThruSpectralPlan::get();
        tableInstrument_.prepare();
        scannedInstrument_.prepare();fmInstrument_.prepare();noiseInstrument_.prepare();partialsInstrument_.prepare();resonInstrument_.prepare();lowformInstrument_.prepare();
        outputSampleRate_ = outputSampleRate;
        windowFadeFrames_ = std::max<std::size_t>(
            32u, static_cast<std::size_t>(outputSampleRate_ * 0.030f));
        retriggerFadeFrames_ = std::max<std::size_t>(
            16u, static_cast<std::size_t>(outputSampleRate_ * 0.003f));
        retriggerTransitionFrames_ = std::max<std::size_t>(
            32u, static_cast<std::size_t>(outputSampleRate_ * 0.005f));
        safetyFadeFrames_ = std::max<std::size_t>(
            16u, static_cast<std::size_t>(outputSampleRate_ * 0.003f));
        readerTransitionFrames_ = std::max<std::size_t>(
            32u, static_cast<std::size_t>(outputSampleRate_ * 0.005f));
        algorithmFadeFrames_ = std::max<std::size_t>(
            32u, static_cast<std::size_t>(outputSampleRate_ * 0.010f));
        recordTransitionFrames_ = std::max<std::size_t>(
            32u, static_cast<std::size_t>(outputSampleRate_ * 0.005f));
        speedSlew_ = 1.0f
            - std::exp(-1.0f / std::max(1.0f, outputSampleRate_ * 0.020f));
        joinSlew_ = 1.0f
            - std::exp(-1.0f / std::max(1.0f, outputSampleRate_ * 0.010f));
        motionControlSlew_ = 1.0f
            - std::exp(-1.0f / std::max(1.0f, outputSampleRate_ * 0.020f));
        stretchRatioSlew_ = motionControlSlew_;
        laneSlew_ = 1.0f
            - std::exp(-1.0f / std::max(1.0f, outputSampleRate_ * 0.020f));
        eventWindowSlew_ = 1.0f
            - std::exp(-1.0f / std::max(1.0f, outputSampleRate_ * 0.040f));
        motionEnvelopeSlew_ = 1.0f
            - std::exp(-1.0f / std::max(1.0f, outputSampleRate_ * 0.002f));
        controlGainSlew_ = 1.0f
            - std::exp(-1.0f / std::max(1.0f, outputSampleRate_ * 0.003f));
        // Continuous Wavesets controls preserve the running reader. Structural
        // edits use a bounded, cycle-aware constant-amplitude overlap instead.
        wavesetControlSlew_ = 1.0f
            - std::exp(-1.0f / std::max(1.0f, outputSampleRate_ * 0.020f));
        wavesetOverlapFrames_ = std::max<std::size_t>(
            32u, static_cast<std::size_t>(outputSampleRate_ * 0.015f));
        wavesetMaximumOverlapFrames_ = std::max(wavesetOverlapFrames_,
            static_cast<std::size_t>(outputSampleRate_ * 0.030f));
        // Real endpoint discontinuities receive a bounded residual correction.
        // Its duration never collapses to a two-sample impulse at high pitch.
        wavesetMinimumOverlapFrames_ = std::max<std::size_t>(
            16u, static_cast<std::size_t>(outputSampleRate_ * 0.00075f));
        recordMeterRelease_ = std::exp(
            -1.0f / std::max(1.0f, outputSampleRate_ * 0.250f));
        recordLimiterRelease_ = 1.0f - std::exp(
            -1.0f / std::max(1.0f, outputSampleRate_ * 0.080f));
        prepareGrainWindowTables();
        clear();
        prepared_ = true;
        return true;
    }

    /**
     * Rebind an already-prepared engine to another same-format sample bank.
     * This is intended for an audio-boundary double-buffer swap: window tables
     * and coefficients remain prepared, while reader/record state is reset.
     */
    bool rebindStorage(float* channel0,
                       float* channel1,
                       float* channel2,
                       float* channel3,
                       std::size_t capacityFrames)
    {
        if (!prepared_ || !channel0 || !channel1 || !channel2 || !channel3
            || capacityFrames == 0u) return false;
        storage_[0] = channel0;
        storage_[1] = channel1;
        storage_[2] = channel2;
        storage_[3] = channel3;
        capacityFrames_ = capacityFrames;
        laneCapacityFrames_ = capacityFrames_ / kLaneChannels;
        clear();
        prepared_ = true;
        return true;
    }

    void clear()
    {
        for (auto& bank : wavesetBanks_) bank = nullptr;
        sourceFrames_ = 0u;
        sourceChannels_ = 0u;
        sourceSampleRate_ = outputSampleRate_;
        recordFrames_ = 0u;
        recordChannels_ = 0u;
        recordingLane_ = kNoLane;
        lastRecordedLane_ = kNoLane;
        recordPeak_ = 0.0f;
        recordMeterPeak_ = 0.0f;
        lastRecordedPeak_ = 0.0f;
        recordLimiterGain_ = 1.0f;
        recordLimited_ = false;
        lastRecordLimited_ = false;
        recordInputOffset_ = 0u;
        recordWriteActive_ = false;
        recordTransitionRemaining_ = 0u;
        laneTransition_ = LaneTransition::none;
        transitionLane_ = kNoLane;
        transitionFrames_ = 0u;
        transitionSampleRate_ = outputSampleRate_;
        stackMode_ = false;
        referenceLane_ = 0u;
        lanePosition_ = 0.0f;
        performanceEventAmount_=performanceEventTarget_=0;
        lanePhase_ = 0.0f;
        lanePhaseIncrement_ = 0.0f;
        laneFrozenPhase_ = 0.0f;
        laneScanPaused_ = false;
        laneWeightsInitialized_ = false;
        lastLaneSlewMs_ = -1.0f;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            laneFrames_[lane] = 0u;
            laneSampleRates_[lane] = outputSampleRate_;
            lanePositionScales_[lane] = 0.0;
            laneWeights_[lane] = 0.0f;
            laneWeightTargets_[lane] = 0.0f;
            activeControlsLaneGains_[lane] = 1.0f;
            targetControlsLaneGains_[lane] = 1.0f;
            laneRegionCounts_[lane] = 0u;
            laneRegionBoundaries_[lane][0u] = 0.0f;
            laneRegionBoundaries_[lane][1u] = 1.0f;
        }
        phase_ = 0.0;
        speed_ = 1.0f;
        join_ = 1.0f;
        joinInitialized_ = false;
        stretchRatio_ = 1.0f;
        stretchRatioTarget_ = 1.0f;
        stretchRatioInitialized_ = false;
        displayPosition_ = 0.0;
        fieldLow_ = 0.0;
        fieldHigh_ = 0.0;
        currentWindow_ = {};
        fromWindow_ = {};
        toWindow_ = {};
        currentMode_ = MotionMode::forward;
        fromMode_ = MotionMode::forward;
        toMode_ = MotionMode::forward;
        requestedMode_ = MotionMode::forward;
        currentMotionSound_ = MotionSound::continuous;
        pendingMotionSound_ = MotionSound::continuous;
        motionSoundTransitionRemaining_ = 0u;
        sampleConfigInitialized_ = false;
        sampleConfigPending_ = false;
        sampleTransitionRemaining_ = 0u;
        currentAlgorithm_ = PlaybackAlgorithm::motion;
        pendingAlgorithm_ = PlaybackAlgorithm::motion;
        requestedAlgorithm_ = PlaybackAlgorithm::motion;
        algorithmFadeRemaining_ = 0u;
        inaudibleNoteStart_ = false;
        windowFadeRemaining_ = 0u;
        retriggerFadeRemaining_ = 0u;
        retriggerTransitionRemaining_ = 0u;
        windowInitialized_ = false;
        eventWindowInitialized_ = false;
        movingCenterInitialized_ = false;
        lastControlLocus_ = -1.0f;
        motionInnerPhase_ = 0.0;
        motionOuterPhase_ = 0.5;
        motionEnvelope_ = 1.0f;
        resetEventReaders();
        playing_ = false;
        recording_ = false;
    }

    bool adoptSource(std::size_t frames,
                     std::size_t channels,
                     float sourceSampleRate)
    {
        if (!prepared_ || frames == 0u || frames > capacityFrames_
            || channels == 0u || channels > kChannels
            || !(sourceSampleRate > 0.0f)) {
            return false;
        }

        wavesetBanks_[0u] = nullptr;
        sourceFrames_ = frames;
        sourceChannels_ = channels;
        sourceSampleRate_ = sourceSampleRate;
        stackMode_ = false;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            laneFrames_[lane] = 0u;
        }
        recordFrames_ = 0u;
        recordChannels_ = 0u;
        resetReader();
        retriggerFadeRemaining_ = retriggerFadeFrames_;
        recording_ = false;
        recordWriteActive_ = false;
        recordTransitionRemaining_ = 0u;
        playing_ = true;
        return true;
    }

    /** Adopt one planar-stereo file into a four-file Sample Lanes stack. */
    bool adoptLane(std::size_t lane,
                   std::size_t frames,
                   float sourceSampleRate)
    {
        if (!prepared_ || lane >= kStackLanes || frames == 0u
            || frames > laneCapacityFrames_ || !(sourceSampleRate > 0.0f)) {
            return false;
        }

        if (!stackMode_) {
            for (std::size_t index = 0u; index < kStackLanes; ++index) {
                laneFrames_[index] = 0u;
                laneSampleRates_[index] = outputSampleRate_;
            }
            referenceLane_ = lane;
        }
        wavesetBanks_[lane] = nullptr;
        stackMode_ = true;
        laneFrames_[lane] = frames;
        laneSampleRates_[lane] = sourceSampleRate;
        if (referenceLane_ >= kStackLanes
            || laneFrames_[referenceLane_] == 0u) {
            referenceLane_ = lane;
        }
        sourceFrames_ = laneFrames_[referenceLane_];
        sourceChannels_ = kLaneChannels;
        sourceSampleRate_ = laneSampleRates_[referenceLane_];
        updateLanePositionScales();
        recordFrames_ = 0u;
        recordChannels_ = 0u;
        resetReader();
        retriggerFadeRemaining_ = retriggerFadeFrames_;
        recording_ = false;
        recordWriteActive_ = false;
        recordTransitionRemaining_ = 0u;
        playing_ = true;
        return true;
    }

    /** Record a Patch stereo input pair or the stereo output into a stack lane. */
    bool beginLaneRecording(std::size_t lane, std::size_t inputOffset)
    {
        if (!prepared_ || recording_ || lane >= kStackLanes
            || recordTransitionRemaining_ != 0u
            || laneTransition_ != LaneTransition::none
            || (inputOffset != 0u && inputOffset != 2u
                && inputOffset != kResampleInputOffset)) {
            return false;
        }

        const bool canContinuePlayback
            = stackMode_ && loadedLaneCount() != 0u;
        if (!stackMode_) {
            for (std::size_t index = 0u; index < kStackLanes; ++index) {
                laneFrames_[index] = 0u;
                laneSampleRates_[index] = outputSampleRate_;
            }
            referenceLane_ = lane;
            sourceFrames_ = 0u;
            playing_ = false;
        }
        stackMode_ = true;
        sourceChannels_ = kLaneChannels;
        recordFrames_ = 0u;
        recordChannels_ = kLaneChannels;
        recordingLane_ = lane;
        lastRecordedLane_ = kNoLane;
        recordPeak_ = 0.0f;
        recordMeterPeak_ = 0.0f;
        recordLimiterGain_ = 1.0f;
        recordLimited_ = false;
        recordInputOffset_ = inputOffset;
        recording_ = true;
        recordWriteActive_ = false;
        if (canContinuePlayback) {
            // Keep the transition delay even when this engine is acting only
            // as the record-bank coordinator. Shared playback voices use the
            // same midpoint before the destination lane is overwritten.
            recordTransitionRemaining_ = recordTransitionFrames_ * 2u;
        } else {
            recordTransitionRemaining_ = 0u;
            activateLaneRecording();
        }
        return true;
    }

    /** Fade a loaded lane out of the active stack without erasing its memory. */
    bool beginLaneRemoval(std::size_t lane)
    {
        if (!prepared_ || recording_ || lane >= kStackLanes
            || laneFrames_[lane] == 0u || recordTransitionRemaining_ != 0u
            || laneTransition_ != LaneTransition::none) {
            return false;
        }
        laneTransition_ = LaneTransition::remove;
        transitionLane_ = lane;
        recordTransitionRemaining_ = recordTransitionFrames_ * 2u;
        return true;
    }

    /**
     * Fade a main-thread-loaded lane into the active stack. The destination
     * must already be absent so its SDRAM can be written safely.
     */
    bool beginLaneAdoption(std::size_t lane,
                           std::size_t frames,
                           float sourceSampleRate)
    {
        if (!prepared_ || recording_ || lane >= kStackLanes
            || laneFrames_[lane] != 0u || frames == 0u
            || frames > laneCapacityFrames_ || !(sourceSampleRate > 0.0f)
            || recordTransitionRemaining_ != 0u
            || laneTransition_ != LaneTransition::none) {
            return false;
        }
        laneTransition_ = LaneTransition::adopt;
        transitionLane_ = lane;
        transitionFrames_ = frames;
        transitionSampleRate_ = sourceSampleRate;
        recordTransitionRemaining_ = recordTransitionFrames_ * 2u;
        return true;
    }

    bool beginRecording(std::size_t channels)
    {
        if (!prepared_ || channels == 0u || channels > kChannels) {
            return false;
        }

        sourceFrames_ = 0u;
        sourceChannels_ = 0u;
        sourceSampleRate_ = outputSampleRate_;
        stackMode_ = false;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            laneFrames_[lane] = 0u;
        }
        recordFrames_ = 0u;
        recordChannels_ = channels;
        recordingLane_ = kNoLane;
        lastRecordedLane_ = kNoLane;
        recordInputOffset_ = 0u;
        recordWriteActive_ = true;
        recordTransitionRemaining_ = 0u;
        recordPeak_ = 0.0f;
        recordMeterPeak_ = 0.0f;
        recordLimiterGain_ = 1.0f;
        recordLimited_ = false;
        resetReader();
        playing_ = false;
        recording_ = true;
        return true;
    }

    bool endRecording()
    {
        if (!recording_) {
            return false;
        }

        recording_ = false;
        if (recordingLane_ < kStackLanes) {
            const std::size_t lane = recordingLane_;
            if (!recordWriteActive_ && recordFrames_ == 0u) {
                recordingLane_ = kNoLane;
                recordChannels_ = 0u;
                return playing_;
            }
            const bool continuingPlayback = playing_ && sourceFrames_ != 0u;
            laneFrames_[lane] = recordFrames_;
            laneSampleRates_[lane] = outputSampleRate_;
            if (referenceLane_ >= kStackLanes
                || laneFrames_[referenceLane_] == 0u) {
                referenceLane_ = lane;
            }
            sourceFrames_ = laneFrames_[referenceLane_];
            sourceChannels_ = kLaneChannels;
            sourceSampleRate_ = laneSampleRates_[referenceLane_];
                stackMode_ = true;
            lastRecordedLane_ = lane;
            lastRecordedPeak_ = recordPeak_;
            lastRecordLimited_ = recordLimited_;
            recordingLane_ = kNoLane;
            recordChannels_ = 0u;
            recordWriteActive_ = false;
            updateLanePositionScales();
            if (!continuingPlayback) {
                resetReader();
                retriggerFadeRemaining_ = retriggerFadeFrames_;
            }
            playing_ = sourceFrames_ != 0u;
            return playing_;
        }
        sourceFrames_ = recordFrames_;
        sourceChannels_ = recordChannels_;
        sourceSampleRate_ = outputSampleRate_;
        stackMode_ = false;
        lastRecordedLane_ = kNoLane;
        recordChannels_ = 0u;
        recordWriteActive_ = false;
        recordTransitionRemaining_ = 0u;
        resetReader();
        playing_ = sourceFrames_ != 0u;
        return playing_;
    }

    void retrigger(bool currentOutputAudible)
    {
        if (sourceFrames_ == 0u) {
            resetReader();inaudibleNoteStart_=true;playing_=true;return;
        }
        const bool audiblePlayback = currentOutputAudible && playing_ && !sampleDone_
            && retriggerFadeRemaining_ != retriggerFadeFrames_;
        if (audiblePlayback) {
            // A voice may have to be reused when all eight slots are busy.
            // Reach silence before resetting its reader so a nonzero sample
            // cannot jump directly to the start fade.
            seekPending_ = false;
            if (retriggerTransitionRemaining_ == 0u) {
                retriggerTransitionRemaining_ = retriggerTransitionFrames_ * 2u;
            } else if (retriggerTransitionRemaining_
                       < retriggerTransitionFrames_) {
                retriggerTransitionRemaining_ = retriggerTransitionFrames_ * 2u
                    - retriggerTransitionRemaining_;
            }
        } else {
            resetReader();
            // The caller has established silence (including voice stealing).
            // Start time-sensitive readers at note onset without advancing
            // the algorithm that previously used this voice slot.
            inaudibleNoteStart_ = true;
            retriggerFadeRemaining_ = retriggerFadeFrames_;
        }
        playing_ = true;
    }

    void seekNormalized(float position)
    {
        if (sourceFrames_ == 0u) return;
        noteStartPending_=false;
        const double normalized = static_cast<double>(clamp01(position));
        double target = normalized;
        if (currentAlgorithm_ == PlaybackAlgorithm::sample
            || currentAlgorithm_ == PlaybackAlgorithm::slices) {
            if (currentSampleMode_ == SampleMode::reverse) {
                target = 1.0 - normalized;
            } else if (currentSampleMode_ == SampleMode::pingPong) {
                // Choose the forward half of the triangle so a cue always
                // lands on the requested source position.
                target = normalized * 0.5;
            }
        }
        const bool silentRetrigger = playing_
            && retriggerFadeRemaining_ == retriggerFadeFrames_;
        if (!playing_ || silentRetrigger) {
            phase_ = target;
            resetEventReaders();
            retriggerTransitionRemaining_ = 0u;
            seekPending_ = false;
            retriggerFadeRemaining_ = retriggerFadeFrames_;
            sampleDone_ = false;
        } else {
            pendingSeekPhase_ = target;
            seekPending_ = true;
            if (retriggerTransitionRemaining_ == 0u) {
                retriggerTransitionRemaining_ = retriggerTransitionFrames_ * 2u;
            } else if (retriggerTransitionRemaining_
                       < retriggerTransitionFrames_) {
                // A second cue during fade-in reverses the envelope from its
                // current gain instead of jumping back to full level.
                retriggerTransitionRemaining_ = retriggerTransitionFrames_ * 2u
                    - retriggerTransitionRemaining_;
            }
        }
        playing_ = true;
    }

    void stopPlayback() { playing_ = false; }

    std::array<float,7> pulsarStatus() const {
        float active=0;for(const auto& h:pulsarHeads_)if(h.active)++active;
        return {pulsarFragmentStart_,pulsarFragmentEnd_,active,pulsarLimited_?1.f:0.f,pulsarFrequency_,static_cast<float>(pulsarEvent_%2),pulsarDurationMs_};
    }

    float stochasticListenerCapture() const { return stochasticListener_.effective(); }

    void process(const float* const* input,
                 float** output,
                 std::size_t frames,
                 const Controls& controls)
    {
        if (!prepared_ || !input || !output || frames == 0u) {
            return;
        }
        for (std::size_t channel = 0u; channel < kChannels; ++channel) {
            if (!input[channel] || !output[channel]) {
                return;
            }
        }

        SourceScope sourceScope(*this, controls);
        sourceTravel_.prepare(controls.sourceMotion, outputSampleRate_);
        const float dryWet = clamp01(controls.mix);
        const float targetSpeed = clamp(controls.speed, 0.05f, 4.0f);
        const float targetJoin = clamp01(controls.join);
        if (!joinInitialized_) {
            join_ = targetJoin;
            joinInitialized_ = true;
        }
        stretchRatioTarget_ = clamp(
            controls.lanesStretchRatio, 0.25f, 4.0f);
        if (!stretchRatioInitialized_) {
            stretchRatio_ = stretchRatioTarget_;
            stretchRatioInitialized_ = true;
        }
        recordInputGain_ = clamp(controls.recordInputGain, 0.0f, 1.0f);
        const float requestedLaneSlewMs = clamp(
            controls.laneSlewMs, 0.0f, 500.0f);
        if (std::abs(requestedLaneSlewMs - lastLaneSlewMs_) > 1.0e-3f) {
            // "0 ms" remains immediate to the player, but a 5 ms internal
            // floor prevents contrasting lanes from creating a short digital
            // edge when a path or live parameter changes abruptly.
            const float laneSlewSeconds = std::max(
                0.005f, requestedLaneSlewMs * 0.001f);
            laneSlew_ = 1.0f - std::exp(-1.0f / std::max(
                1.0f, outputSampleRate_ * laneSlewSeconds));
            lastLaneSlewMs_ = requestedLaneSlewMs;
        }
        const bool material = static_cast<bool>(controls.materialSource);
        const float materialGain = material
            ? clamp(controls.laneGains[static_cast<std::size_t>(clamp(controls.sampleLane, 0.0f,
                static_cast<float>(kStackLanes - 1u)))], 0.0f, 4.0f)
            : 1.0f;
        // Material applies lane level once, after rendering. In particular,
        // sample-backed Glitch repeats and already sounding Pulsar heads
        // should respond to the same smoothed trim as the other readers.
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            targetControlsLaneGains_[lane] = material ? 1.0f
                : clamp(controls.laneGains[lane], 0.0f, 4.0f);
        }
        if (inaudibleNoteStart_) {
            if (material) {
                materialLaneGain_ = materialGain;
                std::fill_n(activeControlsLaneGains_, kStackLanes, 1.0f);
            }
            // Material's first slice belongs to the incoming reader.
            if (controls.materialSource || controls.algorithm == PlaybackAlgorithm::pulsar
                || sourceFree(controls.algorithm)) {
                currentAlgorithm_ = pendingAlgorithm_ = requestedAlgorithm_ = controls.algorithm;
                algorithmFadeRemaining_ = 0u;
            }
            inaudibleNoteStart_ = false;
        }
        requestAlgorithm(controls.algorithm);
        Controls preparedControls = controls;
        if (controls.algorithm == PlaybackAlgorithm::glitch) {
            preparedControls.motionSound = MotionSound::continuous;
        }
        prepareMotionSoundBlock(preparedControls);
        prepareFormantControls(controls);
        prepareStochasticControls(controls,frames);
        preparePulsarControls(controls);
        prepareGrainControls(controls);
        prepareLongGrainControls(controls);
        prepareWavesetControlsBlock(controls, frames, preparedControls);

        if (controls.algorithm == PlaybackAlgorithm::table || currentAlgorithm_ == PlaybackAlgorithm::table)
            tableInstrument_.beginBlock(controls.table.patches);
        if(controls.algorithm==PlaybackAlgorithm::scanned||currentAlgorithm_==PlaybackAlgorithm::scanned)scannedInstrument_.beginBlock(controls.scanned.patches);
        if(controls.algorithm==PlaybackAlgorithm::fm||currentAlgorithm_==PlaybackAlgorithm::fm)fmInstrument_.beginBlock(controls.fm.patches);
        if(controls.algorithm==PlaybackAlgorithm::noise||currentAlgorithm_==PlaybackAlgorithm::noise)noiseInstrument_.beginBlock(controls.noise.patches);
        if(controls.algorithm==PlaybackAlgorithm::partials||currentAlgorithm_==PlaybackAlgorithm::partials)partialsInstrument_.beginBlock(controls.partials.patches);
        if(controls.algorithm==PlaybackAlgorithm::reson||currentAlgorithm_==PlaybackAlgorithm::reson)resonInstrument_.beginBlock(controls.reson.patches);
        if(controls.algorithm==PlaybackAlgorithm::lowform||currentAlgorithm_==PlaybackAlgorithm::lowform)lowformInstrument_.beginBlock(controls.lowform.patches);
        if(controls.algorithm==PlaybackAlgorithm::bore||currentAlgorithm_==PlaybackAlgorithm::bore){
            const auto range=synthPatchRange(controls);
            boreInstrument_.setPatchRange(range[0],range[1]);
        }
        std::size_t laneControlCountdown = 0u;
        for (std::size_t frame = 0u; frame < frames; ++frame) {
            liveFrameOffset_=double(frame);
            for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
                activeControlsLaneGains_[lane] += controlGainSlew_
                    * (targetControlsLaneGains_[lane]
                        - activeControlsLaneGains_[lane]);
            }

            const float recordGain = recordTransitionGain();
            if (recording_ && recordWriteActive_
                && recordInputOffset_ != kResampleInputOffset) {
                if (recordingLane_ < kStackLanes) {
                    recordFrame(input[recordInputOffset_][frame],
                                input[recordInputOffset_ + 1u][frame]);
                } else {
                    recordInputFrame(input, frame);
                }
            }

            if (!playing_ || (sourceFrames_ == 0u && !sourceFree(currentAlgorithm_))) {
                for (std::size_t channel = 0u; channel < kChannels; ++channel) {
                    output[channel][frame] = input[channel][frame] * recordGain;
                }
                if (recording_ && recordWriteActive_
                    && recordInputOffset_ == kResampleInputOffset) {
                    recordFrame(output[0u][frame], output[1u][frame]);
                }
                advanceRecordTransition();
                continue;
            }

            constexpr std::size_t laneControlFrames = 48u;
            if ((stackMode_ || sourceFree(currentAlgorithm_)) && laneControlCountdown == 0u) {
                laneControlCountdown
                    = std::min(laneControlFrames, frames - frame);
                prepareLaneScanBlock(controls, laneControlCountdown);
            }
            if (stackMode_ || sourceFree(currentAlgorithm_)) {
                advanceLaneWeights();
            }
            speed_ += (targetSpeed - speed_) * speedSlew_;
            travelRate_ = sourceTravel_.tick(controls.sourceMotion,outputSampleRate_,controls.travelReleased);
            join_ += (targetJoin - join_) * joinSlew_;
            stretchRatio_ += (stretchRatioTarget_ - stretchRatio_)
                * stretchRatioSlew_;
            advanceMotionControlSmoothing();
            preparedControls.join = join_;
            const float algorithmGain = algorithmTransitionGain();
            const float retriggerGain = retriggerTransitionGain();
            const float motionSoundGain = motionSoundTransitionGain(controls);
            const float motionSeedGain = motionSeedTransitionGain();
            const float sampleTransition = (controls.sampleEditCrossfade || controls.sampleWindowModulation
                || currentSampleConfig_.modulatedWindow || sampleEditRemaining_) ? 1.0f : sampleTransitionGain();
            if(noteStartPending_&&currentAlgorithm_==controls.algorithm) {
                noteStartPending_=false;
                if(controls.noteStartOffset!=0) {
                    phase_=wrapPhase(static_cast<double>(clamp(controls.noteStartOffset,-1.0f,1.0f)));
                    grainSourcePhase_=longGrainSourcePhase_=phase_;
                    cutStep_=cutWalkRegion_=static_cast<std::size_t>(phase_*clamp(std::round(controls.cutRegionCount),1.0f,static_cast<float>(kCutRegionCount)));
                }
            }
            float wetOutput[kChannels] {};
            switch (currentAlgorithm_) {
                case PlaybackAlgorithm::motion:
                    renderContinuousFrame(
                        controls, join_, false, false, wetOutput);
                    break;
                case PlaybackAlgorithm::lanes:
                    renderContinuousFrame(
                        controls, join_, true, controls.lanesStretch, wetOutput);
                    break;
                case PlaybackAlgorithm::grains:
                    renderGrainsFrame(preparedControls, wetOutput);
                    break;
                case PlaybackAlgorithm::cutups:
                    renderCutupsFrame(preparedControls, wetOutput);
                    break;
                case PlaybackAlgorithm::sample:
                    renderSampleFrame(preparedControls, false, wetOutput);
                    break;
                case PlaybackAlgorithm::slices:
                    renderSampleFrame(preparedControls, true, wetOutput);
                    break;
                case PlaybackAlgorithm::glitch:
                    renderGlitchFrame(controls, join_, wetOutput);
                    break;
                case PlaybackAlgorithm::longGrains:
                    renderLongGrainsFrame(preparedControls, wetOutput);
                    break;
                case PlaybackAlgorithm::prism:
                case PlaybackAlgorithm::morph: renderSpectralFrame(preparedControls,wetOutput);break;
                case PlaybackAlgorithm::formant: renderFormantFrame(preparedControls, wetOutput); break;
                case PlaybackAlgorithm::stochastic: renderStochasticFrame(preparedControls,wetOutput);break;
                case PlaybackAlgorithm::pulsar: renderPulsarFrame(preparedControls,wetOutput);break;
                case PlaybackAlgorithm::table: renderTableFrame(controls,wetOutput,frame);break;
                case PlaybackAlgorithm::scanned: renderScannedFrame(controls,wetOutput);break;
                case PlaybackAlgorithm::fm: renderFmFrame(controls,wetOutput,frame);break;
                case PlaybackAlgorithm::noise: renderNoiseFrame(controls,wetOutput,frame);break;
                case PlaybackAlgorithm::partials: renderPartialsFrame(controls,wetOutput,frame);break;
                case PlaybackAlgorithm::reson: renderResonFrame(controls,wetOutput,frame);break;
                case PlaybackAlgorithm::lowform: renderLowformFrame(controls,wetOutput,frame);break;
                case PlaybackAlgorithm::bore: renderBoreFrame(controls,wetOutput,frame);break;
                case PlaybackAlgorithm::texture: renderTextureFrame(preparedControls,wetOutput);break;
                case PlaybackAlgorithm::wavesets:
                    // Wavesets glides continuous controls without rebuilding
                    // readers; structural edits own their boundary/overlap
                    // policy independently of the shared Join smoother.
                    renderWavesetsFrame(preparedControls, wetOutput, frame == 0u);
                    break;
            }
            if (material) {
                materialLaneGain_ += (materialGain - materialLaneGain_) * controlGainSlew_;
                for (auto& sample : wetOutput) sample *= materialLaneGain_;
            }
            advanceLaneClock();
            if (laneControlCountdown != 0u) {
                --laneControlCountdown;
            }

            for (std::size_t channel = 0u; channel < kChannels; ++channel) {
                float wet = wetOutput[channel] * algorithmGain * retriggerGain
                    * motionSoundGain * motionSeedGain * sampleTransition;
                if (retriggerFadeRemaining_ != 0u) {
                    const float retriggerMix = smoothStep(1.0f
                        - static_cast<float>(retriggerFadeRemaining_)
                            / static_cast<float>(retriggerFadeFrames_));
                    wet *= retriggerMix;
                }
                if(liveView_ || liveBridge_) {
                    if(channel==0)liveGain_+=(controls.sourceMotion.v[12]-liveGain_)*.004f;
                    if(liveView_)wet*=liveGain_;
                    if(liveBridge_){const float x=1-float(liveBridge_)/float(liveBridgeFrames_);wet=liveTail_[channel]+(wet-liveTail_[channel])*(x*x*(3-2*x));}
                }
                sourceLast_[channel]=wet;
                output[channel][frame]
                    = (input[channel][frame] * (1.0f - dryWet) + wet * dryWet)
                        * recordGain;
            }
            if(liveBridge_)--liveBridge_;
            if(currentAlgorithm_==PlaybackAlgorithm::table||currentAlgorithm_==PlaybackAlgorithm::fm||currentAlgorithm_==PlaybackAlgorithm::noise||currentAlgorithm_==PlaybackAlgorithm::reson||currentAlgorithm_==PlaybackAlgorithm::partials||currentAlgorithm_==PlaybackAlgorithm::lowform||currentAlgorithm_==PlaybackAlgorithm::bore){
                float gain=algorithmGain*retriggerGain*motionSoundGain*motionSeedGain*sampleTransition*dryWet*recordGain;
                if(retriggerFadeRemaining_!=0u)gain*=smoothStep(1-float(retriggerFadeRemaining_)/float(retriggerFadeFrames_));
                for(auto& lane:tableScope_)lane[frame%128]*=gain;
            }
            if (recording_ && recordWriteActive_
                && recordInputOffset_ == kResampleInputOffset) {
                recordFrame(output[0u][frame], output[1u][frame]);
            }
            advanceAlgorithmTransition();
            advanceRetriggerTransition();
            advanceMotionSoundTransition();
            advanceMotionSeedTransition();
            advanceSampleTransition();
            advanceRecordTransition();
            if (retriggerFadeRemaining_ != 0u) {
                --retriggerFadeRemaining_;
            }
        }
        tableInstrument_.endBlock();scannedInstrument_.endBlock();fmInstrument_.endBlock();noiseInstrument_.endBlock();partialsInstrument_.endBlock();resonInstrument_.endBlock();lowformInstrument_.endBlock();
        if (currentAlgorithm_ == PlaybackAlgorithm::wavesets) refreshWavesetTelemetry();
    }

    float scannedProfile(int lane,int node)const{return lane>=0&&lane<4&&node>=0&&node<64?scannedInstrument_.models[lane].y[node]:0;}
    float* writableChannel(std::size_t channel)
    {
        return channel < kChannels ? storage_[channel] : nullptr;
    }

    float* writableLane(std::size_t lane, std::size_t channel = 0u)
    {
        return lane < kStackLanes && channel < kLaneChannels
            ? storage_[lane] + channel * laneCapacityFrames_ : nullptr;
    }

    const float* sourceChannel(std::size_t channel) const
    {
        if (stackMode_) {
            return nullptr;
        }
        return channel < sourceChannels_ ? storage_[channel] : nullptr;
    }

    const float* laneData(std::size_t lane, std::size_t channel = 0u) const
    {
        return lane < kStackLanes && channel < kLaneChannels
                && laneFrames_[lane] != 0u
            ? storage_[lane] + channel * laneCapacityFrames_ : nullptr;
    }

    bool setLaneRegions(std::size_t lane,
                        const float* boundaries,
                        std::size_t regionCount)
    {
        if (lane >= kStackLanes || !boundaries || regionCount == 0u
            || regionCount > kRegionCount) return false;
        float previous = 0.0f;
        for (std::size_t index = 0u; index <= regionCount; ++index) {
            const float boundary = clamp01(boundaries[index]);
            laneRegionBoundaries_[lane][index] = std::max(previous, boundary);
            previous = laneRegionBoundaries_[lane][index];
        }
        laneRegionBoundaries_[lane][0u] = 0.0f;
        laneRegionBoundaries_[lane][regionCount] = 1.0f;
        laneRegionCounts_[lane] = regionCount;
        return true;
    }

    void clearLaneRegions(std::size_t lane)
    {
        if (lane >= kStackLanes) return;
        laneRegionCounts_[lane] = 0u;
        laneRegionBoundaries_[lane][0u] = 0.0f;
        laneRegionBoundaries_[lane][1u] = 1.0f;
    }

    std::size_t laneRegionCount(std::size_t lane) const
    {
        return lane < kStackLanes ? laneRegionCounts_[lane] : 0u;
    }

    float laneRegionBoundary(std::size_t lane, std::size_t boundary) const
    {
        if (lane >= kStackLanes || boundary > laneRegionCounts_[lane]) {
            return boundary == 0u ? 0.0f : 1.0f;
        }
        return laneRegionBoundaries_[lane][boundary];
    }

    void setPreparedSpectralBank(std::size_t lane,const s3g_daisy::ThruSpectralBank* bank){if(lane<kStackLanes)spectralBanks_[lane]=bank;}
    float morphSecondaryPosition() const {return morphSecondaryPosition_;}
    PlaybackAlgorithm playbackAlgorithm() const { return currentAlgorithm_; }
    bool prepared() const { return prepared_; }
    bool playing() const { return playing_; }
    bool sampleReaderDone() const { return sampleDone_; }
    bool resonNoteFinished() const { return currentAlgorithm_ == PlaybackAlgorithm::reson && resonInstrument_.finished; }
    float tableScopeSample(int lane,std::size_t frame)const{return lane>=0&&lane<4?tableScope_[lane][frame%128]:0;}

    float tableScopeFrequency(int lane)const {
        if(currentAlgorithm_==PlaybackAlgorithm::fm&&lane>=0&&lane<4)return fmInstrument_.models[lane].hz;
        if(currentAlgorithm_==PlaybackAlgorithm::noise&&lane>=0&&lane<4)return noiseInstrument_.models[lane].hz;
        if(currentAlgorithm_==PlaybackAlgorithm::partials&&lane>=0&&lane<4)return partialsInstrument_.models[lane].hz*s3g_thru_table::Library::get().pitchRatio(partialsInstrument_.models[lane].current[s3g_thru_partials::tune]);
        if(currentAlgorithm_==PlaybackAlgorithm::reson&&lane>=0&&lane<4)return resonInstrument_.models[lane].hz;
        if(currentAlgorithm_==PlaybackAlgorithm::lowform&&lane>=0&&lane<4)return lowformInstrument_.models[lane].hz;
        for(int slot=0;slot<2;++slot)if(tableInstrument_.lanes[slot]==lane&&tableInstrument_.voices[slot].initialized){
            const auto& state=tableInstrument_.voices[slot].current;return state.hz*state.frequencyRatio;
        }
        return 261.625565f;
    }
    bool recording() const { return recording_; }
    bool laneTransitionActive() const
    {
        return recordTransitionRemaining_ != 0u;
    }
    void advanceSilentLaneTransition(std::size_t frames)
    {
        for (std::size_t i = 0; i < frames && laneTransitionActive(); ++i) {
            recordTransitionGain();
            advanceRecordTransition();
        }
    }
    std::size_t sourceFrames() const { return sourceFrames_; }
    std::size_t sourceChannels() const { return sourceChannels_; }
    float sourceSampleRate() const { return sourceSampleRate_; }
    std::size_t recordedFrames() const { return recordFrames_; }
    std::size_t capacityFrames() const { return capacityFrames_; }
    std::size_t laneCapacityFrames() const { return laneCapacityFrames_; }
    std::size_t lastRecordedLane() const { return lastRecordedLane_; }
    float recordPeak() const { return recordPeak_; }
    float recordMeterPeak() const { return recordMeterPeak_; }
    float lastRecordedPeak() const { return lastRecordedPeak_; }
    bool recordLimited() const { return recordLimited_; }
    bool lastRecordLimited() const { return lastRecordLimited_; }
    bool stackMode() const { return stackMode_; }
    bool laneLoaded(std::size_t lane) const
    {
        return lane < kStackLanes && laneFrames_[lane] != 0u;
    }
    std::size_t laneFrames(std::size_t lane) const
    {
        return lane < kStackLanes ? laneFrames_[lane] : 0u;
    }
    float laneSampleRate(std::size_t lane) const
    {
        return lane < kStackLanes ? laneSampleRates_[lane] : 0.0f;
    }
    std::size_t loadedLaneCount() const
    {
        std::size_t count = 0u;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            if (laneFrames_[lane] != 0u) {
                ++count;
            }
        }
        return count;
    }
    std::uint32_t loadedLaneMask() const
    {
        std::uint32_t mask = 0u;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            if (laneFrames_[lane] != 0u) {
                mask |= 1u << lane;
            }
        }
        return mask;
    }
    struct CutupsDisplayState {
        int lane = -1;
        int outgoingLane = -1;
        float position = -1.0f;
        float outgoingPosition = -1.0f;
        float gain = 0.0f;
        float outgoingGain = 0.0f;
    };

    CutupsDisplayState cutupsDisplayState() const
    {
        CutupsDisplayState state;
        if (currentAlgorithm_ != PlaybackAlgorithm::cutups || (!playing_ && !liveView_)
            || (sourceFrames_ == 0u && !liveView_)) return state;
        const auto describe = [&](const CutReader& reader, int& lane,
                                  float& position, float& gain) {
            if (!reader.active || reader.lane >= kStackLanes) return;
            lane = static_cast<int>(reader.lane);
            position = clamp01(static_cast<float>((reader.position + (liveView_ ? reader.liveAnchor-liveView_.anchor : 0)) / (liveView_ ? liveView_.frames : sourceFrames_)));
            gain = cutReaderGain(reader);
        };
        describe(cutCurrent_, state.lane, state.position, state.gain);
        describe(cutTail_, state.outgoingLane,
                 state.outgoingPosition, state.outgoingGain);
        return state;
    }

    float normalizedLanePosition() const
    {
        if((currentAlgorithm_==PlaybackAlgorithm::sample || currentAlgorithm_==PlaybackAlgorithm::slices)
            && currentSampleConfig_.lane<kStackLanes)
            return static_cast<float>(currentSampleConfig_.lane)/3.0f;
        if (currentAlgorithm_ == PlaybackAlgorithm::cutups) {
            const auto state = cutupsDisplayState();
            const int lane = state.lane >= 0 ? state.lane : state.outgoingLane;
            return lane < 0 ? -1.0f : static_cast<float>(lane) / 3.0f;
        }
        return clamp01(lanePosition_ / 3.0f);
    }
    std::size_t initialCutupsLane(const Controls& controls) const
    {
        std::size_t loaded[kStackLanes] {};
        std::size_t count = 0u;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane)
            if (laneFrames_[lane] != 0u) loaded[count++] = lane;
        if (count == 0u) return kNoLane;
        const int first = static_cast<int>(controls.stackFirstLane);
        const int span = static_cast<int>(controls.stackLastLane) - first;
        const int requested = first + (static_cast<int>(std::floor(controls.manualLane - first + 0.5f))
            + static_cast<int>(std::floor(clamp01(controls.lanePhaseOffset) * span + 0.5f))) % (span + 1);
        std::size_t best = 0u;
        for (std::size_t index = 1u; index < count; ++index)
            if (std::abs(static_cast<int>(loaded[index]) - requested)
                < std::abs(static_cast<int>(loaded[best]) - requested)) best = index;
        const std::size_t voice = static_cast<std::size_t>(std::max(0.0f, std::floor(controls.cutVoiceIndex)));
        if (controls.cutPolyPath == CutPolyPath::stagger || controls.cutPolyPath == CutPolyPath::rotate)
            best = (best + voice) % count;
        else if (controls.cutPolyPath == CutPolyPath::random)
            best = (best + static_cast<std::size_t>(hashUnit(static_cast<std::uint32_t>(voice + 1u)) * count)) % count;
        return loaded[best];
    }

    bool cutupsHasLaneSelection() const
    {
        return currentAlgorithm_ == PlaybackAlgorithm::cutups && cutHasSelection_;
    }
    float normalizedLaneScanPhase(float phaseOffset = 0.0f) const
    {
        // Cutups stores the actual physical lane in the existing normalized
        // Hold-position gesture. No free-running scanner participates.
        if (cutupsHasLaneSelection())
            return static_cast<float>(cutSelectedLane_) / 3.0f;
        float phase = laneScanPaused_ ? laneFrozenPhase_
            : lanePhase_ + clamp01(phaseOffset);
        while (phase >= 1.0f) phase -= 1.0f;
        while (phase < 0.0f) phase += 1.0f;
        return phase;
    }
    float laneWeight(std::size_t lane) const
    {
        // Direct readers choose one discrete lane. Their background scan
        // weights are unused audio state and must not animate the display.
        if (currentAlgorithm_ == PlaybackAlgorithm::sample
            || currentAlgorithm_ == PlaybackAlgorithm::slices) {
            return sampleConfigInitialized_ && laneLoaded(lane)
                && currentSampleConfig_.lane == lane ? 1.0f : 0.0f;
        }
        if (currentAlgorithm_ == PlaybackAlgorithm::cutups) {
            const auto state = cutupsDisplayState();
            return (state.lane == static_cast<int>(lane) ? state.gain : 0.0f)
                + (state.outgoingLane == static_cast<int>(lane)
                    ? state.outgoingGain : 0.0f);
        }
        return lane < kStackLanes ? laneWeights_[lane] : 0.0f;
    }

    std::size_t activeGrainVoices() const
    {
        std::size_t active = 0u;
        for (const auto& grain : grains_) {
            if (grain.active) {
                ++active;
            }
        }
        return active;
    }

    void setPreparedWavesetBank(std::size_t lane, const ThruWavesetBank* bank)
    {
        if (lane < kStackLanes) wavesetBanks_[lane] = bank;
    }
    std::uint64_t wavesetGroupBuildCount() const { return wavesetGroupBuilds_; }
    std::uint64_t wavesetOverlapStartCount() const { return wavesetOverlapStarts_; }
    std::uint64_t wavesetSeamCorrectionCount() const { return wavesetSeamCorrections_; }
    std::size_t wavesetLaneBaseUnit(std::size_t lane) const
    {
        return lane < kStackLanes ? wavesetLanes_[lane].current.baseUnit : 0u;
    }
    float wavesetLanePosition(std::size_t lane) const
    {
        if (lane >= kStackLanes) return -1.0f;
        const auto& reader = wavesetLanes_[lane].current;
        if (!reader.initialized || reader.sourceFrames == 0u) return -1.0f;
        const auto& unit = reader.units[orderedWavesetIndex(reader, reader.cycleOffset)];
        return static_cast<float>((unit.start + reader.oscillatorPhase
            * (unit.end - unit.start)) / reader.sourceFrames);
    }
    float effectiveGrainDensityHz() const { return grainDensityHz_; }

    bool wavesetFallbackActive() const
    {
        return waveset_.initialized && waveset_.fallback;
    }

    bool wavesetControlChangePending() const
    {
        return wavesetControlsPending_;
    }

    float wavesetActiveProcessAmount() const
    {
        return wavesetActiveControls_.processAmount;
    }

    bool wavesetOverlapActive() const
    {
        for (const auto& lane : wavesetLanes_)
            if (lane.overlapRemaining != 0u) return true;
        return false;
    }

    WavesetDisplayState wavesetDisplayState() const
    {
        WavesetDisplayState state;
        state.active = currentAlgorithm_ == PlaybackAlgorithm::wavesets
            && waveset_.initialized && sourceFrames_ != 0u;
        state.orderPending = wavesetControlsPending_
            && wavesetActiveControls_.direction
                != wavesetRequestedControls_.direction;
        state.requestedDirection = wavesetRequestedControls_.direction;
        if (!state.active) return state;

        state.groupSize = std::max<std::size_t>(1u, waveset_.groupSize);
        state.cycleOffset = waveset_.cycleOffset % state.groupSize;
        state.repeatIndex = waveset_.repeatIndex;
        state.repeats = std::max<std::size_t>(1u, waveset_.repeats);
        state.direction = waveset_.direction;
        state.process = waveset_.process;
        state.oscillatorPhase = clamp01(static_cast<float>(
            waveset_.oscillatorPhase));

        const auto setPosition = [&](const WavesetReader& reader,
                                     std::size_t index, double phase,
                                     float& groupPosition,
                                     float& sourcePosition, bool reverse = false) {
            const std::size_t count = std::max<std::size_t>(
                1u, reader.groupSize);
            index %= count;
            phase = reverse ? clamp(phase, 0.0, 1.0) : phase - std::floor(phase);
            const WavesetUnit& unit = reader.units[index];
            groupPosition = clamp01(static_cast<float>(
                (static_cast<double>(index) + phase)
                    / static_cast<double>(count)));
            sourcePosition = clamp01(static_cast<float>((unit.start
                    + phase * std::max(1.0, unit.end - unit.start))
                / static_cast<double>(std::max<std::size_t>(1u, reader.sourceFrames))));
        };
        const auto setExternalPosition = [&](const WavesetReader& reader, const WavesetUnit& unit,
                                             double phase,
                                             float& groupPosition,
                                             float& sourcePosition) {
            phase -= std::floor(phase);
            groupPosition = 1.0f;
            sourcePosition = clamp01(static_cast<float>((unit.start
                    + phase * std::max(1.0, unit.end - unit.start))
                / static_cast<double>(std::max<std::size_t>(1u, reader.sourceFrames))));
        };
        const auto readerCursor = [&](const WavesetReader& reader,
                                      float& groupPosition,
                                      float& sourcePosition,
                                      float& secondaryGroupPosition,
                                      float& secondarySourcePosition,
                                      bool& multipleSources,
                                      bool& primaryReversed) {
            const std::size_t count = std::max<std::size_t>(
                1u, reader.groupSize);
            const std::size_t rawIndex = orderedWavesetIndex(
                reader, reader.cycleOffset);
            const double rawPhase = reader.oscillatorPhase;
            std::size_t processedIndex = rawIndex;
            double processedPhase = rawPhase;
            float processedWeight = 0.0f;
            bool processedCursor = false;
            const WavesetUnit* processedExternalUnit = nullptr;
            const float amount = clamp01(reader.processAmount);
            switch (reader.process) {
                case WavesetProcess::replace:
                    processedIndex = reader.strongestUnit % count;
                    processedWeight = amount;
                    processedCursor = true;
                    break;
                case WavesetProcess::interpolate: {
                    const double morph = (static_cast<double>(
                            reader.repeatIndex) + rawPhase)
                        / static_cast<double>(std::max<std::size_t>(
                            1u, reader.repeats));
                    processedWeight = amount * clamp01(
                        static_cast<float>(morph));
                    // The final member can interpolate toward the measured
                    // look-ahead cycle, which lives outside the visible rail.
                    if (rawIndex + 1u < count) {
                        processedIndex = rawIndex + 1u;
                        processedCursor = true;
                    } else if (reader.adjacentUnitValid) {
                        processedExternalUnit = &reader.adjacentUnit;
                        processedCursor = true;
                    }
                    break;
                }
                case WavesetProcess::multiply: {
                    const auto representative = reader.processMultiple
                        + (reader.processFraction > 0.5f ? 1u : 0u);
                    processedPhase = rawPhase * static_cast<double>(representative);
                    processedWeight = amount * wavesetCopyWeight(reader, representative);
                    processedCursor = true;
                    multipleSources = reader.processFraction > 0.001f
                        && reader.processFraction < 0.999f && processedWeight > 0.001f;
                    break;
                }
                case WavesetProcess::fractal:
                    processedPhase = rawPhase * 2.0;
                    processedWeight = amount * 0.5f * wavesetCopyWeight(reader, 2u);
                    processedCursor = true;
                    multipleSources = processedWeight > 0.001f;
                    break;
                case WavesetProcess::harmonic: {
                    std::size_t representative = reader.processMultiple;
                    while (representative > 2u
                        && wavesetCopyWeight(reader, representative) <= 0.001f)
                        --representative;
                    processedPhase = rawPhase * static_cast<double>(representative);
                    // The fundamental remains the strongest member of the
                    // normalized additive result. Show a harmonic as the
                    // secondary representative instead of promoting it.
                    processedWeight = amount * 0.5f * wavesetCopyWeight(reader, representative);
                    processedCursor = true;
                    multipleSources = processedWeight > 0.001f;
                    break;
                }
                case WavesetProcess::groupReverse: {
                    const std::size_t reverse = count - 1u
                        - (reader.cycleOffset % count);
                    processedIndex = orderedWavesetIndex(reader, reverse);
                    processedPhase = 1.0 - rawPhase;
                    processedWeight = amount;
                    processedCursor = true;
                    break;
                }
                case WavesetProcess::cycleReverse:
                    processedPhase = 1.0 - rawPhase;
                    processedWeight = amount;
                    processedCursor = true;
                    break;
                case WavesetProcess::repeat:
                case WavesetProcess::omit:
                case WavesetProcess::envelope:
                    break;
            }

            const bool processedDominant = processedCursor
                && processedWeight > 0.5f;
            const auto setProcessedPosition = [&](float& group,
                                                  float& source) {
                if (processedExternalUnit) {
                    setExternalPosition(reader, *processedExternalUnit,
                        processedPhase, group, source);
                } else {
                    setPosition(reader, processedIndex, processedPhase,
                        group, source, reader.process == WavesetProcess::groupReverse
                            || reader.process == WavesetProcess::cycleReverse);
                }
            };
            if (processedDominant) {
                setProcessedPosition(groupPosition, sourcePosition);
            } else {
                setPosition(reader, rawIndex, rawPhase,
                    groupPosition, sourcePosition);
            }
            primaryReversed = processedDominant
                && (reader.process == WavesetProcess::groupReverse
                    || reader.process == WavesetProcess::cycleReverse);
            if (processedCursor && processedWeight > 0.001f
                && processedWeight < 0.999f) {
                if (processedDominant) {
                    setPosition(reader, rawIndex, rawPhase,
                        secondaryGroupPosition, secondarySourcePosition);
                } else {
                    setProcessedPosition(secondaryGroupPosition,
                        secondarySourcePosition);
                }
            }
        };

        readerCursor(waveset_, state.groupPosition, state.sourcePosition,
            state.secondaryGroupPosition, state.secondarySourcePosition,
            state.multipleSources, state.primaryReversed);
        if (stackMode_) {
            std::size_t neighbor = kStackLanes;
            float loudest = 0.001f;
            for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
                const float gain = laneWeights_[lane] * activeControlsLaneGains_[lane];
                if (lane != wavesetDisplayLane_ && gain > loudest
                    && laneFrames_[lane] != 0u && wavesetLanes_[lane].current.initialized) {
                    loudest = gain;
                    neighbor = lane;
                }
            }
            if (neighbor != kStackLanes) {
                state.multipleSources = true;
                if (state.secondarySourcePosition < 0.0f) {
                    float ignoredGroup = -1.0f, ignoredSource = -1.0f;
                    bool ignoredMultiple = false, ignoredReverse = false;
                    readerCursor(wavesetLanes_[neighbor].current,
                        state.secondaryGroupPosition, state.secondarySourcePosition,
                        ignoredGroup, ignoredSource, ignoredMultiple, ignoredReverse);
                }
            }
        }
        if (wavesetOverlapRemaining_ != 0u
            && wavesetOverlapFrom_.initialized) {
            state.overlap = true;
            bool ignoredMultiple = false;
            bool ignoredReverse = false;
            float ignoredGroup = -1.0f;
            float ignoredSource = -1.0f;
            readerCursor(wavesetOverlapFrom_, state.secondaryGroupPosition,
                state.secondarySourcePosition, ignoredGroup, ignoredSource,
                ignoredMultiple, ignoredReverse);
        }
        return state;
    }

    float normalizedPosition() const
    {
        if(liveView_)return clamp01(float(displayPosition_/std::max(1.,double(liveView_.frames)-1)));
        if(sourceFree(currentAlgorithm_))return -1;
        return sourceFrames_ == 0u
            ? 0.0f
            : clamp01(static_cast<float>(displayPosition_
                / static_cast<double>(sourceFrames_)));
    }

    float normalizedFieldStart() const
    {
        if(liveView_)return clamp01(float(fieldLow_/liveView_.frames));
        return sourceFrames_ == 0u
            ? 0.0f
            : clamp01(static_cast<float>(fieldLow_
                / static_cast<double>(sourceFrames_)));
    }

    float normalizedFieldEnd() const
    {
        if(liveView_)return clamp01(float(fieldHigh_/liveView_.frames));
        return sourceFrames_ == 0u
            ? 1.0f
            : clamp01(static_cast<float>(fieldHigh_
                / static_cast<double>(sourceFrames_)));
    }

private:
    s3g_thru_source::Travel sourceTravel_{};
    s3g_thru_source::View liveView_{};
    float travelRate_=1,liveGain_=1;
    std::uint32_t liveGeneration_=0;std::uint64_t liveSorterEpoch_=0;
    const float* liveDataSeen_=nullptr;
    double liveFrameOffset_=0;
    std::size_t liveBridge_=0,liveBridgeFrames_=441;
    float liveTail_[kChannels]{},sourceLast_[kChannels]{};
    bool sourceScopeActive_=false,sourceLaneTransitionPending_=false;
    struct SourceScope {
        SampleMotionApp& e;
        bool changed=false;
        std::size_t frames,channels;
        float rate;std::array<std::size_t,kStackLanes> lanes;
        std::array<float,kStackLanes> rates;std::array<double,kStackLanes> scales;
        std::size_t reference;bool stack,playing;
        SourceScope(SampleMotionApp& app,const Controls& c):e(app),frames(e.sourceFrames_),channels(e.sourceChannels_),rate(e.sourceSampleRate_),reference(e.referenceLane_),stack(e.stackMode_),playing(e.playing_){
            const bool active=bool(c.liveSource)&&supportsLiveMemory(c.algorithm);
            const auto generation=active?c.liveSource.generation:0;
            if(generation!=e.liveGeneration_ || (active ? c.liveSource.left : nullptr)!=e.liveDataSeen_){
                e.liveGeneration_=generation;e.liveDataSeen_=active?c.liveSource.left:nullptr;e.liveBridgeFrames_=std::max<std::size_t>(1,std::size_t(e.outputSampleRate_*.01f));e.liveBridge_=e.liveBridgeFrames_;
                for(std::size_t ch=0;ch<kChannels;++ch)e.liveTail_[ch]=e.sourceLast_[ch];
                e.resetEventReaders();e.eventWindowInitialized_=false;
            }
            e.liveView_=active?c.liveSource:s3g_thru_source::View{};
            if(active&&c.liveSource.written/16384!=e.liveSorterEpoch_){e.liveSorterEpoch_=c.liveSource.written/16384;e.sorterCacheValid_=false;}
            changed=active;e.sourceScopeActive_=active;
            if(active){std::copy_n(e.laneFrames_,kStackLanes,lanes.begin());std::copy_n(e.laneSampleRates_,kStackLanes,rates.begin());std::copy_n(e.lanePositionScales_,kStackLanes,scales.begin());e.sourceFrames_=c.liveSource.frames;e.sourceChannels_=2;e.sourceSampleRate_=e.outputSampleRate_;e.stackMode_=true;e.referenceLane_=0;e.playing_=true;std::fill_n(e.laneFrames_,kStackLanes,c.liveSource.frames);std::fill_n(e.laneSampleRates_,kStackLanes,e.outputSampleRate_);e.updateLanePositionScales();}
        }
        ~SourceScope(){if(!changed)return;e.sourceFrames_=frames;e.sourceChannels_=channels;e.sourceSampleRate_=rate;std::copy_n(lanes.begin(),kStackLanes,e.laneFrames_);std::copy_n(rates.begin(),kStackLanes,e.laneSampleRates_);std::copy_n(scales.begin(),kStackLanes,e.lanePositionScales_);e.referenceLane_=reference;e.stackMode_=stack;e.playing_=playing;e.sourceScopeActive_=false;
            // The live view borrows lane metadata for this block. Commit any
            // completed file-lane transition after restoring the real metadata.
            if(e.sourceLaneTransitionPending_){e.sourceLaneTransitionPending_=false;e.completeLaneTransition();}}
    };
    double liveBirthAnchor() const {
        return liveView_.anchor+(liveView_.advancing?liveFrameOffset_:0);
    }
    float readLiveHead(std::size_t channel,double first,double second,float mix,float gain,double anchor)const{
        const float a=liveView_.sample(int(channel&1),anchor+first);
        return (mix>0?a+(liveView_.sample(int(channel&1),anchor+second)-a)*mix:a)*gain;
    }
    enum class LaneTransition : std::uint8_t {
        none,
        remove,
        adopt,
    };

    struct Window {
        double low = 0.0;
        double high = 1.0;
    };

    struct ReadHead {
        double a = 0.0;
        double b = 0.0;
        double position = 0.0;
        double low = 0.0;
        double high = 1.0;
        float mix = 0.0f;
        float gain = 1.0f;
    };

    struct LaneBlend {
        std::size_t first = 0u;
        std::size_t second = 0u;
        float firstGain = 1.0f;
        float secondGain = 0.0f;
        float position = 0.0f;
    };

    struct Grain {
        double liveAnchor=0;
        bool active = false;
        std::size_t age = 0u;
        std::size_t duration = 1u;
        double position = 0.0;
        double increment = 0.0;
        double low = 0.0;
        double high = 1.0;
        double seam = 0.0;
        LaneBlend lanes {};
        float gain = 1.0f;
        float envelopeSkew = 0.0f;
        float channelGains[kLaneChannels] { 1.0f, 1.0f };
        GrainWindow window = GrainWindow::bell;
    };

    struct LongGrain {
        double liveAnchor=0;
        bool active = false;
        std::size_t age = 0u;
        std::size_t duration = 1u;
        std::size_t edgeFrames = 1u;
        double position = 0.0;
        double increment = 0.0;
        double low = 0.0;
        double high = 1.0;
        double seam = 0.0;
        LaneBlend lanes {};
        float gain = 1.0f;
        float channelGains[kLaneChannels] { 1.0f, 1.0f };
        LongGrainShape shape = LongGrainShape::plateau;
    };

    struct CutReader {
        double liveAnchor=0;
        std::size_t liveLimitFrames=0;
        bool active = false;
        bool retiring = false;
        std::size_t age = 0u;
        std::size_t retirementAge = 0u;
        std::size_t joinFrames = 1u;
        double position = 0.0;
        double increment = 0.0;
        double low = 0.0;
        double high = 1.0;
        double seam = 0.0;
        std::size_t lane = kNoLane;
        std::size_t gateFrames = 1u;
        float gain = 1.0f;
    };

    struct MotionSegment {
        bool active = false;
        bool retiring = false;
        std::uint32_t age = 0u;
        std::size_t retirementAge = 0u;
        double phase = 0.0;
        double low = 0.0;
        double high = 1.0;
        double increment = 0.0;
        LaneBlend lanes {};
        float gain = 1.0f;
        bool forward = true;
    };

    struct SampleReaderConfig {
        SampleMode mode = SampleMode::forward;
        RegionMode regionMode = RegionMode::transients;
        std::size_t regionCount = 16u;
        std::size_t slice = 0u;
        std::size_t lane = kNoLane;
        bool sliced = false;
        bool overrideRegion = false, absoluteRegion = false;
        float low = 0, high = 1, lead = 0;
        bool modulatedWindow = false;
        float materialPitch = 1.0f;
        Window window {};
    };

    struct WavesetUnit {
        double start = 0.0;
        double end = 1.0;
        float peak = 0.0f;
        float startLevel[2u] {};
        float endLevel[2u] {};
        float startSlope[2u] {}, endSlope[2u] {};
    };

    struct WavesetEdge {
        float value[2u] {}, slope[2u] {};
    };

    struct WavesetControlState {
        std::size_t groupSize = 8u;
        std::size_t repeats = 2u;
        std::size_t stride = 1u;
        WavesetAdvance advance = WavesetAdvance::stretch;
        WavesetDirection direction = WavesetDirection::forward;
        WavesetProcess process = WavesetProcess::repeat;
        WavesetDetail detail = WavesetDetail::raw;
        float processAmount = 0.0f;
        float join = 1.0f;
    };

    struct WavesetReader {
        bool initialized = false;
        bool fallback = false;
        bool pendulumForward = true;
        std::size_t groupSize = 1u;
        std::size_t requestedGroupSize = 1u;
        std::size_t cycleOffset = 0u;
        std::size_t repeatIndex = 0u;
        std::size_t repeats = 2u;
        std::size_t stride = 1u;
        std::size_t processMultiple = 2u;
        float processFraction = 0.0f, omitGain = 1.0f;
        std::size_t referenceChannel = 0u;
        std::size_t strongestUnit = 0u;
        double oscillatorPhase = 0.0;
        double groupCursor = 0.0;
        std::uint32_t randomState = 0x6d2b79f5u;
        float processAmount = 0.0f;
        float join = 1.0f;
        WavesetAdvance advance = WavesetAdvance::stretch;
        WavesetDirection direction = WavesetDirection::forward;
        WavesetProcess process = WavesetProcess::repeat;
        WavesetDetail detail = WavesetDetail::raw;
        LaneBlend lanes {};
        WavesetUnit units[32u] {};
        WavesetUnit adjacentUnit {};
        bool adjacentUnitValid = false;
        std::size_t sourceFrames = 0u;
        float sampleRate = 44100.0f;
        std::uint64_t mapRevision = 0u;
        std::size_t baseUnit = 0u, lowUnit = 0u, highUnit = 0u;
        double windowLow = -1.0, windowHigh = -1.0;
        double phaseIncrement = 0.0;
        float materialPitch = 1.0f;
        double availableCycleSpan = 1.0;
        float endpointJoinFloor = 0.0f, processJoinFloor = 0.0f;
    };

    struct WavesetSeam {
        float offset[2u] {}, slope[2u] {};
        double fraction = 0.0;
        std::size_t remaining = 0u, length = 0u;
    };

    struct WavesetLaneState {
        WavesetReader current {}, tail {};
        WavesetControlState active {};
        std::size_t overlapRemaining = 0u, overlapLength = 0u, waitFrames = 0u;
        WavesetSeam seam {}, tailSeam {};
        Window materialWindow {}, materialTailWindow {};
        float last[2u] {};
        bool atBoundary = false, materialGroupBoundary = false;
    };
    static constexpr std::size_t kNoWavesetUnit = static_cast<std::size_t>(-1);

    static constexpr std::size_t kGrainVoiceCount = 16u;
    static constexpr std::size_t kLongGrainVoiceCount = 4u;
    static constexpr std::size_t kCutRegionCount = 64u;
    static constexpr std::size_t kMotionSegmentLayerCount = 4u;
    static constexpr std::size_t kMotionSegmentSlotCount
        = kMotionSegmentLayerCount * 2u;

    static float clamp(float value, float minimum, float maximum)
    {
        return std::max(minimum, std::min(maximum, value));
    }

    static double clamp(double value, double minimum, double maximum)
    {
        return std::max(minimum, std::min(maximum, value));
    }

    static float clamp01(float value) { return clamp(value, 0.0f, 1.0f); }

    static float smoothStep(float value)
    {
        value = clamp01(value);
        return value * value * (3.0f - 2.0f * value);
    }

    static float smoothBell(double phase)
    {
        phase = clamp(phase, 0.0, 1.0);
        const float edge = static_cast<float>(phase < 0.5
            ? phase * 2.0 : (1.0 - phase) * 2.0);
        return smoothStep(edge);
    }

    // The STM32H7 has native single-precision floating point but software
    // double precision. Keep the audio-rate Motion articulation envelopes on
    // the native float path; source addressing remains double precision.
    static float smoothBell(float phase)
    {
        phase = clamp01(phase);
        const float edge = phase < 0.5f
            ? phase * 2.0f : (1.0f - phase) * 2.0f;
        return smoothStep(edge);
    }

    static double wrapPhase(double phase)
    {
        while (phase >= 1.0) {
            phase -= 1.0;
        }
        while (phase < 0.0) {
            phase += 1.0;
        }
        return phase;
    }

    float randomUnit()
    {
        randomState_ ^= randomState_ << 13u;
        randomState_ ^= randomState_ >> 17u;
        randomState_ ^= randomState_ << 5u;
        if (randomState_ == 0u) {
            randomState_ = 0x6d2b79f5u;
        }
        return static_cast<float>(randomState_ & 0x00ffffffu)
            / static_cast<float>(0x01000000u);
    }

    static float hashUnit(std::uint32_t value)
    {
        value ^= value >> 16u;
        value *= 0x7feb352du;
        value ^= value >> 15u;
        value *= 0x846ca68bu;
        value ^= value >> 16u;
        return static_cast<float>(value & 0x00ffffffu)
            / static_cast<float>(0x01000000u);
    }

    void resetEventReaders()
    {
        for (auto& grain : grains_) {
            grain = {};
        }
        for (auto& grain : longGrains_) {
            grain = {};
        }
        for (auto &voice : formantVoices_) voice.reset();
        resetStochastic();
        resetPulsar();
        spectralVoice_.reset();imprintInitialized_=false;imprintMix_=0;for(auto& event:textureEvents_)event={};textureCountdown_=0;textureStep_=0;textureSeed_=-1;morphSecondaryPosition_=-1;
        grainCountdown_ = 0.0;
        materialGrainStarted_ = false;
        grainSerial_ = 0u;
        grainProcessIndex_ = 0u;
        grainSourcePhase_ = 0.0;
        grainStutterAnchor_ = -1.0;
        grainDoubletPending_ = false;
        grainDoubletPosition_ = 0.0;
        longGrainCountdown_ = 0.0;
        longGrainSerial_ = 0u;
        longGrainSourcePhase_ = 0.0;
        sorterCacheValid_ = false;
        stretchPhase_ = 0.0;
        stretchMix_ = 0.0f;
        cutCurrent_ = {};
        cutTail_ = {};
        cutHasSelection_ = false;
        cutSelectedLane_ = cutAnchorLane_ = kNoLane;
        cutLaneStep_ = cutLaneCuts_ = 0u;
        cutLaneBase_ = cutLanePressure_ = -1;
        cutOverrideValid_ = false;
        cutCountdown_ = 0.0;
        materialCutStarted_ = false;
        cutStep_ = 0u;
        cutWalkRegion_ = 0u;
        cutRepeatIndex_ = 0u;
        cutRepeatedRegion_ = 0u;
        cutSwingPhase_ = false;
        cutWarpBeat_ = 0;
        glitchSourceHeads_={};glitchSourceCountdown_=0;
        glitchMaterialSource_ = glitchTailMaterialSource_ = {};
        materialGlitchStarted_ = false;
        glitchWriteIndex_ = 0u;
        glitchHistoryFrames_ = 0u;
        glitchReadStart_ = 0u;
        glitchSliceFrames_ = 0u;
        glitchRepeatIndex_ = 0u;
        glitchRepeatLimit_ = 0u;
        glitchStep_ = 0u;
        glitchCycle_ = 0u;
        glitchCountdown_ = 0.0;
        glitchReadPhase_ = 0.0;
        glitchReadIncrement_ = 1.0;
        glitchActive_ = false;
        glitchTailActive_ = false;
        glitchTailAge_ = 0u;
        glitchControlInitialized_ = false;
        for (auto& state : wavesetLanes_) state = {};
        wavesetDisplayLane_ = 0u;
        wavesetPitchInitialized_ = false;
        waveset_ = {};
        wavesetOverlapFrom_ = {};
        wavesetActiveControls_ = {};
        wavesetControlsPending_ = false;
        wavesetOverlapRemaining_ = 0u;
        for (auto& segment : motionSegments_) {
            segment = {};
        }
        motionSegmentAge_ = 0u;
        motionEventPhase_ = 0.0;
        motionEventRepeatIndex_ = 0u;
        motionEventBasePosition_ = 0.5;
        motionEventRateScale_ = 1.0f;
        motionEventStarted_ = false;
        motionPacketEvent_ = false;
        motionTurnEvent_ = false;
        motionPathForward_ = true;
        motionRandomCycle_ = 0u;
        sampleDone_ = false;
        sampleConfigInitialized_ = false;
        sampleConfigPending_ = false;
        sampleTransitionRemaining_ = 0u;
        sampleEditRemaining_ = 0u;
        randomState_ = 0x51f15e5du;
        currentMotionSound_ = MotionSound::continuous;
        pendingMotionSound_ = MotionSound::continuous;
        motionSoundChangePending_ = false;
        motionSoundTransitionRemaining_ = 0u;
        motionInnerPhase_ = 0.0;
        motionOuterPhase_ = 0.5;
        motionSoundPhaseIncrement_ = 0.0f;
        motionSoundPhaseIncrementTarget_ = 0.0f;
        motionMotorPhaseIncrement_ = 0.0f;
        motionMotorPhaseIncrementTarget_ = 0.0f;
        motionPacketDuty_ = 0.65f;
        motionPacketDutyTarget_ = 0.65f;
        motionMotorSymmetry_ = 0.5f;
        motionMotorSymmetryTarget_ = 0.5f;
        motionTravel_ = 1.0f;
        motionTravelTarget_ = 1.0f;
        motionJitter_ = 0.0f;
        motionJitterTarget_ = 0.0f;
        motionMotorShape_ = motionShapeTo_ = motionShapeTarget_ = MotorShape::rounded;
        motionShapeRemaining_ = 0u;
        motionInnerRateScale_ = 1.0f;
        motionSeed_ = 1u;
        pendingMotionSeed_ = 1u;
        motionSeedPending_ = false;
        motionSeedTransitionRemaining_ = 0u;
        motionControlsInitialized_ = false;
        motionEnvelope_ = 1.0f;
    }

    void activateLaneRecording()
    {
        if (!recording_ || recordingLane_ >= kStackLanes
            || recordWriteActive_) {
            return;
        }

        const std::size_t lane = recordingLane_;
        laneFrames_[lane] = 0u;
        if (referenceLane_ >= kStackLanes || referenceLane_ == lane
            || laneFrames_[referenceLane_] == 0u) {
            referenceLane_ = kNoLane;
            for (std::size_t candidate = 0u;
                 candidate < kStackLanes;
                 ++candidate) {
                if (laneFrames_[candidate] != 0u) {
                    referenceLane_ = candidate;
                    break;
                }
            }
        }

        if (referenceLane_ < kStackLanes) {
            sourceFrames_ = laneFrames_[referenceLane_];
            sourceSampleRate_ = laneSampleRates_[referenceLane_];
            playing_ = sourceFrames_ != 0u;
        } else {
            sourceFrames_ = 0u;
            sourceSampleRate_ = outputSampleRate_;
            playing_ = false;
        }
        sourceChannels_ = kLaneChannels;
        updateLanePositionScales();
        laneWeightsInitialized_ = false;
        windowInitialized_ = false;
        eventWindowInitialized_ = false;
        movingCenterInitialized_ = false;
        lastControlLocus_ = -1.0f;
        resetEventReaders();
        recordWriteActive_ = true;
    }

    void refreshStackAfterLaneChange()
    {
        if (referenceLane_ >= kStackLanes
            || laneFrames_[referenceLane_] == 0u) {
            referenceLane_ = kNoLane;
            for (std::size_t candidate = 0u;
                 candidate < kStackLanes;
                 ++candidate) {
                if (laneFrames_[candidate] != 0u) {
                    referenceLane_ = candidate;
                    break;
                }
            }
        }

        if (referenceLane_ < kStackLanes) {
            sourceFrames_ = laneFrames_[referenceLane_];
            sourceSampleRate_ = laneSampleRates_[referenceLane_];
            playing_ = sourceFrames_ != 0u;
        } else {
            sourceFrames_ = 0u;
            sourceSampleRate_ = outputSampleRate_;
            playing_ = false;
        }
        sourceChannels_ = kLaneChannels;
        stackMode_ = true;
        updateLanePositionScales();
        laneWeightsInitialized_ = false;
        windowInitialized_ = false;
        eventWindowInitialized_ = false;
        movingCenterInitialized_ = false;
        lastControlLocus_ = -1.0f;
        resetEventReaders();
    }

    void completeLaneTransition()
    {
        if(sourceScopeActive_){sourceLaneTransitionPending_=true;return;}
        if (transitionLane_ >= kStackLanes) {
            laneTransition_ = LaneTransition::none;
            return;
        }

        if (laneTransition_ == LaneTransition::remove) {
            laneFrames_[transitionLane_] = 0u;
            laneSampleRates_[transitionLane_] = outputSampleRate_;
            clearLaneRegions(transitionLane_);
            refreshStackAfterLaneChange();
        } else if (laneTransition_ == LaneTransition::adopt) {
            const bool hadPlayback = playing_ && sourceFrames_ != 0u;
            laneFrames_[transitionLane_] = transitionFrames_;
            laneSampleRates_[transitionLane_] = transitionSampleRate_;
            if (referenceLane_ >= kStackLanes
                || laneFrames_[referenceLane_] == 0u) {
                referenceLane_ = transitionLane_;
            }
            refreshStackAfterLaneChange();
            if (!hadPlayback) {
                phase_ = 0.0;
                displayPosition_ = 0.0;
            }
        }
        laneTransition_ = LaneTransition::none;
        transitionLane_ = kNoLane;
        transitionFrames_ = 0u;
    }

    float recordTransitionGain()
    {
        if (recordTransitionRemaining_ == 0u) {
            return 1.0f;
        }
        if (recordTransitionRemaining_ == recordTransitionFrames_) {
            if (laneTransition_ == LaneTransition::none) {
                activateLaneRecording();
            } else {
                completeLaneTransition();
            }
        }
        if (recordTransitionRemaining_ > recordTransitionFrames_) {
            return smoothStep(static_cast<float>(
                recordTransitionRemaining_ - recordTransitionFrames_)
                / static_cast<float>(recordTransitionFrames_));
        }
        return smoothStep(1.0f
            - static_cast<float>(recordTransitionRemaining_)
                / static_cast<float>(recordTransitionFrames_));
    }

    void advanceRecordTransition()
    {
        if (recordTransitionRemaining_ != 0u) {
            --recordTransitionRemaining_;
        }
    }

    void recordFrame(float left, float right)
    {
        const std::size_t recordCapacity = recordingLane_ < kStackLanes
            ? laneCapacityFrames_ : capacityFrames_;
        if (recordFrames_ < recordCapacity) {
            if (recordingLane_ < kStackLanes) {
                left = std::isfinite(left) ? left : 0.0f;
                right = std::isfinite(right) ? right : 0.0f;
                const float inputPeak = std::max(
                    std::abs(left), std::abs(right));
                recordPeak_ = std::max(recordPeak_, inputPeak);
                recordMeterPeak_ = std::max(
                    inputPeak, recordMeterPeak_ * recordMeterRelease_);
                left *= recordInputGain_;
                right *= recordInputGain_;
                const float storedPeak = std::max(
                    std::abs(left), std::abs(right));
                constexpr float captureCeiling = 0.8912509381337456f;
                const float targetGain = storedPeak > captureCeiling
                    ? captureCeiling / storedPeak : 1.0f;
                if (targetGain < 1.0f) {
                    recordLimiterGain_ = std::min(
                        recordLimiterGain_, targetGain);
                    recordLimited_ = true;
                } else {
                    recordLimiterGain_ += (1.0f - recordLimiterGain_)
                        * recordLimiterRelease_;
                }
                left *= recordLimiterGain_;
                right *= recordLimiterGain_;
                writableLane(recordingLane_, 0u)[recordFrames_] = left;
                writableLane(recordingLane_, 1u)[recordFrames_] = right;
            } else {
                storage_[0u][recordFrames_] = left;
                if (recordChannels_ > 1u) {
                    storage_[1u][recordFrames_] = right;
                }
            }
            ++recordFrames_;
        }
        if (recordFrames_ >= recordCapacity) {
            endRecording();
        }
    }

    void recordInputFrame(const float* const* input, std::size_t frame)
    {
        if (recordFrames_ < capacityFrames_) {
            for (std::size_t channel = 0u;
                 channel < recordChannels_;
                 ++channel) {
                storage_[channel][recordFrames_] = input[channel][frame];
            }
            ++recordFrames_;
        }
        if (recordFrames_ >= capacityFrames_) {
            endRecording();
        }
    }

    void resetPlaybackForAlgorithm()
    {
        tableInstrument_.reset();scannedInstrument_.reset();fmInstrument_.reset();noiseInstrument_.reset();partialsInstrument_.reset();resonInstrument_.reset();lowformInstrument_.reset();boreInstrument_.reset();
        noteStartPending_=true;
        phase_ = 0.0;
        windowFadeRemaining_ = 0u;
        windowInitialized_ = false;
        eventWindowInitialized_ = false;
        movingCenterInitialized_ = false;
        lastControlLocus_ = -1.0f;
        laneWeightsInitialized_ = false;
        resetEventReaders();
    }

    void requestAlgorithm(PlaybackAlgorithm algorithm)
    {
        requestedAlgorithm_ = algorithm;
        // A destination already audible in a transition is immutable. Finish
        // its complete envelope before applying the newest request.
        if (algorithmFadeRemaining_ == 0u && algorithm != currentAlgorithm_) {
            pendingAlgorithm_ = algorithm;
            algorithmFadeRemaining_ = algorithmFadeFrames_ * 2u;
        }
    }

    float algorithmTransitionGain()
    {
        if (algorithmFadeRemaining_ == 0u) {
            return 1.0f;
        }
        if (algorithmFadeRemaining_ == algorithmFadeFrames_) {
            currentAlgorithm_ = pendingAlgorithm_;
            resetPlaybackForAlgorithm();
        }
        if (algorithmFadeRemaining_ > algorithmFadeFrames_) {
            return smoothStep(static_cast<float>(
                algorithmFadeRemaining_ - algorithmFadeFrames_)
                / static_cast<float>(algorithmFadeFrames_));
        }
        return smoothStep(1.0f - static_cast<float>(algorithmFadeRemaining_)
            / static_cast<float>(algorithmFadeFrames_));
    }

    void advanceAlgorithmTransition()
    {
        if (algorithmFadeRemaining_ != 0u && --algorithmFadeRemaining_ == 0u)
            requestAlgorithm(requestedAlgorithm_);
    }

    float retriggerTransitionGain()
    {
        if (retriggerTransitionRemaining_ == 0u) {
            return 1.0f;
        }
        if (retriggerTransitionRemaining_ == retriggerTransitionFrames_) {
            // Move every continuous or event reader only when the outgoing
            // signal has reached silence. The second half then reveals the
            // new loop start without interpolating from a held DC sample.
            if (seekPending_) {
                phase_ = pendingSeekPhase_;
                resetEventReaders();
                sampleDone_ = false;
                seekPending_ = false;
            } else {
                // A true note retrigger restarts every reader and stack phase,
                // but resetReader() also clears this transition. Preserve its
                // midpoint so the new start is faded back in.
                const std::size_t transition = retriggerTransitionRemaining_;
                resetReader();
                retriggerTransitionRemaining_ = transition;
            }
        }
        if (retriggerTransitionRemaining_ > retriggerTransitionFrames_) {
            return smoothStep(static_cast<float>(
                retriggerTransitionRemaining_ - retriggerTransitionFrames_)
                / static_cast<float>(retriggerTransitionFrames_));
        }
        return smoothStep(1.0f
            - static_cast<float>(retriggerTransitionRemaining_)
                / static_cast<float>(retriggerTransitionFrames_));
    }

    void advanceRetriggerTransition()
    {
        if (retriggerTransitionRemaining_ != 0u) {
            --retriggerTransitionRemaining_;
        }
    }

    void resetReader()
    {
        sourceTravel_.reset();
        tableInstrument_.reset();scannedInstrument_.reset();fmInstrument_.reset();noiseInstrument_.reset();partialsInstrument_.reset();resonInstrument_.reset();lowformInstrument_.reset();boreInstrument_.reset();
        noteStartPending_=true;
        phase_ = 0.0;
        lanePhase_ = 0.0f;
        lanePhaseIncrement_ = 0.0f;
        laneFrozenPhase_ = 0.0f;
        laneScanPaused_ = false;
        speed_ = 1.0f;
        displayPosition_ = 0.0;
        fieldLow_ = 0.0;
        fieldHigh_ = static_cast<double>(sourceFrames_);
        windowFadeRemaining_ = 0u;
        retriggerFadeRemaining_ = 0u;
        retriggerTransitionRemaining_ = 0u;
        pendingSeekPhase_ = 0.0;
        seekPending_ = false;
        windowInitialized_ = false;
        eventWindowInitialized_ = false;
        movingCenterInitialized_ = false;
        lastControlLocus_ = -1.0f;
        laneWeightsInitialized_ = false;
        resetEventReaders();
        for (std::size_t channel = 0u; channel < kChannels; ++channel) {
            laneWeights_[channel] = 0.0f;
            laneWeightTargets_[channel] = 0.0f;
        }
    }

    Window controlWindow(const Controls& controls) const
    {
        const double frames = static_cast<double>(sourceFrames_);
        if (!(frames > 1.0)) {
            return { 0.0, std::max(1.0, frames) };
        }
        const double minimumWidth = std::min(frames, 4.0);
        const double width = clamp(
            static_cast<double>(clamp01(controls.field)) * frames,
            minimumWidth, frames);
        const double half = width * 0.5;
        const double center = clamp(
            static_cast<double>(clamp01(controls.locus)) * frames,
            half, frames - half);
        return { center - half, center + half };
    }

    Window materialWindow(const Controls& c) const
    {
        return materialWindow(c, c.materialSource.current());
    }

    Window materialWindow(const Controls& c, const s3g_thru_material::Cell& cell) const
    {
        const double span = (double(cell.end) - cell.start) * sourceFrames_;
        const double width = clamp(double(clamp01(c.field)) * span, std::min(4., span), span);
        const double local = clamp(double(clamp01(c.locus)) * span, width * .5, span - width * .5);
        const double low = double(cell.start) * sourceFrames_ + local - width * .5;
        return {low, low + width};
    }

    Window currentEventWindow(const Controls& c)
    {
        if (!c.materialSource) return smoothEventWindow(c);
        c.materialSource.select(false);
        return materialWindow(c);
    }

    Window smoothEventWindow(const Controls& controls)
    {
        const Window target = controlWindow(controls);
        if (!eventWindowInitialized_) {
            eventWindow_ = target;
            eventWindowInitialized_ = true;
        } else {
            eventWindow_.low += static_cast<double>(eventWindowSlew_)
                * (target.low - eventWindow_.low);
            eventWindow_.high += static_cast<double>(eventWindowSlew_)
                * (target.high - eventWindow_.high);
        }
        return eventWindow_;
    }

    Window requestedWindow(const Controls& controls) const
    {
        Window window = controlWindow(controls);
        if (controls.motion != MotionMode::movingLoop) {
            return window;
        }
        const double frames = static_cast<double>(sourceFrames_);
        const double width = window.high - window.low;
        const double half = width * 0.5;
        const double center = clamp(movingCenterTarget_, half, frames - half);
        return { center - half, center + half };
    }

    void updateMovingControl(const Controls& controls)
    {
        requestedMode_ = controls.motion;
        if (controls.motion != MotionMode::movingLoop || sourceFrames_ == 0u) {
            movingCenterInitialized_ = false;
            lastControlLocus_ = clamp01(controls.locus);
            return;
        }

        const float locus = clamp01(controls.locus);
        if (!movingCenterInitialized_
            || std::abs(locus - lastControlLocus_) >= 0.005f) {
            movingCenterTarget_ = static_cast<double>(locus)
                * static_cast<double>(sourceFrames_);
            movingCenterInitialized_ = true;
            lastControlLocus_ = locus;
        }
    }

    void stepMovingLoop(double width, float normalizedStep)
    {
        const double frames = static_cast<double>(sourceFrames_);
        width = clamp(width, std::min(4.0, frames), frames);
        const double half = width * 0.5;
        const double minimum = half;
        const double maximum = frames - half;
        const double range = maximum - minimum;
        if (!(range > 1.0)) {
            movingCenterTarget_ = frames * 0.5;
            return;
        }

        const double step = std::max(1.0,
            static_cast<double>(sourceFrames_)
                * static_cast<double>(clamp01(normalizedStep)));
        double offset = std::fmod(
            movingCenterTarget_ + step - minimum, range);
        if (offset < 0.0) {
            offset += range;
        }
        movingCenterTarget_ = minimum + offset;
    }

    void beginWindowFadeIfNeeded(const Window& requested, MotionMode mode)
    {
        if (!windowInitialized_) {
            currentWindow_ = requested;
            currentMode_ = mode;
            fromWindow_ = requested;
            toWindow_ = requested;
            fromMode_ = mode;
            toMode_ = mode;
            windowInitialized_ = true;
            fieldLow_ = requested.low;
            fieldHigh_ = requested.high;
            return;
        }
        if (windowFadeRemaining_ != 0u) {
            return;
        }
        const double deadband = std::max(1.0,
            static_cast<double>(sourceFrames_) * 0.0005);
        if (mode == currentMode_
            && std::abs(requested.low - currentWindow_.low) < deadband
            && std::abs(requested.high - currentWindow_.high) < deadband) {
            return;
        }

        fromWindow_ = currentWindow_;
        fromMode_ = currentMode_;
        toWindow_ = requested;
        toMode_ = mode;
        windowFadeRemaining_ = windowFadeFrames_;
    }

    void followStretchWindow(const Window& requested, MotionMode mode)
    {
        if (!windowInitialized_) {
            currentWindow_ = requested;
            currentMode_ = mode;
            fromWindow_ = requested;
            toWindow_ = requested;
            fromMode_ = mode;
            toMode_ = mode;
            windowInitialized_ = true;
            fieldLow_ = requested.low;
            fieldHigh_ = requested.high;
            return;
        }
        if (windowFadeRemaining_ != 0u) {
            // Mode changes retain the old/new render crossfade, but the target
            // window follows the smoothed knobs so it cannot jump at the end.
            toWindow_ = requested;
            // Preserve the audible destination mode until the fade finishes.
            return;
        }
        if (mode != currentMode_) {
            fromWindow_ = currentWindow_;
            fromMode_ = currentMode_;
            toWindow_ = requested;
            toMode_ = mode;
            windowFadeRemaining_ = windowFadeFrames_;
            return;
        }
        // Live Start/End motion is already one-pole smoothed. Following it
        // directly avoids doubling the expensive stretch renderer for every
        // small analog-knob update.
        currentWindow_ = requested;
        fromWindow_ = requested;
        toWindow_ = requested;
    }

    double joinFrames(const Window& window, float join) const
    {
        const double width = std::max(1.0, window.high - window.low);
        if (width < 8.0) {
            return 0.0;
        }
        const double maximum = std::max(0.0, std::min(width * 0.08,
            static_cast<double>(sourceSampleRate_) * 0.020));
        const double safety = std::min(maximum,
            static_cast<double>(safetyFadeFrames_)
                * static_cast<double>(sourceSampleRate_)
                / static_cast<double>(outputSampleRate_));
        return std::max(safety,
            maximum * static_cast<double>(clamp01(join)));
    }

    double pathFrames(const Window& window, MotionMode mode, float join) const
    {
        const double width = std::max(1.0, window.high - window.low);
        if (mode == MotionMode::forward || mode == MotionMode::reverse
            || mode == MotionMode::movingLoop) {
            return std::max(1.0, width - joinFrames(window, join));
        }
        return std::max(1.0, width * 2.0);
    }

    bool motionTrajectoryForward(MotionMode mode, double phase) const
    {
        phase = wrapPhase(phase);
        if (mode == MotionMode::reverse) return false;
        if (mode == MotionMode::hover || mode == MotionMode::roundTrip
            || mode == MotionMode::mirror) {
            return phase < 0.5;
        }
        if (mode == MotionMode::zigzag) {
            if (motionTravel_ <= 1.0e-6f) return true;
            // Fixed temporal thirds keep direction stable while Travel and
            // Jitter move the targets. Distance-derived boundaries crossed
            // the current phase during a live edit and could jump between
            // path segments even though the controls themselves were slewed.
            return phase < (1.0 / 3.0) || phase >= (2.0 / 3.0);
        }
        if (mode == MotionMode::drunk) {
            if (motionTravel_ <= 1.0e-6f) return true;
            constexpr std::size_t segmentCount = 8u;
            const std::size_t segment = std::min<std::size_t>(
                static_cast<std::size_t>(phase
                    * static_cast<double>(segmentCount)),
                segmentCount - 1u);
            const std::uint32_t globalSegment = motionRandomCycle_
                * static_cast<std::uint32_t>(segmentCount)
                + static_cast<std::uint32_t>(segment);
            const float from = hashUnit(
                motionSeed_ + globalSegment + 0x45d9f3bu);
            const float to = hashUnit(
                motionSeed_ + globalSegment + 1u + 0x45d9f3bu);
            return to >= from;
        }
        return true;
    }

    double zigzagPosition(const Window& window,
                          double phase,
                          std::uint32_t cycle) const
    {
        const std::uint32_t cycleSeed = motionSeed_
            + cycle * 0x9e3779b9u;
        const double reach = 0.5 * static_cast<double>(motionTravel_);
        const double highTarget = 0.5 + reach * (1.0
            - static_cast<double>(motionJitter_) * 0.8
                * hashUnit(cycleSeed + 0x7f4a7c15u));
        const double lowTarget = 0.5 - reach * (1.0
            - static_cast<double>(motionJitter_) * 0.8
                * hashUnit(cycleSeed + 0x94d049bbu));
        constexpr double firstBoundary = 1.0 / 3.0;
        constexpr double secondBoundary = 2.0 / 3.0;
        double from = 0.0;
        double to = highTarget;
        double local = phase / firstBoundary;
        if (phase >= secondBoundary) {
            from = lowTarget;
            to = 1.0;
            local = (phase - secondBoundary) / (1.0 - secondBoundary);
        } else if (phase >= firstBoundary) {
            from = highTarget;
            to = lowTarget;
            local = (phase - firstBoundary)
                / (secondBoundary - firstBoundary);
        }
        const double shaped = from + (to - from)
            * static_cast<double>(smoothStep(static_cast<float>(local)));
        return window.low + shaped * std::max(1.0, window.high - window.low);
    }

    ReadHead makeReadHead(const Window& window,
                          MotionMode mode,
                          double phase,
                          float join) const
    {
        ReadHead result;
        result.low = window.low;
        result.high = window.high;
        const double width = std::max(1.0, window.high - window.low);

        if (mode == MotionMode::hover) {
            // A globally eased out-and-back path retains Hover's long pauses
            // at the field edges without an audio-rate trigonometric call.
            const float palindrome = static_cast<float>(phase < 0.5
                ? phase * 2.0 : 2.0 - phase * 2.0);
            result.a = window.low
                + static_cast<double>(smoothStep(palindrome)) * width;
            result.b = result.a;
            result.position = result.a;
            return result;
        }
        if (mode == MotionMode::roundTrip || mode == MotionMode::mirror) {
            // Retain the constant-speed palindrome over almost the entire
            // field, easing only the final 5 ms at each reversal. This avoids
            // the triangular path's one-sample velocity flip without turning
            // Round Trip into the globally slowed Hover trajectory.
            double palindrome = phase < 0.5
                ? phase * 2.0 : 2.0 - phase * 2.0;
            const double turnFrames = std::min(
                width * 0.05,
                static_cast<double>(sourceSampleRate_) * 0.005);
            const double margin = clamp(turnFrames / width, 0.0, 0.05);
            if (margin > 0.0 && palindrome < margin) {
                const double x = palindrome / margin;
                palindrome = margin * x * x * (2.0 - x);
            } else if (margin > 0.0 && palindrome > 1.0 - margin) {
                const double x = (1.0 - palindrome) / margin;
                palindrome = 1.0 - margin * x * x * (2.0 - x);
            }
            result.a = window.low + palindrome * width;
            result.b = result.a;
            result.position = result.a;
            if (mode == MotionMode::mirror) {
                const float polarity = phase < 0.5 ? 1.0f : -1.0f;
                // Reuse half the already-computed turn margin. The previous
                // double-precision sine here caused short CPU overruns at
                // every polarity reversal on the Cortex-M7. A smoothstep
                // reaches the same zero-gain boundary without libm work.
                const float transition = std::max(
                    static_cast<float>(margin) * 0.5f,
                    clamp01(join) * 0.04f);
                const float distance = static_cast<float>(std::min({
                    phase,
                    std::abs(phase - 0.5),
                    1.0 - phase,
                }));
                if (distance < transition) {
                    result.gain = polarity
                        * smoothStep(distance / transition);
                } else {
                    result.gain = polarity;
                }
            }
            return result;
        }
        if (mode == MotionMode::zigzag) {
            result.a = zigzagPosition(window, phase, motionRandomCycle_);
            result.b = result.a;
            result.position = result.a;
            const double transition = clamp(
                std::max(joinFrames(window, join) / width,
                    std::abs(lastMotionPhaseIncrement_)
                        * static_cast<double>(safetyFadeFrames_)),
                1.0 / width, 0.45);
            if (phase >= 1.0 - transition) {
                const double local = clamp(
                    (phase - (1.0 - transition)) / transition,
                    0.0, 1.0);
                result.b = zigzagPosition(
                    window, local * transition, motionRandomCycle_ + 1u);
                result.mix = smoothStep(static_cast<float>(local));
                result.position = result.a
                    + (result.b - result.a) * result.mix;
            }
            return result;
        }
        if (mode == MotionMode::drunk) {
            constexpr std::size_t segmentCount = 8u;
            const double scaled = phase * static_cast<double>(segmentCount);
            const std::size_t segment = std::min<std::size_t>(
                static_cast<std::size_t>(scaled), segmentCount - 1u);
            const float local = static_cast<float>(scaled
                - static_cast<double>(segment));
            const std::uint32_t globalSegment = motionRandomCycle_
                * static_cast<std::uint32_t>(segmentCount)
                + static_cast<std::uint32_t>(segment);
            const float fromRandom = hashUnit(
                motionSeed_ + globalSegment + 0x45d9f3bu);
            const float toRandom = hashUnit(
                motionSeed_ + globalSegment + 1u + 0x45d9f3bu);
            const float center = 0.5f;
            const float from = center
                + (fromRandom - center) * motionTravel_;
            const float to = center + (toRandom - center) * motionTravel_;
            const float jitter = (hashUnit(motionSeed_ + globalSegment
                + 0x27d4eb2du) - 0.5f) * motionJitter_ * 0.24f;
            const float shaped = smoothStep(clamp01(local + jitter));
            result.a = window.low + static_cast<double>(
                clamp01(from + (to - from) * shaped)) * width;
            result.b = result.a;
            result.position = result.a;
            return result;
        }

        const double crossfade = joinFrames(window, join);
        const double cycle = std::max(1.0, width - crossfade);
        const double travel = phase * cycle;
        const bool reverse = mode == MotionMode::reverse;
        result.a = reverse
            ? window.high - crossfade - travel
            : window.low + crossfade + travel;
        result.b = result.a;
        result.position = result.a;

        if (crossfade > 0.0 && travel >= width - 2.0 * crossfade) {
            const double local = clamp(
                (travel - (width - 2.0 * crossfade)) / crossfade,
                0.0, 1.0);
            result.b = reverse
                ? window.high - local * crossfade
                : window.low + local * crossfade;
            result.mix = smoothStep(static_cast<float>(local));
            result.position = result.a + (result.b - result.a) * result.mix;
        }
        return result;
    }

    static float interpolatedSample(const float* data,
                                    std::size_t frames,
                                    double position)
    {
        if (!data || frames == 0u) return 0.0f;
        position = clamp(position, 0.0,
            static_cast<double>(frames - 1u));
        const std::size_t first = static_cast<std::size_t>(position);
        const std::size_t previous = first == 0u ? 0u : first - 1u;
        const std::size_t second = std::min(first + 1u, frames - 1u);
        const std::size_t third = std::min(first + 2u, frames - 1u);
        const float phase = static_cast<float>(
            position - static_cast<double>(first));
        const float y0 = data[previous];
        const float y1 = data[first];
        const float y2 = data[second];
        const float y3 = data[third];
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        const float value = ((c3 * phase + c2) * phase + c1) * phase + y1;
        // Bound the Hermite curve to its adjacent samples. This preserves the
        // smoother fractional read without creating new inter-sample peaks.
        return clamp(value, std::min(y1, y2), std::max(y1, y2));
    }

    float sampleAt(std::size_t sourceChannel, double position) const
    {
        return interpolatedSample(
            storage_[sourceChannel], sourceFrames_, position);
    }

    float readHead(std::size_t sourceChannel, const ReadHead& head) const
    {
        const float a = sampleAt(sourceChannel, head.a);
        if (head.mix <= 0.0f) {
            return a * head.gain;
        }
        return (a + (sampleAt(sourceChannel, head.b) - a) * head.mix)
            * head.gain;
    }

    float sampleLaneAt(std::size_t lane,
                       std::size_t channel,
                       double referencePosition) const
    {
        if(liveView_)return liveView_.sample(int(channel&1),liveView_.anchor+referencePosition);
        if (lane >= kStackLanes || channel >= kLaneChannels
            || laneFrames_[lane] == 0u
            || sourceFrames_ == 0u) {
            return 0.0f;
        }
        const double position = clamp(referencePosition
                * lanePositionScales_[lane],
            0.0, static_cast<double>(laneFrames_[lane] - 1u));
        return interpolatedSample(
            laneData(lane, channel), laneFrames_[lane], position);
    }

    float readLaneHead(std::size_t lane,
                       std::size_t channel,
                       const ReadHead& head) const
    {
        const float a = sampleLaneAt(lane, channel, head.a);
        if (head.mix <= 0.0f) {
            return a * head.gain;
        }
        return (a + (sampleLaneAt(lane, channel, head.b) - a) * head.mix)
            * head.gain;
    }

    void updateLanePositionScales()
    {
        const double referenceRange = sourceFrames_ > 1u
            ? static_cast<double>(sourceFrames_ - 1u) : 1.0;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            lanePositionScales_[lane] = laneFrames_[lane] > 1u
                ? static_cast<double>(laneFrames_[lane] - 1u) / referenceRange
                : 0.0;
        }
    }

    LaneBlend makeLaneBlend(float phase, const Controls& controls) const
    {
        LaneBlend result;
        phase += clamp(controls.lanePathOffset, 0.0f, 1.0f);
        while (phase >= 1.0f) {
            phase -= 1.0f;
        }
        while (phase < 0.0f) {
            phase += 1.0f;
        }
        if(controls.lanePath!=LanePath::custom) {
        const float skew = clamp(controls.lanePathSkew, 0.02f, 0.98f);
        phase = phase < skew
            ? 0.5f * phase / skew
            : 0.5f + 0.5f * (phase - skew) / (1.0f - skew);
        const float curve = clamp(controls.lanePathCurve, -1.0f, 1.0f);
        if (curve > 0.0f) {
            phase = phase + (phase * phase - phase) * curve;
        } else if (curve < 0.0f) {
            const float inverse = 1.0f - (1.0f - phase) * (1.0f - phase);
            phase = phase + (inverse - phase) * -curve;
        }
        }
        float unit = phase;
        switch (controls.lanePath) {
            case LanePath::custom:
                unit=controls.stackPath.evaluate(phase);
                break;
            case LanePath::up:
                unit = 1.0f - phase;
                break;
            case LanePath::triangle:
                unit = 1.0f - std::abs(2.0f * phase - 1.0f);
                break;
            case LanePath::sine:
                // Smooth triangle: cosine-like zero-slope turns without a
                // transcendental call at control-block rate.
                unit = smoothStep(
                    1.0f - std::abs(2.0f * phase - 1.0f));
                break;
            case LanePath::stepsDown:
                unit = static_cast<float>(std::min(3,
                    static_cast<int>(std::floor(phase * 4.0f)))) / 3.0f;
                break;
            case LanePath::stepsUp:
                unit = 1.0f - static_cast<float>(std::min(3,
                    static_cast<int>(std::floor(phase * 4.0f)))) / 3.0f;
                break;
            case LanePath::manual:
                unit = clamp01((controls.manualLane - controls.stackFirstLane)
                    / std::max(1.0f, controls.stackLastLane - controls.stackFirstLane));
                break;
            case LanePath::random: {
                const std::uint32_t step = static_cast<std::uint32_t>(
                    std::floor(phase * 16.0f));
                unit = hashUnit(step + 0x9e3779b9u);
                break;
            }
            case LanePath::down:
                break;
        }
        if(controls.lanePath!=LanePath::custom) switch (controls.lanePathShape) {
            case LanePathShape::smooth:
                unit = smoothStep(unit);
                break;
            case LanePathShape::exponential:
                unit *= unit;
                break;
            case LanePathShape::plateau: {
                const float stepped = std::floor(unit * 4.0f) / 3.0f;
                unit = clamp01(stepped);
                break;
            }
            case LanePathShape::linear:
                break;
        }
        result.position = controls.stackFirstLane
            + unit * (controls.stackLastLane - controls.stackFirstLane);
        if(controls.performanceLaneFixed>=0) result.position=clamp(controls.performanceLaneFixed,controls.stackFirstLane,controls.stackLastLane);
        result.position+=(clamp(controls.performanceLanePosition,controls.stackFirstLane,controls.stackLastLane)-result.position)
            *clamp01(controls.performanceLaneAmount);

        int lower = -1;
        int upper = -1;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            if ((laneFrames_[lane] == 0u && !sourceFree(controls.algorithm))
                || (sourceFree(controls.algorithm) && (float(lane)<controls.stackFirstLane||float(lane)>controls.stackLastLane))) {
                continue;
            }
            if (static_cast<float>(lane) <= result.position) {
                lower = static_cast<int>(lane);
            }
            if (upper < 0 && static_cast<float>(lane) >= result.position) {
                upper = static_cast<int>(lane);
            }
        }
        if (lower < 0) {
            lower = upper;
        }
        if (upper < 0) {
            upper = lower;
        }
        if (lower < 0 || upper < 0) {
            return result;
        }

        result.first = static_cast<std::size_t>(lower);
        result.second = static_cast<std::size_t>(upper);
        if (lower == upper || controls.laneBlend == LaneBlendMode::jump) {
            if (controls.laneBlend == LaneBlendMode::jump && lower != upper) {
                const bool chooseUpper = result.position
                    >= 0.5f * static_cast<float>(lower + upper);
                result.first = chooseUpper
                    ? static_cast<std::size_t>(upper)
                    : static_cast<std::size_t>(lower);
                result.second = result.first;
                result.position = static_cast<float>(result.first);
            }
            return result;
        }
        const float mix = smoothStep(clamp01(
            (result.position - static_cast<float>(lower))
                / static_cast<float>(upper - lower)));
        result.firstGain = 1.0f - mix;
        result.secondGain = mix;
        return result;
    }

    LaneBlend makeNaturalEventLaneBlend(float phase, const Controls& controls) const
    {
        if (controls.materialSource) {
            const auto lane = std::size_t(controls.sampleLane);
            return {lane, lane, 1.f, 0.f};
        }
        Controls natural=controls;
        natural.performanceLaneFixed=-1;
        natural.performanceLaneAmount=0;
        return makeLaneBlend(phase,natural);
    }

    void prepareLaneScanBlock(const Controls& controls, std::size_t frames)
    {
        performanceEventTarget_=controls.performanceLaneFixed>=0 || (controls.lanePath==LanePath::manual || controls.lanePath==LanePath::custom) ? 1.0f
            : clamp01(controls.performanceLaneAmount);
        if ((!stackMode_ && !sourceFree(currentAlgorithm_)) || currentAlgorithm_ == PlaybackAlgorithm::cutups) {
            lanePhaseIncrement_ = 0.0f;
            return;
        }
        const float phaseOffset = clamp(controls.lanePhaseOffset, 0.0f, 1.0f);
        if (controls.laneScanPaused && controls.lanePhaseOverride) {
            laneFrozenPhase_ = clamp01(controls.lanePhaseOverrideValue);
            lanePhase_ = laneFrozenPhase_ - phaseOffset;
            while (lanePhase_ >= 1.0f) lanePhase_ -= 1.0f;
            while (lanePhase_ < 0.0f) lanePhase_ += 1.0f;
        } else if (controls.laneScanPaused && !laneScanPaused_) {
            laneFrozenPhase_ = lanePhase_ + phaseOffset;
            while (laneFrozenPhase_ >= 1.0f) laneFrozenPhase_ -= 1.0f;
            while (laneFrozenPhase_ < 0.0f) laneFrozenPhase_ += 1.0f;
        } else if (!controls.laneScanPaused && laneScanPaused_) {
            // Resume from the audible held blend even if pressure changed
            // while the scan was paused.
            lanePhase_ = laneFrozenPhase_ - phaseOffset;
            while (lanePhase_ >= 1.0f) lanePhase_ -= 1.0f;
            while (lanePhase_ < 0.0f) lanePhase_ += 1.0f;
        }
        laneScanPaused_ = controls.laneScanPaused;
        lanePhaseIncrement_ = laneScanPaused_ ? 0.0f : clamp(
            controls.laneCycles, 0.125f, 16.0f) / static_cast<double>(outputSampleRate_);
        float targetPhase = laneScanPaused_ ? laneFrozenPhase_ : lanePhase_
            + lanePhaseIncrement_ * static_cast<float>(frames) + phaseOffset;
        while (targetPhase >= 1.0f) {
            targetPhase -= 1.0f;
        }
        const LaneBlend lanes = makeLaneBlend(targetPhase, controls);
        const std::size_t firstLane = std::min(lanes.first, kStackLanes - 1u);
        const std::size_t secondLane = std::min(lanes.second, kStackLanes - 1u);
        lanePosition_ = lanes.position;
        if(sourceFree(controls.algorithm))tableLaneTarget_=lanes.position;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            laneWeightTargets_[lane] = 0.0f;
        }
        laneWeightTargets_[firstLane] += lanes.firstGain;
        laneWeightTargets_[secondLane] += lanes.secondGain;
        if (!laneWeightsInitialized_) {
            for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
                laneWeights_[lane] = laneWeightTargets_[lane];
            }
            laneWeightsInitialized_ = true;
            return;
        }

        // Correct only once per block for accumulated floating-point drift.
        float sum = 0.0f;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            sum += laneWeights_[lane];
        }
        if (sum > 1.0e-12f) {
            const float normalizer = 1.0f / sum;
            for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
                laneWeights_[lane] *= normalizer;
            }
        }
    }

    void advanceLaneWeights()
    {
        performanceEventAmount_+=laneSlew_*(performanceEventTarget_-performanceEventAmount_);
        if(std::abs(performanceEventTarget_-performanceEventAmount_)<1e-5f)
            performanceEventAmount_=performanceEventTarget_;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            laneWeights_[lane] += laneSlew_
                * (laneWeightTargets_[lane] - laneWeights_[lane]);
        }
    }

    float readLaneStack(std::size_t channel, const ReadHead& head) const
    {
        float sample = 0.0f;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            if (laneWeights_[lane] > 1.0e-3f) {
                sample += readLaneHead(lane, channel, head)
                    * laneWeights_[lane] * activeControlsLaneGains_[lane];
            }
        }
        return sample;
    }

    MotionMode lanesMotionMode(LanesMode mode) const
    {
        switch (mode) {
            case LanesMode::reverse: return MotionMode::reverse;
            case LanesMode::pingPong: return MotionMode::roundTrip;
            case LanesMode::forward: return MotionMode::forward;
        }
        return MotionMode::forward;
    }

    float readLaneBlendAt(std::size_t channel,
                          double position,
                          const LaneBlend& lanes) const
    {
        const std::size_t firstLane = std::min(lanes.first, kStackLanes - 1u);
        const std::size_t secondLane = std::min(lanes.second, kStackLanes - 1u);
        const float first = sampleLaneAt(firstLane, channel, position)
            * activeControlsLaneGains_[firstLane];
        if (firstLane == secondLane || lanes.secondGain <= 0.0f) {
            return first;
        }
        return first * lanes.firstGain
            + sampleLaneAt(secondLane, channel, position)
                * activeControlsLaneGains_[secondLane] * lanes.secondGain;
    }

    float readLaneBlendHead(std::size_t channel,
                            const ReadHead& head,
                            const LaneBlend& lanes) const
    {
        // Merge weights before reading: existing grains/packets follow the
        // live target without restarting or reading any source lane twice.
        if(performanceEventAmount_>0) {
            float result=0;
            for(std::size_t lane=0;lane<kStackLanes;++lane) {
                float original=0;
                if(lanes.first==lanes.second || lanes.secondGain<=0)
                    original=lane==lanes.first ? 1.0f : 0.0f;
                else {
                    if(lane==lanes.first)original+=lanes.firstGain;
                    if(lane==lanes.second)original+=lanes.secondGain;
                }
                const float weight=original+(laneWeights_[lane]-original)*performanceEventAmount_;
                if(weight<=1e-5f)continue;
                float sample=sampleLaneAt(lane,channel,head.a);
                if(head.mix>0)sample+=(sampleLaneAt(lane,channel,head.b)-sample)*head.mix;
                result+=sample*weight*activeControlsLaneGains_[lane];
            }
            return result;
        }
        const float first=readLaneBlendAt(channel,head.a,lanes);
        return head.mix>0 ? first+(readLaneBlendAt(channel,head.b,lanes)-first)*head.mix : first;
    }

    ReadHead makeEventReadHead(double position,
                               double increment,
                               double low,
                               double high,
                               double seam) const
    {
        ReadHead head;
        head.a = position;
        head.b = position;
        head.position = position;
        head.low = low;
        head.high = high;
        seam = clamp(seam, 0.0, std::max(0.0, (high - low) * 0.5));
        if (!(seam > 0.0)) {
            return head;
        }
        if (increment < 0.0) {
            if (position > low + seam) return head;
            const double local = clamp(
                (low + seam - position) / seam, 0.0, 1.0);
            head.b = high - local * seam;
            head.mix = smoothStep(static_cast<float>(local));
            head.position = head.a + (head.b - head.a) * head.mix;
            return head;
        }
        if (position < high - seam) return head;
        const double local = clamp(
            (position - (high - seam)) / seam, 0.0, 1.0);
        head.b = low + local * seam;
        head.mix = smoothStep(static_cast<float>(local));
        head.position = head.a + (head.b - head.a) * head.mix;
        return head;
    }

    static void advanceEventPosition(double& position,
                                     double increment,
                                     double low,
                                     double high,
                                     double seam)
    {
        const double width = std::max(1.0, high - low);
        seam = clamp(seam, 0.0, width * 0.5);
        const double cycle = std::max(1.0, width - seam);
        position += increment;
        while (position >= high) {
            position -= cycle;
        }
        while (position < low) {
            position += cycle;
        }
    }

    float readAtPhase(std::size_t outputChannel,
                      const Window& window,
                      MotionMode mode,
                      double phase,
                      float join) const
    {
        const ReadHead head = makeReadHead(window, mode, wrapPhase(phase), join);
        if (stackMode_) {
            return readLaneStack(outputChannel & 1u, head);
        }
        return readHead(mapSourceChannel(outputChannel), head);
    }

    void readAtPhaseStereo(const Window& window,
                           MotionMode mode,
                           double phase,
                           float join,
                           float* stereo) const
    {
        const ReadHead head = makeReadHead(
            window, mode, wrapPhase(phase), join);
        stereo[0u] = 0.0f;
        stereo[1u] = 0.0f;
        if (!stackMode_) {
            stereo[0u] = readHead(mapSourceChannel(0u), head);
            stereo[1u] = readHead(mapSourceChannel(1u), head);
            return;
        }
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
            const float weight = laneWeights_[lane];
            if (weight <= 1.0e-3f) {
                continue;
            }
            const float gain = weight * activeControlsLaneGains_[lane];
            stereo[0u] += readLaneHead(lane, 0u, head) * gain;
            stereo[1u] += readLaneHead(lane, 1u, head) * gain;
        }
    }

    float readStretchedAtPhase(std::size_t outputChannel,
                               const Window& window,
                               MotionMode mode,
                               double phase,
                               float join,
                               float stretchRatio,
                               float firstGain,
                               float secondGain) const
    {
        const double path = pathFrames(window, mode, join);
        const double baseIncrement = static_cast<double>(sourceSampleRate_)
            / static_cast<double>(outputSampleRate_) / path;
        const double pitchIncrement = baseIncrement
            * static_cast<double>(speed_);
        const double stretchedIncrement = pitchIncrement
            / static_cast<double>(clamp(stretchRatio, 0.25f, 4.0f));
        const double transportIncrement = pitchIncrement
            + (stretchedIncrement - pitchIncrement)
                * static_cast<double>(stretchMix_);
        const double difference
            = std::abs(pitchIncrement - transportIncrement);
        const double windowPhase = clamp(
            static_cast<double>(sourceSampleRate_) * 0.040 / path,
            1.0 / path, 0.5);
        if (!(difference > 1.0e-12) || !(windowPhase > 0.0)) {
            return readAtPhase(outputChannel, window, mode, phase, join);
        }
        if (stretchMix_ <= 0.001f) {
            return readAtPhase(outputChannel, window, mode, phase, join);
        }

        const auto readerPhase = [&](double windowClock) {
            const double delay = pitchIncrement >= transportIncrement
                ? windowPhase * (1.0 - windowClock)
                : windowPhase * windowClock;
            // phase_ always advances, including Reverse; makeReadHead() maps
            // that clock to source direction. Keeping the OLA correction in
            // phase-clock space preserves pitch in all three Lanes modes.
            return wrapPhase(phase - delay);
        };
        const double firstClock = stretchPhase_;
        const double secondClock = wrapPhase(stretchPhase_ + 0.5);
        const float normalizer = 1.0f
            / std::max(1.0e-6f, firstGain + secondGain);
        const float granular = (readAtPhase(outputChannel, window, mode,
                    readerPhase(firstClock), join) * firstGain
                + readAtPhase(outputChannel, window, mode,
                    readerPhase(secondClock), join) * secondGain)
            * normalizer;
        if (stretchMix_ >= 0.999f) {
            return granular;
        }
        const float direct = readAtPhase(
            outputChannel, window, mode, phase, join);
        return direct + (granular - direct) * stretchMix_;
    }

    void readStretchedAtPhaseStereo(const Window& window,
                                    MotionMode mode,
                                    double phase,
                                    float join,
                                    float stretchRatio,
                                    float firstGain,
                                    float secondGain,
                                    float* stereo) const
    {
        const double path = pathFrames(window, mode, join);
        const double baseIncrement = static_cast<double>(sourceSampleRate_)
            / static_cast<double>(outputSampleRate_) / path;
        const double pitchIncrement = baseIncrement
            * static_cast<double>(speed_);
        const double stretchedIncrement = pitchIncrement
            / static_cast<double>(clamp(stretchRatio, 0.25f, 4.0f));
        const double transportIncrement = pitchIncrement
            + (stretchedIncrement - pitchIncrement)
                * static_cast<double>(stretchMix_);
        const double difference
            = std::abs(pitchIncrement - transportIncrement);
        const double windowPhase = clamp(
            static_cast<double>(sourceSampleRate_) * 0.040 / path,
            1.0 / path, 0.5);
        if (!(difference > 1.0e-12) || !(windowPhase > 0.0)
            || stretchMix_ <= 0.001f) {
            readAtPhaseStereo(window, mode, phase, join, stereo);
            return;
        }

        const auto readerPhase = [&](double windowClock) {
            const double delay = pitchIncrement >= transportIncrement
                ? windowPhase * (1.0 - windowClock)
                : windowPhase * windowClock;
            return wrapPhase(phase - delay);
        };
        float first[kLaneChannels] {};
        float second[kLaneChannels] {};
        readAtPhaseStereo(window, mode, readerPhase(stretchPhase_),
                          join, first);
        readAtPhaseStereo(window, mode,
                          readerPhase(wrapPhase(stretchPhase_ + 0.5)),
                          join, second);
        const float normalizer = 1.0f
            / std::max(1.0e-6f, firstGain + secondGain);
        float granular[kLaneChannels] {
            (first[0u] * firstGain + second[0u] * secondGain) * normalizer,
            (first[1u] * firstGain + second[1u] * secondGain) * normalizer,
        };
        if (stretchMix_ >= 0.999f) {
            stereo[0u] = granular[0u];
            stereo[1u] = granular[1u];
            return;
        }
        float direct[kLaneChannels] {};
        readAtPhaseStereo(window, mode, phase, join, direct);
        stereo[0u] = direct[0u]
            + (granular[0u] - direct[0u]) * stretchMix_;
        stereo[1u] = direct[1u]
            + (granular[1u] - direct[1u]) * stretchMix_;
    }

    void activateMotionSound(MotionSound sound, const Controls& controls)
    {
        currentMotionSound_ = sound;
        motionInnerPhase_ = sound == MotionSound::continuous
            ? 0.0 : clamp(controls.packetDuty, 0.02f, 0.98f) * 0.5f;
        motionOuterPhase_ = clamp(controls.motorSymmetry, 0.05f, 0.95f);
        motionEnvelope_ = 1.0f;
        motionInnerRateScale_ = 1.0f;
        for (auto& segment : motionSegments_) segment = {};
        motionEventPhase_ = 0.0;
        motionEventRepeatIndex_ = 0u;
        motionEventBasePosition_ = clamp01(controls.locus);
        motionEventRateScale_ = 1.0f;
        motionEventStarted_ = false;
        motionPacketEvent_ = false;
        motionTurnEvent_ = false;
    }

    void prepareMotionSound(const Controls& controls)
    {
        if (currentMotionSound_ == controls.motionSound
            && !motionSoundChangePending_) return;
        pendingMotionSound_ = controls.motionSound;
        motionSoundChangePending_ = true;
        if (currentAlgorithm_ != PlaybackAlgorithm::motion || !playing_) {
            activateMotionSound(pendingMotionSound_, controls);
            motionSoundChangePending_ = false;
            motionSoundTransitionRemaining_ = 0u;
        } else if (motionSoundTransitionRemaining_ == 0u) {
            motionSoundTransitionRemaining_ = readerTransitionFrames_ * 2u;
        }
    }

    float motionSoundTransitionGain(const Controls& controls)
    {
        if (motionSoundTransitionRemaining_ == 0u) return 1.0f;
        if (motionSoundTransitionRemaining_ == readerTransitionFrames_) {
            activateMotionSound(pendingMotionSound_, controls);
            motionSoundChangePending_ = false;
        }
        if (motionSoundTransitionRemaining_ > readerTransitionFrames_) {
            return smoothStep(static_cast<float>(
                motionSoundTransitionRemaining_ - readerTransitionFrames_)
                / static_cast<float>(readerTransitionFrames_));
        }
        return smoothStep(1.0f
            - static_cast<float>(motionSoundTransitionRemaining_)
                / static_cast<float>(readerTransitionFrames_));
    }

    void advanceMotionSoundTransition()
    {
        if (motionSoundTransitionRemaining_ != 0u) {
            --motionSoundTransitionRemaining_;
        }
    }

    void prepareMotionSoundBlock(const Controls& controls)
    {
        prepareMotionSound(controls);
        const bool initializeMotionControls = !motionControlsInitialized_;
        motionSoundPhaseIncrementTarget_ = clamp(
            controls.motionSoundRateHz, 0.25f, 32.0f)
            / outputSampleRate_;
        motionMotorPhaseIncrementTarget_ = clamp(
            controls.motorRateHz, 0.05f, 20.0f) / outputSampleRate_;
        motionPacketDutyTarget_ = clamp(
            controls.packetDuty, 0.02f, 0.98f);
        motionMotorSymmetryTarget_ = clamp(
            controls.motorSymmetry, 0.05f, 0.95f);
        motionShapeTarget_ = controls.motorShape;
        if (initializeMotionControls) {
            motionMotorShape_ = motionShapeTo_ = motionShapeTarget_;
            motionShapeRemaining_ = 0u;
        }
        motionTravelTarget_ = clamp01(controls.motionTravel);
        motionJitterTarget_ = clamp01(controls.motionJitter);
        if (initializeMotionControls) {
            motionSoundPhaseIncrement_ = motionSoundPhaseIncrementTarget_;
            motionMotorPhaseIncrement_ = motionMotorPhaseIncrementTarget_;
            motionPacketDuty_ = motionPacketDutyTarget_;
            motionMotorSymmetry_ = motionMotorSymmetryTarget_;
            motionTravel_ = motionTravelTarget_;
            motionJitter_ = motionJitterTarget_;
            motionControlsInitialized_ = true;
        }
        const std::uint32_t requestedSeed = std::max<std::uint32_t>(1u,
            static_cast<std::uint32_t>(std::lround(clamp(
                controls.motionSeed, 1.0f, 9999.0f))));
        if (motionSeed_ != requestedSeed
            || motionSeedTransitionRemaining_ != 0u) {
            // Coalesce rapid encoder motion. Re-hashing the current
            // Zigzag/Drunk segment in place would jump its read position, so
            // an active Motion reader reaches silence before adopting it.
            pendingMotionSeed_ = requestedSeed;
            motionSeedPending_ = pendingMotionSeed_ != motionSeed_;
            if (initializeMotionControls
                || currentAlgorithm_ != PlaybackAlgorithm::motion) {
                applyPendingMotionSeed();
            } else if (motionSeedTransitionRemaining_ == 0u) {
                motionSeedTransitionRemaining_ = readerTransitionFrames_ * 2u;
            }
        }
    }

    void advanceMotionControlSmoothing()
    {
        if (motionShapeRemaining_ != 0u && --motionShapeRemaining_ == 0u)
            motionMotorShape_ = motionShapeTo_;
        if (motionShapeRemaining_ == 0u && motionShapeTarget_ != motionMotorShape_) {
            motionShapeTo_ = motionShapeTarget_;
            motionShapeRemaining_ = readerTransitionFrames_ * 2u;
        }
        motionSoundPhaseIncrement_ += motionControlSlew_
            * (motionSoundPhaseIncrementTarget_
                - motionSoundPhaseIncrement_);
        motionMotorPhaseIncrement_ += motionControlSlew_
            * (motionMotorPhaseIncrementTarget_
                - motionMotorPhaseIncrement_);
        motionPacketDuty_ += motionControlSlew_
            * (motionPacketDutyTarget_ - motionPacketDuty_);
        motionMotorSymmetry_ += motionControlSlew_
            * (motionMotorSymmetryTarget_ - motionMotorSymmetry_);
        motionTravel_ += motionControlSlew_
            * (motionTravelTarget_ - motionTravel_);
        motionJitter_ += motionControlSlew_
            * (motionJitterTarget_ - motionJitter_);
    }

    void applyPendingMotionSeed()
    {
        if (!motionSeedPending_) return;
        motionSeed_ = pendingMotionSeed_;
        motionRandomCycle_ = 0u;
        randomState_ = 0x51f15e5du ^ (motionSeed_ * 0x9e3779b9u);
        if (randomState_ == 0u) randomState_ = 0x6d2b79f5u;
        motionSeedPending_ = false;
    }

    float motionSeedTransitionGain()
    {
        if (motionSeedTransitionRemaining_ == 0u) return 1.0f;
        if (motionSeedTransitionRemaining_ == readerTransitionFrames_) {
            applyPendingMotionSeed();
        }
        if (motionSeedTransitionRemaining_ > readerTransitionFrames_) {
            return smoothStep(static_cast<float>(
                motionSeedTransitionRemaining_ - readerTransitionFrames_)
                / static_cast<float>(readerTransitionFrames_));
        }
        return smoothStep(1.0f
            - static_cast<float>(motionSeedTransitionRemaining_)
                / static_cast<float>(readerTransitionFrames_));
    }

    void advanceMotionSeedTransition()
    {
        if (motionSeedTransitionRemaining_ != 0u) {
            --motionSeedTransitionRemaining_;
            if (motionSeedTransitionRemaining_ == 0u
                && motionSeedPending_ && pendingMotionSeed_ != motionSeed_) {
                // A newer seed can arrive after the midpoint. Finish the
                // current fade-up, then honor the queued target without
                // restarting or reversing the transition midway through.
                motionSeedTransitionRemaining_
                    = readerTransitionFrames_ * 2u;
            }
        }
    }

    static bool isSegmentSound(MotionSound sound)
    {
        return sound == MotionSound::bounce
            || sound == MotionSound::freeze
            || sound == MotionSound::iterate
            || sound == MotionSound::pulser
            || sound == MotionSound::doublets;
    }

    static float motorShapeLevel(float level, MotorShape shape)
    {
        switch (shape) {
            case MotorShape::rounded: return smoothStep(level);
            case MotorShape::pulse: return smoothStep((level - 0.44f) / 0.12f);
            case MotorShape::exponential: return level * level;
            case MotorShape::plateau: return std::min(1.0f, level * 3.0f);
            case MotorShape::triangle: return level;
        }
        return level;
    }

    float motorEnvelopeLevel(float phase) const
    {
        const float level = clamp01(phase <= motionMotorSymmetry_
            ? phase / motionMotorSymmetry_
            : (1.0f - phase) / (1.0f - motionMotorSymmetry_));
        const float from = motorShapeLevel(level, motionMotorShape_);
        if (motionShapeRemaining_ == 0u) return from;
        const float mix = smoothStep(1.0f - static_cast<float>(motionShapeRemaining_)
            / static_cast<float>(readerTransitionFrames_ * 2u));
        return from + (motorShapeLevel(level, motionShapeTo_) - from) * mix;
    }

    float motionSoundGain(float join)
    {
        float target = 1.0f;
        if (currentMotionSound_ == MotionSound::packets
            || currentMotionSound_ == MotionSound::motor) {
            float packet = 0.0f;
            if (motionInnerPhase_ < motionPacketDuty_) {
                packet = windowTableValue(GrainWindow::hann,
                    motionInnerPhase_ / motionPacketDuty_);
            }
            target = 1.0f + (packet - 1.0f) * clamp01(join);
            if (currentMotionSound_ == MotionSound::motor) {
                target *= motorEnvelopeLevel(motionOuterPhase_);
            }
        }
        motionEnvelope_ += motionEnvelopeSlew_ * (target - motionEnvelope_);
        return motionEnvelope_;
    }

    void advanceMotionSound()
    {
        switch (currentMotionSound_) {
            case MotionSound::continuous:
                break;
            case MotionSound::packets:
                motionInnerPhase_ += motionSoundPhaseIncrement_
                    * motionInnerRateScale_;
                if (motionInnerPhase_ >= 1.0f) {
                    motionInnerPhase_ -= 1.0f;
                    motionPacketEvent_ = true;
                    motionInnerRateScale_ = std::max(0.05f,
                        1.0f + (randomUnit() * 2.0f - 1.0f)
                            * motionJitter_ * 0.5f);
                }
                break;
            case MotionSound::motor:
                motionInnerPhase_ += motionSoundPhaseIncrement_
                    * motionInnerRateScale_;
                if (motionInnerPhase_ >= 1.0f) {
                    motionInnerPhase_ -= 1.0f;
                    motionPacketEvent_ = true;
                    motionInnerRateScale_ = std::max(0.05f,
                        1.0f + (randomUnit() * 2.0f - 1.0f)
                            * motionJitter_ * 0.5f);
                }
                motionOuterPhase_ += motionMotorPhaseIncrement_;
                if (motionOuterPhase_ >= 1.0f) {
                    motionOuterPhase_ -= 1.0f;
                }
                break;
            case MotionSound::bounce:
            case MotionSound::freeze:
            case MotionSound::iterate:
            case MotionSound::pulser:
            case MotionSound::doublets:
                motionInnerPhase_ += motionSoundPhaseIncrement_
                    * motionInnerRateScale_;
                if (motionInnerPhase_ >= 1.0f) {
                    motionInnerPhase_ -= 1.0f;
                    motionPacketEvent_ = true;
                    motionInnerRateScale_ = std::max(0.05f,
                        1.0f + (randomUnit() * 2.0f - 1.0f)
                            * motionJitter_ * 0.5f);
                }
                break;
        }
    }

    MotionSegment* allocateMotionSegment(const Controls& controls)
    {
        const std::size_t limit = static_cast<std::size_t>(clamp(
            std::round(controls.segmentLayerLimit), 1.0f,
            static_cast<float>(kMotionSegmentLayerCount)));
        const auto retire = [](MotionSegment& segment) {
            if (segment.active && !segment.retiring) {
                segment.retiring = true;
                segment.retirementAge = 0u;
            }
        };
        if (controls.segmentOverlap == SegmentOverlap::cut) {
            for (auto& segment : motionSegments_) retire(segment);
        } else {
            std::size_t sounding = 0u;
            for (const auto& segment : motionSegments_) {
                if (segment.active && !segment.retiring) ++sounding;
            }
            while (sounding >= limit) {
                MotionSegment* oldest = nullptr;
                for (auto& segment : motionSegments_) {
                    if (!segment.active || segment.retiring) continue;
                    if (!oldest || segment.age < oldest->age) {
                        oldest = &segment;
                    }
                }
                if (!oldest) break;
                retire(*oldest);
                --sounding;
            }
        }
        for (auto& segment : motionSegments_) {
            if (!segment.active) return &segment;
        }
        // Eight slots cover four sounding layers plus their 3 ms retirement
        // tails. At extreme trigger rates, recycle the tail nearest silence.
        MotionSegment* oldest = &motionSegments_[0u];
        for (std::size_t index = 1u;
             index < kMotionSegmentSlotCount; ++index) {
            if (motionSegments_[index].age < oldest->age) {
                oldest = &motionSegments_[index];
            }
        }
        return oldest;
    }

    float effectiveMotionEventRate(const Controls& controls) const
    {
        const float repeat = static_cast<float>(motionEventRepeatIndex_);
        const float curve = clamp(
            controls.segmentIntervalCurve * repeat, -3.0f, 3.0f);
        return clamp(controls.segmentRateHz * motionEventRateScale_
                * std::pow(2.0f, curve),
            0.03125f, 640.0f);
    }

    void startMotionSegment(const Controls& controls,
                            const Window& window,
                            double trajectoryPosition)
    {
        const double fieldWidth = std::max(1.0, window.high - window.low);
        if (!motionEventStarted_
            || motionEventBasePosition_ < window.low
            || motionEventBasePosition_ >= window.high) {
            motionEventBasePosition_ = clamp(
                trajectoryPosition, window.low, window.high - 1.0);
        }
        double center = motionEventBasePosition_;
        double width = fieldWidth;
        const std::size_t repeats = static_cast<std::size_t>(clamp(
            std::round(controls.segmentRepeats), 1.0f, 16.0f));
        switch (currentMotionSound_) {
            case MotionSound::freeze:
                center = 0.5 * (window.low + window.high);
                break;
            case MotionSound::bounce: {
                center = 0.5 * (window.low + window.high);
                const float progress = repeats > 1u
                    ? static_cast<float>(motionEventRepeatIndex_)
                        / static_cast<float>(repeats - 1u)
                    : 0.0f;
                width *= 1.0 - static_cast<double>(progress
                    * (1.0f - motionPacketDuty_));
                break;
            }
            case MotionSound::iterate:
                if (controls.segmentStep <= 0.0f) {
                    center = trajectoryPosition;
                }
                break;
            case MotionSound::pulser: {
                center = window.low + static_cast<double>(randomUnit())
                    * fieldWidth;
                const double seconds = static_cast<double>(motionPacketDuty_)
                    / std::max<double>(0.25,
                        effectiveMotionEventRate(controls));
                width = std::min(fieldWidth,
                    static_cast<double>(sourceSampleRate_) * seconds
                        * static_cast<double>(std::max(0.05f, speed_)));
                break;
            }
            case MotionSound::doublets:
            case MotionSound::continuous:
            case MotionSound::packets:
            case MotionSound::motor:
                break;
        }
        width = clamp(width, 1.0, fieldWidth);
        center = clamp(center, window.low, window.high);
        double low = center - width * 0.5;
        double high = center + width * 0.5;
        if (low < window.low) {
            high += window.low - low;
            low = window.low;
        }
        if (high > window.high) {
            low -= high - window.high;
            high = window.high;
        }
        low = std::max(window.low, low);
        high = std::min(window.high, high);

        MotionSegment* segment = allocateMotionSegment(controls);
        *segment = {};
        segment->active = true;
        segment->age = ++motionSegmentAge_;
        segment->low = low;
        segment->high = std::max(low + 1.0, high);
        segment->lanes = stackMode_
            ? makeNaturalEventLaneBlend(lanePhase_, controls) : LaneBlend {};
        segment->forward = motionPathForward_;
        const float semitones = (randomUnit() * 2.0f - 1.0f)
            * clamp(controls.segmentPitchScatter, 0.0f, 12.0f);
        const double pitch = std::pow(2.0,
            static_cast<double>(semitones) / 12.0);
        segment->increment = static_cast<double>(sourceSampleRate_)
            / static_cast<double>(outputSampleRate_)
            * static_cast<double>(std::max(0.05f, speed_)) * pitch
            / std::max(1.0, segment->high - segment->low);
        segment->gain = currentMotionSound_ == MotionSound::bounce
            ? std::pow(std::max(0.0f,
                1.0f - clamp01(controls.segmentLevelVariation)),
                static_cast<float>(motionEventRepeatIndex_))
            : 1.0f - randomUnit()
                * clamp01(controls.segmentLevelVariation);

        ++motionEventRepeatIndex_;
        if (motionEventRepeatIndex_ >= repeats) motionEventRepeatIndex_ = 0u;
        const double step = static_cast<double>(clamp01(controls.segmentStep))
            * static_cast<double>(sourceFrames_);
        if (currentMotionSound_ == MotionSound::doublets) {
            if (motionEventRepeatIndex_ == 0u) {
                motionEventBasePosition_ = window.low + std::fmod(
                    motionEventBasePosition_ - window.low + step,
                    fieldWidth);
            }
        } else if (currentMotionSound_ == MotionSound::iterate && step > 0.0) {
            motionEventBasePosition_ = window.low + std::fmod(
                motionEventBasePosition_ - window.low + step,
                fieldWidth);
        }
    }

    void renderMotionSegments(const Controls& controls,
                              const Window& window,
                              double trajectoryPosition,
                              float join,
                              float* wet)
    {
        bool trigger = !motionEventStarted_;
        if (controls.segmentTrigger == SegmentTrigger::clock) {
            trigger = trigger || motionEventPhase_ >= 1.0;
        } else if (controls.segmentTrigger == SegmentTrigger::packet) {
            trigger = trigger || motionPacketEvent_;
        } else {
            trigger = trigger || motionTurnEvent_;
        }
        motionPacketEvent_ = false;
        motionTurnEvent_ = false;
        if (trigger) {
            motionEventPhase_ = wrapPhase(motionEventPhase_);
            startMotionSegment(controls, window, trajectoryPosition);
            motionEventStarted_ = true;
            motionEventRateScale_ = std::max(0.10f,
                1.0f + (randomUnit() * 2.0f - 1.0f)
                    * motionJitter_ * 0.75f);
        }

        float stereo[kLaneChannels] {};
        float gainSum = 0.0f;
        MotionSegment* newest = nullptr;
        for (auto& segment : motionSegments_) {
            if (!segment.active) continue;
            const double width = std::max(1.0, segment.high - segment.low);
            const double position = segment.forward
                ? segment.low + segment.phase * width
                : segment.high - 1.0 - segment.phase * width;
            ReadHead head;
            head.a = clamp(position, segment.low,
                std::max(segment.low, segment.high - 1.0));
            head.b = head.a;
            head.position = head.a;
            const float shape = motorEnvelopeLevel(
                static_cast<float>(segment.phase));
            const float envelope = 1.0f
                + (shape - 1.0f) * clamp01(join);
            const float safetyPhase = clamp(
                static_cast<float>(segment.increment)
                    * static_cast<float>(safetyFadeFrames_),
                1.0e-6f, 0.5f);
            const float edge = std::min(
                static_cast<float>(segment.phase),
                static_cast<float>(1.0 - segment.phase));
            float retirement = 1.0f;
            if (segment.retiring) {
                retirement = 1.0f - smoothStep(static_cast<float>(
                    segment.retirementAge) / static_cast<float>(
                        std::max<std::size_t>(1u, safetyFadeFrames_)));
            }
            const float gain = segment.gain * envelope
                * smoothStep(edge / safetyPhase) * retirement;
            for (std::size_t channel = 0u;
                 channel < kLaneChannels; ++channel) {
                const float sample = stackMode_
                    ? readLaneBlendHead(channel, head, segment.lanes)
                    : readHead(mapSourceChannel(channel), head);
                stereo[channel] += sample * gain;
            }
            gainSum += gain;
            if (!newest || segment.age > newest->age) newest = &segment;
            segment.phase += segment.increment;
            if (segment.retiring
                && ++segment.retirementAge >= safetyFadeFrames_) {
                segment.active = false;
            } else if (segment.phase >= 1.0) {
                segment.active = false;
            }
        }
        if (gainSum > 1.0f) {
            stereo[0u] /= gainSum;
            stereo[1u] /= gainSum;
        }
        for (std::size_t channel = 0u; channel < kChannels; ++channel) {
            wet[channel] = stereo[channel & 1u];
        }
        if (newest) {
            const double width = newest->high - newest->low;
            displayPosition_ = newest->forward
                ? newest->low + std::min(1.0, newest->phase) * width
                : newest->high - std::min(1.0, newest->phase) * width;
        }
        if (controls.segmentTrigger == SegmentTrigger::clock) {
            motionEventPhase_ += static_cast<double>(
                effectiveMotionEventRate(controls))
                / static_cast<double>(outputSampleRate_);
        }
    }

    void renderContinuousFrame(const Controls& controls,
                               float join,
                               bool lanesAlgorithm,
                               bool stretch,
                               float* wet)
    {
        const MotionMode mode = lanesAlgorithm
            ? lanesMotionMode(controls.lanes) : controls.motion;
        if (lanesAlgorithm) {
            requestedMode_ = mode;
            movingCenterInitialized_ = false;
            lastControlLocus_ = clamp01(controls.locus);
        } else {
            updateMovingControl(controls);
        }
        const Window requested = lanesAlgorithm
            ? smoothEventWindow(controls) : requestedWindow(controls);
        if (lanesAlgorithm) {
            followStretchWindow(requested, mode);
        } else {
            beginWindowFadeIfNeeded(requested, mode);
        }

        const float windowMix = windowFadeRemaining_ == 0u
            ? 1.0f
            : smoothStep(1.0f
                - static_cast<float>(windowFadeRemaining_)
                    / static_cast<float>(windowFadeFrames_));
        const Window firstWindow = windowFadeRemaining_ == 0u
            ? currentWindow_ : fromWindow_;
        const Window secondWindow = windowFadeRemaining_ == 0u
            ? currentWindow_ : toWindow_;
        const MotionMode firstMode = windowFadeRemaining_ == 0u
            ? currentMode_ : fromMode_;
        const MotionMode secondMode = windowFadeRemaining_ == 0u
            ? currentMode_ : toMode_;
        Window firstReadWindow = firstWindow;
        Window secondReadWindow = secondWindow;
        MotionMode firstReadMode = firstMode;
        MotionMode secondReadMode = secondMode;
        const double readPhase = phase_;
        const float readJoin = join;
        const bool motorReverse = !lanesAlgorithm
            && currentMotionSound_ == MotionSound::motor
            && mode != MotionMode::forward && mode != MotionMode::reverse
            && mode != MotionMode::movingLoop
            && motionOuterPhase_ > motionMotorSymmetry_;
        const bool intrinsicForward = motionTrajectoryForward(
            secondReadMode, readPhase);
        motionPathForward_ = motorReverse
            ? !intrinsicForward : intrinsicForward;

        if (lanesAlgorithm) {
            const float stretchTarget = stretch
                    && std::abs(stretchRatio_ - 1.0f) > 1.0e-4f
                ? 1.0f : 0.0f;
            stretchMix_ += laneSlew_ * (stretchTarget - stretchMix_);
        }
        const bool renderStretch = lanesAlgorithm && stretchMix_ > 0.001f;
        const float firstStretchGain = renderStretch
            ? smoothBell(stretchPhase_) : 1.0f;
        const float secondStretchGain = renderStretch
            ? 1.0f - firstStretchGain : 0.0f;
        if (stackMode_) {
            float oldStereo[kLaneChannels] {};
            if (renderStretch) {
                readStretchedAtPhaseStereo(firstReadWindow, firstReadMode,
                    readPhase, readJoin,
                    stretchRatio_,
                    firstStretchGain, secondStretchGain, oldStereo);
            } else {
                readAtPhaseStereo(
                    firstReadWindow, firstReadMode, readPhase, readJoin,
                    oldStereo);
            }
            float newStereo[kLaneChannels] { oldStereo[0u], oldStereo[1u] };
            if (windowFadeRemaining_ != 0u) {
                if (renderStretch) {
                    readStretchedAtPhaseStereo(secondReadWindow, secondReadMode,
                        readPhase, readJoin, stretchRatio_,
                        firstStretchGain, secondStretchGain,
                        newStereo);
                } else {
                    readAtPhaseStereo(
                        secondReadWindow, secondReadMode, readPhase, readJoin,
                        newStereo);
                }
            }
            wet[0u] = oldStereo[0u]
                + (newStereo[0u] - oldStereo[0u]) * windowMix;
            wet[1u] = oldStereo[1u]
                + (newStereo[1u] - oldStereo[1u]) * windowMix;
            wet[2u] = wet[0u];
            wet[3u] = wet[1u];
        } else {
            for (std::size_t channel = 0u; channel < kChannels; ++channel) {
                const float oldWet = renderStretch
                    ? readStretchedAtPhase(channel, firstReadWindow,
                        firstReadMode, readPhase, readJoin,
                        stretchRatio_,
                        firstStretchGain, secondStretchGain)
                    : readAtPhase(
                        channel, firstReadWindow, firstReadMode,
                        readPhase, readJoin);
                const float newWet = windowFadeRemaining_ == 0u
                    ? oldWet
                    : renderStretch
                        ? readStretchedAtPhase(channel, secondReadWindow,
                            secondReadMode, readPhase, readJoin,
                            stretchRatio_,
                            firstStretchGain, secondStretchGain)
                        : readAtPhase(
                            channel, secondReadWindow, secondReadMode,
                            readPhase, readJoin);
                wet[channel] = oldWet + (newWet - oldWet) * windowMix;
            }
        }

        if (!lanesAlgorithm && isSegmentSound(currentMotionSound_)) {
            const ReadHead trajectory = makeReadHead(
                secondReadWindow, secondReadMode, readPhase, readJoin);
            renderMotionSegments(controls, secondReadWindow,
                trajectory.position, join, wet);
            advanceMotionSound();
        } else if (!lanesAlgorithm
                   && currentMotionSound_ != MotionSound::continuous) {
            const float articulation = motionSoundGain(join);
            for (std::size_t channel = 0u;
                 channel < kChannels; ++channel) {
                wet[channel] *= articulation;
            }
            advanceMotionSound();
        }

        const ReadHead firstHead = makeReadHead(firstReadWindow, firstReadMode,
            readPhase, readJoin);
        const ReadHead secondHead = windowFadeRemaining_ == 0u
            ? firstHead : makeReadHead(secondReadWindow, secondReadMode,
                readPhase, readJoin);
        if (!isSegmentSound(currentMotionSound_) || lanesAlgorithm) {
            displayPosition_ = firstHead.position
                + (secondHead.position - firstHead.position) * windowMix;
        }
        fieldLow_ = firstHead.low + (secondHead.low - firstHead.low) * windowMix;
        fieldHigh_ = firstHead.high + (secondHead.high - firstHead.high)
            * windowMix;

        const double firstPath = pathFrames(firstWindow, firstMode, join);
        const double secondPath = windowFadeRemaining_ == 0u
            ? firstPath : pathFrames(secondWindow, secondMode, join);
        const double path = std::max(1.0,
            firstPath + (secondPath - firstPath) * windowMix);
        const double baseIncrement = static_cast<double>(sourceSampleRate_)
            / static_cast<double>(outputSampleRate_) / path;
        const double pathRate = lanesAlgorithm ? 1.0
            : static_cast<double>(clamp(
                controls.motionPathRate, 0.01f, 80.0f));
        const double normalIncrement = static_cast<double>(speed_)
            * pathRate * baseIncrement;
        const double hertzIncrement = static_cast<double>(speed_)
            * static_cast<double>(clamp(
                controls.motionPathRate, 0.01f, 80.0f))
            / static_cast<double>(outputSampleRate_);
        const double pitchIncrement = !lanesAlgorithm
                && controls.motionRateBasis == MotionRateBasis::hertz
            ? hertzIncrement : normalIncrement;
        const double requestedStretch = lanesAlgorithm
            ? static_cast<double>(stretchRatio_)
            : 1.0;
        const double stretchedIncrement = pitchIncrement / requestedStretch;
        const double phaseIncrement = pitchIncrement
            + (stretchedIncrement - pitchIncrement)
                * static_cast<double>(stretchMix_);
        const double directedIncrement = motorReverse
            ? -phaseIncrement : phaseIncrement;
        lastMotionPhaseIncrement_ = directedIncrement;
        const double previousPhase = phase_;
        const bool previousDirection = motionTrajectoryForward(
            mode, previousPhase);
        phase_ += directedIncrement;
        if (renderStretch) {
            const double windowPhase = clamp(
                static_cast<double>(sourceSampleRate_) * 0.040 / path,
                1.0 / path, 0.5);
            stretchPhase_ = wrapPhase(stretchPhase_
                + std::abs(pitchIncrement - phaseIncrement) / windowPhase);
        }

        bool wrapped = false;
        while (phase_ >= 1.0) {
            if (!lanesAlgorithm && mode == MotionMode::zigzag) {
                const double width = std::max(
                    1.0, secondReadWindow.high - secondReadWindow.low);
                const double transition = clamp(
                    std::max(joinFrames(secondReadWindow, readJoin) / width,
                        std::abs(lastMotionPhaseIncrement_)
                            * static_cast<double>(safetyFadeFrames_)),
                    1.0 / width, 0.45);
                const double cycle = std::max(1.0e-9, 1.0 - transition);
                phase_ = transition + std::fmod(phase_ - 1.0, cycle);
            } else {
                phase_ -= 1.0;
            }
            wrapped = true;
        }
        while (phase_ < 0.0) {
            phase_ += 1.0;
            wrapped = true;
        }
        if (!lanesAlgorithm) {
            const bool directionTurn = !wrapped
                && previousDirection != motionTrajectoryForward(mode, phase_);
            motionTurnEvent_ = motionTurnEvent_ || wrapped || directionTurn;
            if (wrapped) ++motionRandomCycle_;
        }
        if (!lanesAlgorithm && wrapped
            && requestedMode_ == MotionMode::movingLoop) {
            stepMovingLoop(requested.high - requested.low,
                controls.motionStep);
        }
        if (windowFadeRemaining_ != 0u) {
            --windowFadeRemaining_;
            if (windowFadeRemaining_ == 0u) {
                currentWindow_ = toWindow_;
                currentMode_ = toMode_;
            }
        }
    }

    void prepareGrainControls(const Controls& controls)
    {
        const float durationSeconds
            = clamp(controls.grainSizeMs, 8.0f, 1000.0f) * 0.001f;
        grainDurationFrames_ = std::max<std::size_t>(8u,
            static_cast<std::size_t>(outputSampleRate_ * durationSeconds));
        grainVoiceLimit_ = static_cast<std::size_t>(clamp(
            std::round(controls.grainVoiceLimit), 4.0f,
            static_cast<float>(kGrainVoiceCount)));
        const float voiceSafeDensity
            = static_cast<float>(grainVoiceLimit_ - 1u) / durationSeconds;
        grainDensityHz_ = std::min(
            clamp(controls.grainDensityHz, 1.0f, 96.0f),
            voiceSafeDensity);
        grainIntervalFrames_ = static_cast<double>(outputSampleRate_)
            / static_cast<double>(grainDensityHz_);
        grainPitch_ = clamp(controls.grainPitch, 0.25f, 4.0f);
        grainGain_ = 1.0f / std::max(
            1.0f, grainDensityHz_ * durationSeconds);
    }

    static float parzenWindow(float phase)
    {
        const float triangle = phase < 0.5f
            ? phase * 2.0f : (1.0f - phase) * 2.0f;
        return triangle > 0.5f
            ? 1.0f - (1.0f - triangle) * (1.0f - triangle)
                * triangle * 6.0f
            : triangle * triangle * triangle * 2.0f;
    }

    void prepareGrainWindowTables()
    {
        constexpr float pi = 3.14159265358979323846f;
        for (std::size_t index = 0u;
             index < kGrainWindowTableSize;
             ++index) {
            const float phase = static_cast<float>(index)
                / static_cast<float>(kGrainWindowTableSize - 1u);
            const float triangle = 1.0f
                - std::abs(phase * 2.0f - 1.0f);
            grainWindowTables_[static_cast<std::size_t>(
                GrainWindow::parzen)][index] = parzenWindow(phase);
            grainWindowTables_[static_cast<std::size_t>(
                GrainWindow::sine)][index] = std::sin(pi * phase);
            grainWindowTables_[static_cast<std::size_t>(
                GrainWindow::hann)][index]
                = 0.5f - 0.5f * std::cos(2.0f * pi * phase);
            grainWindowTables_[static_cast<std::size_t>(
                GrainWindow::triangle)][index] = triangle;
            const float gaussian = (phase - 0.5f) / 0.18f;
            const float gaussianEdge = smoothStep(std::min(
                1.0f, std::min(phase, 1.0f - phase) / 0.05f));
            grainWindowTables_[static_cast<std::size_t>(
                GrainWindow::gaussian)][index]
                = std::exp(-0.5f * gaussian * gaussian) * gaussianEdge;
            grainWindowTables_[static_cast<std::size_t>(
                GrainWindow::bell)][index] = smoothBell(phase);
        }
    }

    float windowTableValue(GrainWindow window, float phase) const
    {
        const float tablePosition = clamp01(phase)
            * static_cast<float>(kGrainWindowTableSize - 1u);
        const std::size_t first = std::min<std::size_t>(
            static_cast<std::size_t>(tablePosition),
            kGrainWindowTableSize - 1u);
        const std::size_t second = std::min<std::size_t>(
            first + 1u, kGrainWindowTableSize - 1u);
        const float mix = tablePosition - static_cast<float>(first);
        const std::size_t table = std::min<std::size_t>(
            static_cast<std::size_t>(window),
            kGrainWindowCount - 1u);
        const float firstValue = grainWindowTables_[table][first];
        return firstValue
            + (grainWindowTables_[table][second] - firstValue) * mix;
    }

    float grainEnvelope(const Grain& grain) const
    {
        float phase = static_cast<float>(grain.age)
            / static_cast<float>(std::max<std::size_t>(1u,
                grain.duration - 1u));
        const float skew = clamp(grain.envelopeSkew, -0.95f, 0.95f);
        if (skew > 0.0f) {
            const float square = phase * phase;
            const float fourth = square * square;
            phase += (fourth - phase) * skew;
        } else if (skew < 0.0f) {
            const float inverse = 1.0f - phase;
            const float square = inverse * inverse;
            const float fourth = square * square;
            const float early = 1.0f - fourth;
            phase += (early - phase) * -skew;
        }
        return windowTableValue(grain.window, phase);
    }

    void prepareSorterRanking(const Window& window,
                              std::size_t regions,
                              std::size_t lane)
    {
        regions = std::max<std::size_t>(1u,
            std::min<std::size_t>(regions, kRegionCount));
        if (sorterCacheValid_ && sorterRegionCount_ == regions
            && sorterLane_ == lane
            && std::abs(sorterWindowLow_ - window.low) < 0.5
            && std::abs(sorterWindowHigh_ - window.high) < 0.5) {
            return;
        }
        const double width = std::max(1.0, window.high - window.low);
        for (std::size_t region = 0u; region < regions; ++region) {
            float energy = 0.0f;
            for (std::size_t probe = 0u; probe < 8u; ++probe) {
                const double unit = (static_cast<double>(region)
                        + (static_cast<double>(probe) + 0.5) / 8.0)
                    / static_cast<double>(regions);
                const double position = window.low + unit * width;
                for (std::size_t channel = 0u;
                     channel < kLaneChannels; ++channel) {
                    const float sample = stackMode_ && lane < kStackLanes
                        ? sampleLaneAt(lane, channel, position)
                        : sampleAt(mapSourceChannel(channel), position);
                    energy += sample * sample;
                }
            }
            sorterEnergies_[region] = energy;
            sorterRanking_[region] = static_cast<std::uint8_t>(region);
        }
        for (std::size_t index = 1u; index < regions; ++index) {
            const std::uint8_t candidate = sorterRanking_[index];
            std::size_t insertion = index;
            while (insertion > 0u) {
                const std::uint8_t previous = sorterRanking_[insertion - 1u];
                if (sorterEnergies_[previous] < sorterEnergies_[candidate]
                    || (sorterEnergies_[previous]
                            == sorterEnergies_[candidate]
                        && previous < candidate)) {
                    break;
                }
                sorterRanking_[insertion] = previous;
                --insertion;
            }
            sorterRanking_[insertion] = candidate;
        }
        sorterRegionCount_ = regions;
        sorterLane_ = lane;
        sorterWindowLow_ = window.low;
        sorterWindowHigh_ = window.high;
        sorterCacheValid_ = true;
    }

    double sorterPosition(double original,
                          const Window& window,
                          const Controls& controls,
                          const LaneBlend& lanes)
    {
        const std::size_t regions = static_cast<std::size_t>(clamp(
            std::round(controls.grainRegionCount), 1.0f,
            static_cast<float>(kRegionCount)));
        const std::size_t lane = stackMode_
            ? (lanes.secondGain > lanes.firstGain
                ? lanes.second : lanes.first)
            : kNoLane;
        prepareSorterRanking(window, regions, lane);
        const std::size_t sequence = grainProcessIndex_ % regions;
        const double width = std::max(1.0, window.high - window.low);
        const double sorted = window.low
            + (static_cast<double>(sorterRanking_[sequence]) + 0.5)
                * width / static_cast<double>(regions);
        return clamp(original + (sorted - original)
                * static_cast<double>(clamp01(controls.grainProcessAmount)),
            window.low, window.high - 1.0);
    }

    void startGrain(const Controls& controls, Window window)
    {
        Grain* slot = nullptr;
        for (std::size_t index = 0u; index < grainVoiceLimit_; ++index) {
            auto& grain = grains_[index];
            if (!grain.active) {
                slot = &grain;
                break;
            }
        }
        if (!slot) {
            // Never tear down a live grain. Density is already capped with
            // one voice of headroom, but a skipped event is still safer than
            // discontinuously stealing a voice during rapid parameter moves.
            return;
        }

        const bool doublet = controls.grainProcess == GrainProcess::doublets
            && grainDoubletPending_;
        if (controls.materialSource) {
            controls.materialSource.select(!doublet && materialGrainStarted_);
            materialGrainStarted_ = true;
            window = materialWindow(controls);
        }
        const double width = std::max(1.0, window.high - window.low);
        const double sourcePhase = controls.grainAdvance == GrainAdvance::grain
            ? grainSourcePhase_ : phase_;
        double position = doublet ? grainDoubletPosition_
            : window.low + sourcePhase * width;
        switch (controls.grains) {
            case GrainMode::freeze:
                position = 0.5 * (window.low + window.high);
                break;
            case GrainMode::cloud:
                position = window.low + static_cast<double>(randomUnit())
                    * width;
                break;
            case GrainMode::slice: {
                const std::size_t regions = static_cast<std::size_t>(clamp(
                    controls.grainRegionCount, 1.0f,
                    static_cast<float>(kCutRegionCount)));
                const double slice = std::floor(sourcePhase
                    * static_cast<double>(regions));
                position = window.low + (slice + 0.5) * width
                    / static_cast<double>(regions);
                break;
            }
            case GrainMode::scan:
                break;
        }

        if(!doublet&&(controls.grains==GrainMode::freeze||controls.grains==GrainMode::cloud)&&controls.noteStartOffset!=0)
            position=window.low+wrapPhase((position-window.low)/width+controls.noteStartOffset)*width;
        if (!doublet) {
            const float spray = clamp01(controls.grainSpray);
            float direction = randomUnit() * 2.0f - 1.0f;
            if (controls.grainBias == GrainBias::behind) {
                direction = -randomUnit();
            } else if (controls.grainBias == GrainBias::ahead) {
                direction = randomUnit();
            }
            position += static_cast<double>(direction * spray) * width * 0.5;
            position = clamp(position, window.low, window.high - 1.0);
        }

        const LaneBlend eventLanes = stackMode_
            ? makeNaturalEventLaneBlend(lanePhase_, controls) : LaneBlend {};
        const float processAmount = clamp01(controls.grainProcessAmount);
        if (controls.grainProcess == GrainProcess::sorter) {
            position = sorterPosition(position, window, controls, eventLanes);
        }
        if (controls.grainProcess == GrainProcess::stutter) {
            const std::size_t group = 1u + static_cast<std::size_t>(
                std::lround(processAmount * 15.0f));
            if (grainProcessIndex_ % group == 0u
                || grainStutterAnchor_ < window.low
                || grainStutterAnchor_ >= window.high) {
                grainStutterAnchor_ = position;
            }
            position = grainStutterAnchor_;
        }

        *slot = {};
        slot->liveAnchor=liveBirthAnchor();
        slot->active = true;
        const float sizeVariation = clamp01(controls.grainSizeVariation);
        float durationScale = 1.0f + (randomUnit() * 2.0f - 1.0f)
            * sizeVariation * 0.9f;
        if (controls.grainProcess == GrainProcess::shrink) {
            const float shrinkPhase = static_cast<float>(grainProcessIndex_ % 8u)
                / 7.0f;
            durationScale *= 1.0f - shrinkPhase * processAmount * 0.85f;
        }
        slot->duration = std::max<std::size_t>(8u,
            static_cast<std::size_t>(static_cast<float>(grainDurationFrames_)
                * std::max(0.08f, durationScale)));
        if(liveView_)slot->duration=std::min(slot->duration,std::max<std::size_t>(8,liveView_.safeFrames));
        slot->position = position;
        const float pitchSpray = clamp(
            controls.grainPitchSpray, 0.0f, 24.0f);
        const float randomSemitones = (randomUnit() * 2.0f - 1.0f)
            * pitchSpray;
        float eventPitch = grainPitch_
            * clamp(controls.notePitch, 0.001f, 512.0f)
            * controls.materialSource.pitch()
            * std::pow(2.0f, randomSemitones / 12.0f);
        if (randomUnit() < clamp01(controls.grainReverseChance)) {
            eventPitch = -eventPitch;
        }
        slot->increment = static_cast<double>(sourceSampleRate_)
            / static_cast<double>(outputSampleRate_)
            * static_cast<double>(eventPitch);
        slot->low = window.low;
        slot->high = window.high;
        slot->seam = joinFrames(window, controls.join);
        slot->lanes = eventLanes;
        slot->gain = grainGain_ * (1.0f - randomUnit()
            * clamp01(controls.grainLevelVariation));
        slot->envelopeSkew = clamp(
            controls.grainEnvelopeSkew, -1.0f, 1.0f);
        const float spread = clamp01(controls.grainStereoSpread);
        const float pan = spread > 0.0f
            ? (randomUnit() * 2.0f - 1.0f) * spread
            : 0.0f;
        constexpr float quarterPi = 0.78539816339744830962f;
        constexpr float rootTwo = 1.41421356237309504880f;
        const float panAngle = (pan + 1.0f) * quarterPi;
        slot->channelGains[0u] = rootTwo * std::cos(panAngle);
        slot->channelGains[1u] = rootTwo * std::sin(panAngle);
        slot->window = controls.grainWindow;
        grainDoubletPosition_ = position;
        if (controls.grainProcess == GrainProcess::doublets) {
            grainDoubletPending_ = !doublet;
        } else {
            grainDoubletPending_ = false;
        }
        if (controls.grainAdvance == GrainAdvance::grain && !doublet) {
            const double sourceAdvance = static_cast<double>(speed_ * travelRate_)
                * static_cast<double>(sourceSampleRate_)
                / static_cast<double>(outputSampleRate_) / width
                * grainIntervalFrames_;
            grainSourcePhase_ = wrapPhase(grainSourcePhase_ + sourceAdvance);
        }
        ++grainSerial_;
        ++grainProcessIndex_;
    }

    void renderGrainsFrame(const Controls& controls, float* wet)
    {
        const Window window = currentEventWindow(controls);
        fieldLow_ = window.low;
        fieldHigh_ = window.high;
        const double width = std::max(1.0, window.high - window.low);
        displayPosition_ = window.low + phase_ * width;

        if (grainCountdown_ <= 0.0) {
            startGrain(controls, window);
            double nextInterval = grainIntervalFrames_;
            if (controls.grainProcess == GrainProcess::doublets) {
                const float separation = 0.5f
                    - clamp01(controls.grainProcessAmount) * 0.4f;
                nextInterval *= grainDoubletPending_
                    ? static_cast<double>(separation)
                    : static_cast<double>(1.0f - separation);
            }
            if (controls.grainTiming == GrainTiming::scatter) {
                const float scatter = clamp01(controls.grainTimingScatter);
                nextInterval *= 1.0 + static_cast<double>(
                    (randomUnit() * 2.0f - 1.0f) * scatter * 0.9f);
            }
            grainCountdown_ += std::max(1.0, nextInterval);
        }
        grainCountdown_ -= 1.0;

        float stereo[kLaneChannels] {};
        float envelopeGainSums[kLaneChannels] {};
        for (auto& grain : grains_) {
            if (!grain.active) {
                continue;
            }
            const float gain = grain.gain * grainEnvelope(grain);
            const ReadHead head = makeEventReadHead(
                grain.position, grain.increment,
                grain.low, grain.high, grain.seam);
            for (std::size_t channel = 0u;
                 channel < kLaneChannels;
                 ++channel) {
                const float sample = liveView_ ? readLiveHead(channel,head.a,head.b,head.mix,head.gain,grain.liveAnchor) : stackMode_
                    ? readLaneBlendHead(channel, head, grain.lanes)
                    : readHead(mapSourceChannel(channel), head);
                const float spatialGain = grain.channelGains[channel];
                stereo[channel] += sample * gain * spatialGain;
                envelopeGainSums[channel] += gain * spatialGain;
            }
            advanceEventPosition(grain.position,
                                 grain.increment,
                                 grain.low,
                                 grain.high,
                                 grain.seam);
            if (++grain.age >= grain.duration) {
                grain.active = false;
            }
        }
        // A live Size/Density move can leave old grains carrying the previous
        // overlap gain while new grains enter with the new one. Keep their
        // continuously varying envelope weights a convex sum so correlated
        // full-scale material cannot briefly overload the output. Grain starts
        // and ends have zero envelope, so this guard introduces no gain step.
        for (std::size_t channel = 0u;
             channel < kLaneChannels;
             ++channel) {
            if (envelopeGainSums[channel] > 1.0f) {
                stereo[channel] /= envelopeGainSums[channel];
            }
        }
        for (std::size_t channel = 0u; channel < kChannels; ++channel) {
            wet[channel] = stereo[channel & 1u];
        }

        const double phaseIncrement = static_cast<double>(speed_ * travelRate_)
            * static_cast<double>(sourceSampleRate_)
            / static_cast<double>(outputSampleRate_) / width;
        phase_ = wrapPhase(phase_ + phaseIncrement);
    }

    void prepareLongGrainControls(const Controls& controls)
    {
        const float durationSeconds
            = clamp(controls.longGrainLengthMs, 250.0f, 12000.0f) * 0.001f;
        longGrainDurationFrames_ = std::max<std::size_t>(8u,
            static_cast<std::size_t>(outputSampleRate_ * durationSeconds));
        longGrainLayerLimit_ = static_cast<std::size_t>(clamp(
            std::round(controls.longGrainLayers), 1.0f,
            static_cast<float>(kLongGrainVoiceCount)));
        const float maximumDurationScale = 1.0f
            + clamp01(controls.longGrainDurationVariation) * 0.75f;
        longGrainIntervalFrames_ = std::max(1.0,
            static_cast<double>(longGrainDurationFrames_)
                * static_cast<double>(maximumDurationScale)
                / static_cast<double>(longGrainLayerLimit_));
        longGrainPitch_ = clamp(controls.longGrainPitch, 0.25f, 4.0f);
    }

    float longGrainEnvelope(const LongGrain& grain) const
    {
        constexpr float pi = 3.14159265358979323846f;
        const float phase = static_cast<float>(grain.age)
            / static_cast<float>(std::max<std::size_t>(
                1u, grain.duration - 1u));
        switch (grain.shape) {
            case LongGrainShape::bell:
                return smoothBell(phase);
            case LongGrainShape::hann:
                return 0.5f - 0.5f * std::cos(2.0f * pi * phase);
            case LongGrainShape::triangle:
                return 1.0f - std::abs(phase * 2.0f - 1.0f);
            case LongGrainShape::plateau: {
                const std::size_t edge = std::max<std::size_t>(1u,
                    std::min(grain.edgeFrames, grain.duration / 2u));
                const float fadeIn = static_cast<float>(grain.age)
                    / static_cast<float>(edge);
                const float fadeOut = static_cast<float>(
                    grain.duration - 1u - grain.age)
                    / static_cast<float>(edge);
                return smoothStep(std::min(fadeIn, fadeOut));
            }
        }
        return 0.0f;
    }

    void startLongGrain(const Controls& controls, Window window)
    {
        LongGrain* slot = nullptr;
        for (std::size_t index = 0u;
             index < longGrainLayerLimit_;
             ++index) {
            if (!longGrains_[index].active) {
                slot = &longGrains_[index];
                break;
            }
        }
        if (!slot) return;
        if (controls.materialSource) {
            controls.materialSource.select(longGrainSerial_ != 0);
            window = materialWindow(controls);
        }

        const double width = std::max(1.0, window.high - window.low);
        const std::size_t layer = longGrainSerial_ % longGrainLayerLimit_;
        const double sourcePhase
            = controls.longGrainAdvance == GrainAdvance::grain
                ? longGrainSourcePhase_ : phase_;
        double origin = sourcePhase;
        switch (controls.longGrainMode) {
            case GrainMode::freeze:
                origin = 0.5;
                break;
            case GrainMode::cloud:
                origin = static_cast<double>(randomUnit());
                break;
            case GrainMode::slice:
                origin = (static_cast<double>(layer) + 0.5)
                    / static_cast<double>(longGrainLayerLimit_);
                break;
            case GrainMode::scan:
                break;
        }
        if(controls.longGrainMode!=GrainMode::scan)origin=wrapPhase(origin+controls.noteStartOffset);
        origin = wrapPhase(origin
            + static_cast<double>(clamp01(controls.longGrainPhaseSpread))
                * static_cast<double>(layer)
                / static_cast<double>(longGrainLayerLimit_));

        float sprayDirection = randomUnit() * 2.0f - 1.0f;
        if (controls.longGrainBias == GrainBias::behind) {
            sprayDirection = -randomUnit();
        } else if (controls.longGrainBias == GrainBias::ahead) {
            sprayDirection = randomUnit();
        }
        origin = wrapPhase(origin + static_cast<double>(sprayDirection)
            * static_cast<double>(clamp01(controls.longGrainSpray)) * 0.5);

        *slot = {};
        slot->liveAnchor=liveBirthAnchor();
        slot->active = true;
        const float durationScale = std::max(0.25f,
            1.0f + (randomUnit() * 2.0f - 1.0f)
                * clamp01(controls.longGrainDurationVariation) * 0.75f);
        slot->duration = std::max<std::size_t>(8u,
            static_cast<std::size_t>(
                static_cast<float>(longGrainDurationFrames_) * durationScale));
        slot->edgeFrames = std::max<std::size_t>(1u,
            static_cast<std::size_t>(outputSampleRate_ * 0.001f
                * clamp(controls.longGrainEdgeMs, 5.0f, 2000.0f)));
        if(liveView_)slot->duration=std::min(slot->duration,std::max<std::size_t>(8,liveView_.safeFrames));
        slot->edgeFrames=std::min(slot->edgeFrames,std::max<std::size_t>(1,slot->duration/2));
        slot->position = window.low + origin * width;
        const float randomSemitones = (randomUnit() * 2.0f - 1.0f)
            * clamp(controls.longGrainPitchSpray, 0.0f, 24.0f);
        float eventPitch = longGrainPitch_
            * clamp(controls.notePitch, 0.001f, 512.0f)
            * controls.materialSource.pitch()
            * std::pow(2.0f, randomSemitones / 12.0f);
        if (randomUnit() < clamp01(controls.longGrainReverseChance)) {
            eventPitch = -eventPitch;
        }
        slot->increment = static_cast<double>(sourceSampleRate_)
            / static_cast<double>(outputSampleRate_)
            * static_cast<double>(eventPitch);
        slot->low = window.low;
        slot->high = window.high;
        slot->seam = joinFrames(window, controls.join);
        slot->lanes = stackMode_
            ? makeNaturalEventLaneBlend(lanePhase_, controls) : LaneBlend {};
        slot->gain = 1.0f - randomUnit()
            * clamp01(controls.longGrainLevelVariation);
        slot->shape = controls.longGrainShape;
        const float spread = clamp01(controls.longGrainSpread);
        const float pan = spread > 0.0f
            ? (randomUnit() * 2.0f - 1.0f) * spread : 0.0f;
        constexpr float quarterPi = 0.78539816339744830962f;
        constexpr float rootTwo = 1.41421356237309504880f;
        const float panAngle = (pan + 1.0f) * quarterPi;
        slot->channelGains[0u] = rootTwo * std::cos(panAngle);
        slot->channelGains[1u] = rootTwo * std::sin(panAngle);

        if (controls.longGrainAdvance == GrainAdvance::grain) {
            const double sourceAdvance = static_cast<double>(speed_ * travelRate_)
                * static_cast<double>(sourceSampleRate_)
                / static_cast<double>(outputSampleRate_) / width
                * longGrainIntervalFrames_;
            longGrainSourcePhase_ = wrapPhase(
                longGrainSourcePhase_ + sourceAdvance);
        }
        ++longGrainSerial_;
    }

    void renderLongGrainsFrame(const Controls& controls, float* wet)
    {
        const Window window = currentEventWindow(controls);
        fieldLow_ = window.low;
        fieldHigh_ = window.high;
        const double width = std::max(1.0, window.high - window.low);
        displayPosition_ = window.low + phase_ * width;

        if (longGrainCountdown_ <= 0.0) {
            startLongGrain(controls, window);
            longGrainCountdown_ += longGrainIntervalFrames_;
        }
        longGrainCountdown_ -= 1.0;

        float stereo[kLaneChannels] {};
        float envelopeGainSums[kLaneChannels] {};
        for (auto& grain : longGrains_) {
            if (!grain.active) continue;
            const float gain = grain.gain * longGrainEnvelope(grain);
            const ReadHead head = makeEventReadHead(
                grain.position, grain.increment,
                grain.low, grain.high, grain.seam);
            for (std::size_t channel = 0u;
                 channel < kLaneChannels;
                 ++channel) {
                const float sample = liveView_ ? readLiveHead(channel,head.a,head.b,head.mix,head.gain,grain.liveAnchor) : stackMode_
                    ? readLaneBlendHead(channel, head, grain.lanes)
                    : readHead(mapSourceChannel(channel), head);
                const float weightedGain = gain * grain.channelGains[channel];
                stereo[channel] += sample * weightedGain;
                envelopeGainSums[channel] += weightedGain;
            }
            advanceEventPosition(grain.position, grain.increment,
                                 grain.low, grain.high, grain.seam);
            if (++grain.age >= grain.duration) grain.active = false;
        }
        for (std::size_t channel = 0u;
             channel < kLaneChannels;
             ++channel) {
            if (envelopeGainSums[channel] > 1.0f) {
                stereo[channel] /= envelopeGainSums[channel];
            }
        }
        for (std::size_t channel = 0u; channel < kChannels; ++channel) {
            wet[channel] = stereo[channel & 1u];
        }

        const double phaseIncrement = static_cast<double>(speed_ * travelRate_)
            * static_cast<double>(sourceSampleRate_)
            / static_cast<double>(outputSampleRate_) / width;
        phase_ = wrapPhase(phase_ + phaseIncrement);
    }

    struct EventRegionSpan {
        const float* points = nullptr;
        std::size_t first = 0, count = 0;
        bool absolute = false;
    };
    EventRegionSpan eventRegionSpan(const Controls& controls, RegionMode mode,
                                    std::size_t lane, const Window& window) const
    {
        if (liveView_ || !stackMode_ || lane >= kStackLanes || mode == RegionMode::equal)
            return {};
        const auto& authored = controls.eventRegions[lane];
        if (authored.points && authored.count && authored.count <= kRegionCount) {
            EventRegionSpan span {authored.points, 0, authored.count, authored.absolute};
            if (span.absolute) {
                const double low = window.low / std::max<std::size_t>(1, sourceFrames_);
                const double high = window.high / std::max<std::size_t>(1, sourceFrames_);
                while (span.first < authored.count && authored.points[span.first + 1] <= low)
                    ++span.first;
                std::size_t end = span.first;
                while (end < authored.count && authored.points[end] < high) ++end;
                span.count = end - span.first;
            }
            return span;
        }
        if (mode != RegionMode::file && laneRegionCounts_[lane])
            return {laneRegionBoundaries_[lane], 0, laneRegionCounts_[lane],
                controls.algorithm == PlaybackAlgorithm::texture};
        return {};
    }

    std::size_t cutRegion(CutupsMode mode, std::size_t regionCount)
    {
        regionCount = std::max<std::size_t>(1u, regionCount);
        switch (mode) {
            case CutupsMode::reverse:
                return regionCount - 1u - cutStep_ % regionCount;
            case CutupsMode::palindrome: {
                if (regionCount <= 1u) return 0u;
                const std::size_t period = (regionCount - 1u) * 2u;
                const std::size_t phase = cutStep_ % period;
                return phase < regionCount ? phase : period - phase;
            }
            case CutupsMode::random:
                return static_cast<std::size_t>(randomUnit()
                    * static_cast<float>(regionCount)) % regionCount;
            case CutupsMode::randomCycle: {
                std::uint8_t bag[kRegionCount] {};
                for (std::size_t index = 0u; index < regionCount; ++index) {
                    bag[index] = static_cast<std::uint8_t>(index);
                }
                std::uint32_t state = 0x51f15e5du
                    ^ static_cast<std::uint32_t>(
                        cutStep_ / regionCount + 1u) * 0x85ebca6bu;
                for (std::size_t remaining = regionCount;
                     remaining > 1u; --remaining) {
                    state ^= state << 13u;
                    state ^= state >> 17u;
                    state ^= state << 5u;
                    std::swap(bag[remaining - 1u], bag[state % remaining]);
                }
                return bag[cutStep_ % regionCount];
            }
            case CutupsMode::walk:
                if (cutStep_ != 0u) {
                    const int move = randomUnit() < 0.5f ? -1 : 1;
                    cutWalkRegion_ = static_cast<std::size_t>((
                        static_cast<int>(cutWalkRegion_) + move
                        + static_cast<int>(regionCount))
                        % static_cast<int>(regionCount));
                }
                return cutWalkRegion_ % regionCount;
            case CutupsMode::forward:
                return cutStep_ % regionCount;
        }
        return 0u;
    }

    std::size_t cutLane(const Controls& controls)
    {
        if (liveView_) return static_cast<std::size_t>(clamp(controls.stackFirstLane,0.f,3.f));
        std::size_t loaded[kStackLanes] {};
        std::size_t count = 0u;
        for (std::size_t lane = 0u; lane < kStackLanes; ++lane)
            if (laneFrames_[lane] != 0u) loaded[count++] = lane;
        if (count == 0u) return kNoLane;
        const auto nearest = [&](int requested) {
            std::size_t best = 0u;
            for (std::size_t index = 1u; index < count; ++index)
                if (std::abs(static_cast<int>(loaded[index]) - requested)
                    < std::abs(static_cast<int>(loaded[best]) - requested)) best = index;
            return best;
        };
        const int base = static_cast<int>(clamp(std::floor(controls.manualLane + 0.5f), 0.0f, 3.0f));
        const int pressure = static_cast<int>(std::floor(clamp01(controls.lanePhaseOffset) * (controls.stackLastLane - controls.stackFirstLane) + 0.5f));
        const bool paused = controls.laneScanPaused;
        const std::size_t voice = static_cast<std::size_t>(std::max(0.0f, std::floor(controls.cutVoiceIndex)));
        constexpr std::size_t cuts[] {0u,1u,2u,3u,4u,8u,16u};
        const std::size_t advance = std::min(static_cast<std::size_t>(controls.cutLaneAdvance), kCutLaneAdvanceCount - 1u);
        const bool baseChanged = base != cutLaneBase_;
        const bool pressureChanged = pressure != cutLanePressure_;
        const bool polyChanged = controls.cutPolyPath != cutLanePoly_;
        const bool orderChanged = controls.cutLaneOrder != cutLaneOrder_;
        const bool overrideChanged = paused && controls.lanePhaseOverride
            && (!cutOverrideValid_ || controls.lanePhaseOverrideValue != cutLastOverride_);
        bool reanchor = false;
        if (overrideChanged) {
            // Hold recall stores the physical sounding lane, independently
            // of pressure, order and per-voice offsets on the new note.
            cutAnchorLane_ = loaded[nearest(static_cast<int>(std::floor(
                clamp01(controls.lanePhaseOverrideValue) * 3.0f + 0.5f)))];
            reanchor = true;
        } else if (!cutHasSelection_ || baseChanged || (!paused && (pressureChanged || polyChanged))) {
            cutAnchorLane_ = initialCutupsLane(controls);
            reanchor = true;
        } else if (orderChanged) {
            cutAnchorLane_ = cutSelectedLane_;
            reanchor = true;
        }
        if (reanchor) cutLaneStep_ = cutLaneCuts_ = 0u;
        if (advance != cutLaneAdvance_) cutLaneCuts_ = 0u;
        if (!paused && !reanchor && cuts[advance] != 0u && cutLaneCuts_ >= cuts[advance]) {
            ++cutLaneStep_;
            cutLaneCuts_ = 0u;
        }

        const std::size_t period = controls.cutLaneOrder == CutLaneOrder::palindrome && count > 1u
            ? (count - 1u) * 2u : count;
        const auto ordered = [&](std::size_t step) {
            switch (controls.cutLaneOrder) {
                case CutLaneOrder::up: return count - 1u - step;
                case CutLaneOrder::palindrome: return step < count ? step : period - step;
                case CutLaneOrder::outsideIn: return step % 2u == 0u ? step / 2u : count - 1u - step / 2u;
                case CutLaneOrder::centerOut: return step % 2u == 0u ? (count - 1u) / 2u - step / 2u
                    : (count - 1u) / 2u + (step + 1u) / 2u;
                default: return step % count;
            }
        };
        std::size_t anchor = 0u;
        while (anchor + 1u < period && loaded[ordered(anchor)] != cutAnchorLane_) ++anchor;
        std::size_t step = cutLaneStep_;
        if (controls.cutPolyPath == CutPolyPath::rotate) step *= 2u;
        else if (controls.cutPolyPath == CutPolyPath::random && step != 0u)
            step += static_cast<std::size_t>(hashUnit(static_cast<std::uint32_t>(voice * 131u + step)) * period);
        std::size_t selected = cutAnchorLane_;
        if (cutLaneStep_ != 0u) {
            selected = controls.cutLaneOrder == CutLaneOrder::random
                ? loaded[static_cast<std::size_t>(hashUnit(static_cast<std::uint32_t>(
                    cutLaneStep_ + voice * 131u + cutAnchorLane_ * 17u)) * count) % count]
                : loaded[ordered((anchor + step) % period)];
        }
        // Loop freezes automatic movement, including random/poly paths.
        // Explicit Lane edits still take effect at the next event.
        if (paused && cutHasSelection_ && !reanchor) selected = cutSelectedLane_;
        cutSelectedLane_ = selected;
        if (!paused && cuts[advance] != 0u) ++cutLaneCuts_;
        cutLaneBase_ = base; cutLanePressure_ = pressure;
        cutLaneOrder_ = controls.cutLaneOrder; cutLanePoly_ = controls.cutPolyPath;
        cutLaneAdvance_ = advance;
        cutOverrideValid_ = paused && controls.lanePhaseOverride;
        cutLastOverride_ = controls.lanePhaseOverrideValue;
        float position=controls.performanceLaneFixed>=0 ? controls.performanceLaneFixed : static_cast<float>(selected);
        position+=(controls.performanceLanePosition-position)*clamp01(controls.performanceLaneAmount);
        std::size_t steered=selected;
        float distance=100;
        for(std::size_t i=0;i<count;++i) {
            const float next=std::abs(static_cast<float>(loaded[i])-position);
            if(next<distance) {steered=loaded[i];distance=next;}
        }
        return steered;
    }

    void beginCut(const Controls& controls, Window window, std::size_t intervalFrames)
    {
        if (controls.materialSource) {
            controls.materialSource.select(cutRepeatIndex_ == 0u && materialCutStarted_);
            window = materialWindow(controls);
            materialCutStarted_ = true;
        }
        const std::size_t requestedJoin = static_cast<std::size_t>(
            outputSampleRate_
            * clamp(controls.cutJoinMs, 0.0f, 100.0f) * 0.001f);
        const std::size_t gate = std::max<std::size_t>(1u,
            static_cast<std::size_t>(static_cast<float>(intervalFrames)
                * clamp(controls.cutGate, 0.05f, 1.0f)));
        const std::size_t join = std::max<std::size_t>(1u,
            std::min(std::max(safetyFadeFrames_, requestedJoin), (gate - 1u) / 2u));
        if (cutCurrent_.active) {
            cutTail_ = cutCurrent_;
            cutTail_.gain *= cutEnvelope(cutCurrent_);
            cutTail_.retiring = true;
            cutTail_.retirementAge = 0u;
            cutTail_.joinFrames = join;
            if(liveView_&&cutTail_.liveLimitFrames)
                cutTail_.joinFrames=std::min(join,std::max<std::size_t>(1,
                    cutTail_.liveLimitFrames>cutTail_.age?cutTail_.liveLimitFrames-cutTail_.age:1));
        } else {
            cutTail_ = {};
        }

        cutCurrent_ = {};
        cutCurrent_.active = true;
        cutCurrent_.liveAnchor = liveBirthAnchor();
        cutCurrent_.liveLimitFrames = liveView_ ? liveView_.safeFrames : 0;
        cutCurrent_.joinFrames = join;
        // At a full gate the outgoing reader must survive until the next
        // event so its retirement fade can overlap the incoming attack.
        // Shorter gates retain the existing fade to silence and silent gap.
        cutCurrent_.gateFrames = gate + (controls.cutGate >= 1.0f ? join : 0u);
        cutCurrent_.lane = controls.materialSource ? static_cast<std::size_t>(controls.sampleLane)
            : stackMode_ ? cutLane(controls) : kNoLane;
        cutSelectedLane_ = cutCurrent_.lane;
        cutHasSelection_ = cutSelectedLane_ < kStackLanes;
        cutCurrent_.gain = 1.0f - randomUnit()
            * clamp01(controls.cutLevelVariation);
        const double width = std::max(1.0, window.high - window.low);
        const auto span = controls.materialSource ? EventRegionSpan{} :
            eventRegionSpan(controls, controls.cutRegionMode, cutCurrent_.lane, window);
        const std::size_t regions = span.count ? span.count
            : static_cast<std::size_t>(clamp(controls.cutRegionCount, 1.0f,
                static_cast<float>(kCutRegionCount)));
        const std::size_t repeats = static_cast<std::size_t>(clamp(
            controls.cutRepeats, 1.0f, 16.0f));
        if (cutRepeatIndex_ == 0u) {
            cutRepeatedRegion_ = cutRegion(controls.cutups, regions);
        }
        const std::size_t region = cutRepeatedRegion_ % regions;
        const double extent = span.absolute ? static_cast<double>(sourceFrames_) : width;
        const double origin = span.absolute ? 0 : window.low;
        const double regionLow = span.count
            ? std::max(window.low, origin + extent * span.points[span.first + region])
            : window.low + region * width / regions;
        const double regionHigh = span.count
            ? std::min(window.high, origin + extent * span.points[span.first + region + 1])
            : regionLow + width / regions;
        const double regionWidth = std::max(1.0, regionHigh - regionLow);
        const bool reverse = randomUnit()
            < clamp01(controls.cutReverseChance);
        cutCurrent_.position = reverse
            ? std::min(window.high - 1.0, regionLow + regionWidth - 1.0)
            : regionLow;
        const float pitchVariation = clamp(
            controls.cutPitchVariation, 0.0f, 24.0f);
        const float semitones = (randomUnit() * 2.0f - 1.0f)
            * pitchVariation;
        const double pitch = static_cast<double>(clamp(
            controls.cutPitch, 0.0625f, 16.0f))
            * controls.materialSource.pitch()
            * std::pow(2.0, static_cast<double>(semitones) / 12.0);
        const float laneRate = cutCurrent_.lane < kStackLanes
            ? laneSampleRates_[cutCurrent_.lane] : sourceSampleRate_;
        const double laneScale = cutCurrent_.lane < kStackLanes
            ? std::max(1.0e-12, lanePositionScales_[cutCurrent_.lane]) : 1.0;
        cutCurrent_.increment = static_cast<double>(laneRate)
            / static_cast<double>(outputSampleRate_) / laneScale * pitch
            * (reverse ? -1.0 : 1.0);
        cutCurrent_.low = window.low;
        cutCurrent_.high = window.high;
        cutCurrent_.seam = joinFrames(window, controls.join);
        if(liveView_) {
            cutCurrent_.gateFrames=std::min(cutCurrent_.gateFrames,std::max<std::size_t>(1,liveView_.safeFrames));
            cutCurrent_.joinFrames=std::min(cutCurrent_.joinFrames,std::max<std::size_t>(1,cutCurrent_.gateFrames/2));
        }

        cutRepeatIndex_ = (cutRepeatIndex_ + 1u) % repeats;
        if (cutRepeatIndex_ == 0u) ++cutStep_;
    }

    std::size_t requestedSampleLane(const Controls& controls) const
    {
        float position=controls.performanceLaneFixed>=0 ? controls.performanceLaneFixed : controls.sampleLane;
        position+=(controls.performanceLanePosition-position)*clamp01(controls.performanceLaneAmount);
        const std::size_t requested = static_cast<std::size_t>(clamp(
            std::floor(position + 0.5f), 0.0f,
            static_cast<float>(kStackLanes - 1u)));
        if (stackMode_ && laneFrames_[requested] != 0u) return requested;
        if (stackMode_) {
            for (std::size_t lane = 0u; lane < kStackLanes; ++lane) {
                if (laneFrames_[lane] != 0u) return lane;
            }
        }
        return kNoLane;
    }

    static bool sameSampleConfig(const SampleReaderConfig& a,
                                 const SampleReaderConfig& b, bool includeWindow = true)
    {
        if(includeWindow && (a.modulatedWindow!=b.modulatedWindow || a.materialPitch!=b.materialPitch))return false;
        if(includeWindow && a.modulatedWindow&&(std::abs(a.window.low-b.window.low)>=1.0||std::abs(a.window.high-b.window.high)>=1.0))return false;
        if(a.mode!=b.mode||a.lane!=b.lane||a.sliced!=b.sliced||a.overrideRegion!=b.overrideRegion)return false;
        if(a.overrideRegion)return a.absoluteRegion==b.absoluteRegion&&a.low==b.low&&a.high==b.high&&a.lead==b.lead;
        return a.regionMode==b.regionMode&&a.regionCount==b.regionCount&&a.slice==b.slice;
    }

    SampleReaderConfig requestedSampleConfig(
        const Controls& controls, bool sliced) const
    {
        SampleReaderConfig config;
        config.mode = controls.sampleMode;
        config.regionMode = controls.sampleRegionMode;
        config.regionCount = static_cast<std::size_t>(clamp(
            std::round(controls.sampleRegionCount), 1.0f,
            static_cast<float>(kRegionCount)));
        config.slice = static_cast<std::size_t>(std::max(
            0.0f, std::floor(controls.sampleSlice)));
        config.lane = requestedSampleLane(controls);
        config.sliced = sliced;
        config.modulatedWindow = !sliced && (controls.sampleWindowModulation || controls.materialSource);
        if (controls.materialSource) {
            config.window = materialWindow(controls);
            config.materialPitch = controls.materialSource.pitch();
        } else if(config.modulatedWindow)config.window=eventWindowInitialized_?eventWindow_:controlWindow(controls);
        if (sliced && controls.sampleRegionOverride) {
            config.overrideRegion = true; config.absoluteRegion = controls.sampleRegionAbsolute;
            config.low = clamp01(controls.sampleRegionLow);
            config.high = clamp01(controls.sampleRegionHigh);
            config.lead = clamp(controls.sampleRegionLead, 0.0f, 1.0f);
        }
        return config;
    }

    void prepareSampleConfig(const Controls& controls, bool sliced)
    {
        requestedSampleConfig_ = requestedSampleConfig(controls, sliced);
        if (!sampleConfigInitialized_) {
            currentSampleConfig_ = pendingSampleConfig_ = requestedSampleConfig_;
            currentSampleMode_ = currentSampleConfig_.mode;
            sampleConfigInitialized_ = true;
            return;
        }
        if (sampleTransitionRemaining_ == 0u
            && !sameSampleConfig(requestedSampleConfig_, currentSampleConfig_)) {
            pendingSampleConfig_ = requestedSampleConfig_;
            sampleConfigPending_ = true;
            sampleTransitionRemaining_ = readerTransitionFrames_ * 2u;
        }
    }

    float sampleTransitionGain()
    {
        if (sampleTransitionRemaining_ == 0u) return 1.0f;
        if (sampleTransitionRemaining_ == readerTransitionFrames_) {
            currentSampleConfig_ = pendingSampleConfig_;
            currentSampleMode_ = currentSampleConfig_.mode;
            noteStartPending_=true;
            phase_ = 0.0;
            sampleDone_ = false;
            sampleConfigPending_ = false;
        }
        if (sampleTransitionRemaining_ > readerTransitionFrames_) {
            return smoothStep(static_cast<float>(
                sampleTransitionRemaining_ - readerTransitionFrames_)
                / static_cast<float>(readerTransitionFrames_));
        }
        return smoothStep(1.0f
            - static_cast<float>(sampleTransitionRemaining_)
                / static_cast<float>(readerTransitionFrames_));
    }

    void advanceSampleTransition()
    {
        if (sampleTransitionRemaining_ != 0u && --sampleTransitionRemaining_ == 0u
            && !sameSampleConfig(requestedSampleConfig_, currentSampleConfig_)) {
            pendingSampleConfig_ = requestedSampleConfig_;
            sampleConfigPending_ = true;
            sampleTransitionRemaining_ = readerTransitionFrames_ * 2u;
        }
    }

    void renderSampleReader(const SampleReaderConfig& config, const Window& requestedWindow,
                            const Controls& controls, double& phase, bool& done,
                            float* wet, bool display)
    {
        const Window &window=config.modulatedWindow?config.window:requestedWindow;
        if(display){
            fieldLow_ = config.sliced && config.overrideRegion && config.absoluteRegion && config.regionMode != RegionMode::equal ? 0.0 : window.low;
            fieldHigh_ = config.sliced && config.overrideRegion && config.absoluteRegion && config.regionMode != RegionMode::equal ? static_cast<double>(sourceFrames_) : window.high;
        }
        const std::size_t lane = config.lane;
        const double fieldWidth = std::max(1.0, window.high - window.low);
        double low = window.low;
        double high = window.high;
        if (config.sliced && config.overrideRegion) {
            const double extent = config.absoluteRegion ? static_cast<double>(sourceFrames_) : fieldWidth;
            const double origin = config.absoluteRegion ? 0.0 : window.low;
            const double nominal = origin + config.low * extent;
            const double limitLow = config.absoluteRegion ? 0.0 : window.low;
            const double limitHigh = config.absoluteRegion ? static_cast<double>(sourceFrames_) : window.high;
            low = std::max(limitLow, nominal - config.lead * sourceFrames_);
            high = std::min(limitHigh, origin + config.high * extent);
            if (high <= low + 0.5) {
                if (display) displayPosition_ = nominal;
                for (std::size_t channel=0; channel<kChannels; ++channel) wet[channel]=0;
                return;
            }
        } else if (config.sliced) {
            const bool transientRegions = lane < kStackLanes
                && config.regionMode == RegionMode::transients
                && laneRegionCounts_[lane] != 0u;
            const std::size_t regions = transientRegions
                ? laneRegionCounts_[lane]
                : config.regionCount;
            const std::size_t region = config.slice % regions;
            const double start = transientRegions
                ? static_cast<double>(laneRegionBoundaries_[lane][region])
                : static_cast<double>(region) / static_cast<double>(regions);
            const double end = transientRegions
                ? static_cast<double>(laneRegionBoundaries_[lane][region + 1u])
                : static_cast<double>(region + 1u) / static_cast<double>(regions);
            low = window.low + fieldWidth * start;
            high = window.low + fieldWidth * end;
        }
        const double width = std::max(1.0, high - low);
        const double laneScale = lane < kStackLanes
            ? std::max(1.0e-12, lanePositionScales_[lane]) : 1.0;
        const float laneRate = lane < kStackLanes
            ? laneSampleRates_[lane] : sourceSampleRate_;
        double increment = static_cast<double>(speed_) * config.materialPitch
            * static_cast<double>(laneRate)
            / static_cast<double>(outputSampleRate_) / laneScale / width;
        // A ping-pong cycle contains both a forward and reverse traversal.
        // Halving its phase rate keeps the audible pitch equal to the other
        // sample modes instead of making both legs run at double speed.
        if (config.mode == SampleMode::pingPong) increment *= 0.5;
        // Sample shares Lanes' pitch-preserving overlap-add ratio. Only the
        // direct Sample reader uses it; Slices retains its existing behavior.
        if (display && !config.sliced) {
            const float target = controls.lanesStretch
                    && std::abs(stretchRatio_ - 1.0f) > 1.0e-4f ? 1.0f : 0.0f;
            stretchMix_ += laneSlew_ * (target - stretchMix_);
        }
        const double pitchIncrement = increment;
        const double transportIncrement = !config.sliced
            ? pitchIncrement + (pitchIncrement /
                static_cast<double>(stretchRatio_) - pitchIncrement)
                    * static_cast<double>(stretchMix_)
            : pitchIncrement;
        // Fade the overlap reader toward the direct reader around unity.
        // Crossing 1x reverses the grain correction direction; retaining the
        // old overlap at that instant would jump between two source offsets.
        const float stretchBlend = stretchMix_ * smoothStep(clamp(
            std::abs(stretchRatio_ - 1.0f) * 4.0f, 0.0f, 1.0f));
        const bool renderStretch = !config.sliced && stretchBlend > 0.001f
            && std::abs(pitchIncrement - transportIncrement) > 1.0e-12;
        const double windowPhase = renderStretch
            ? clamp(static_cast<double>(laneRate) * 0.040 / (width * laneScale),
                    1.0 / width, 0.5)
            : 0.0;
        double readPhase = phase;
        if (config.mode == SampleMode::reverse) {
            readPhase = 1.0 - phase;
        } else if (config.mode == SampleMode::pingPong) {
            readPhase = phase < 0.5 ? phase * 2.0 : 2.0 - phase * 2.0;
        }
        const double position = clamp(low + readPhase * width,
                                      low, std::max(low, high - 1.0));
        const double seam = config.mode == SampleMode::loop
            ? joinFrames({ low, high }, controls.join) : 0.0;
        const ReadHead head = makeEventReadHead(
            position, pitchIncrement, low, high, seam);
        // Both stereo channels use the same two overlap windows and clock.
        // Clamp one-shots at their ends; wrapping a grain there would leak
        // audio from the opposite end before the note has reached it.
        const auto stretchedSample = [&](std::size_t channel, double clock) {
            const double offset = pitchIncrement >= transportIncrement
                ? windowPhase * (1.0 - clock) : windowPhase * clock;
            double grainPhase = phase - offset;
            grainPhase = config.mode == SampleMode::forward
                    || config.mode == SampleMode::reverse
                ? clamp(grainPhase, 0.0, 1.0) : wrapPhase(grainPhase);
            double sourcePhase = grainPhase;
            if (config.mode == SampleMode::reverse) sourcePhase = 1.0 - grainPhase;
            else if (config.mode == SampleMode::pingPong)
                sourcePhase = grainPhase < 0.5 ? grainPhase * 2.0 : 2.0 - grainPhase * 2.0;
            const double sourcePosition = clamp(low + sourcePhase * width,
                low, std::max(low, high - 1.0));
            const ReadHead grainHead = makeEventReadHead(
                sourcePosition, pitchIncrement, low, high, seam);
            return stackMode_ && lane < kStackLanes
                ? readLaneHead(lane, channel & 1u, grainHead)
                    * activeControlsLaneGains_[lane]
                : readHead(mapSourceChannel(channel), grainHead);
        };
        const float firstStretchGain = renderStretch
            ? smoothBell(stretchPhase_) : 1.0f;
        const float secondStretchGain = 1.0f - firstStretchGain;
        if (display) displayPosition_ = position;
        float completionGain = 1.0f;
        if(config.overrideRegion) {
            const double extent=config.absoluteRegion?static_cast<double>(sourceFrames_):fieldWidth;
            const double nominalWidth=std::max(1.0,extent*(config.high-config.low)+config.lead*sourceFrames_);
            const double ramp=std::max(1.0,std::min(nominalWidth,
                static_cast<double>(safetyFadeFrames_)*std::abs(increment)*width));
            completionGain=smoothStep(static_cast<float>(clamp((high-low)/ramp,0.0,1.0)));
        }
        if ((config.mode == SampleMode::forward
                || config.mode == SampleMode::reverse)
            && !done) {
            const double outputFramesRemaining = increment > 0.0
                ? std::max(0.0, 1.0 - phase) / transportIncrement : 0.0;
            completionGain *= smoothStep(static_cast<float>(clamp(
                outputFramesRemaining
                    / static_cast<double>(safetyFadeFrames_),
                0.0, 1.0)));
        }
        for (std::size_t channel = 0u; channel < kChannels; ++channel) {
            if (done) {
                wet[channel] = 0.0f;
            } else if (renderStretch && stretchBlend >= 0.999f) {
                // Full stretch needs only the two overlap readers.
                wet[channel] = 0.0f;
            } else if (stackMode_ && lane < kStackLanes) {
                wet[channel] = readLaneHead(lane, channel & 1u, head)
                    * activeControlsLaneGains_[lane];
            } else {
                wet[channel] = readHead(mapSourceChannel(channel), head);
            }
            if (renderStretch && !done) {
                const float first = stretchedSample(channel, stretchPhase_);
                const float second = stretchedSample(channel,
                    wrapPhase(stretchPhase_ + 0.5));
                const float overlap = first * firstStretchGain
                    + second * secondStretchGain;
                wet[channel] = stretchBlend >= 0.999f ? overlap
                    : wet[channel] + (overlap - wet[channel]) * stretchBlend;
            }
            wet[channel] *= completionGain;
        }
        if (renderStretch && display)
            stretchPhase_ = wrapPhase(stretchPhase_ +
                std::abs(pitchIncrement - transportIncrement) / windowPhase);
        phase += transportIncrement;
        if (config.mode == SampleMode::loop) {
            if (phase >= 1.0) {
                // The incoming seam has already advanced from low to
                // low+seam during the crossfade. Continue there after the
                // first traversal instead of replaying that segment twice.
                const double loopStart = seam / width;
                const double cycle = std::max(1.0 / width, 1.0 - loopStart);
                phase = loopStart + std::fmod(phase - 1.0, cycle);
            }
        } else if (config.mode == SampleMode::pingPong) {
            phase = wrapPhase(phase);
        } else if (phase >= 1.0) {
            phase = 1.0;
            done = true;
        }
    }

    void renderScannedFrame(const Controls& c,float* wet){
        if(!scannedInstrument_.started){
          const auto range=synthPatchRange(c);scannedInstrument_.setPatchRange(range[0],range[1]);
          for(int lane=std::max(0,range[0]);lane<4&&lane<=range[1];++lane){const auto* src=laneData(lane,0);const auto n=laneFrames_[lane];
            scannedInstrument_.hasSample[lane]=src&&n;
            if(src&&n){const float width=clamp(c.field,.02f,1.f),start=clamp(c.locus-width*.5f,0.f,1.f-width);float mean=0,peak=0;
              for(int i=0;i<64;++i){const auto at=std::min(n-1,std::size_t((start+width*float(i)/64)*float(n-1)));const float x=src[at];scannedInstrument_.sampleShape[lane][i]=x;mean+=x;}
              mean/=64;for(auto& x:scannedInstrument_.sampleShape[lane]){x-=mean;peak=std::max(peak,std::abs(x));}if(peak>1e-6f)for(auto& x:scannedInstrument_.sampleShape[lane])x/=(std::max(1.f,peak));
            }
          }
        }
        const auto audio=scannedInstrument_.tick(c.scanned.patches,tableLaneTarget_,c.tableNoteHz,outputSampleRate_,c.laneSlewMs,activeControlsLaneGains_,c.scannedPressure);
        lanePosition_=scannedInstrument_.position;
        for(std::size_t channel=0;channel<kChannels;++channel)wet[channel]=audio[channel&1u];
    }

    static std::array<int, 2> synthPatchRange(const Controls& c) {
        // Each part owns this range for the note lifetime. Voices reset when
        // ownership changes. Keep all reachable patches aging for safe scanning.
        const bool valid = c.stackFirstLane >= 0.f && c.stackLastLane <= 3.f
            && c.stackFirstLane <= c.stackLastLane
            && c.stackFirstLane == std::floor(c.stackFirstLane)
            && c.stackLastLane == std::floor(c.stackLastLane);
        return valid ? std::array<int, 2>{static_cast<int>(c.stackFirstLane), static_cast<int>(c.stackLastLane)}
                     : std::array<int, 2>{0, 3};
    }

    void renderFmFrame(const Controls& c,float* wet,std::size_t frame){
        if(!fmInstrument_.started){fmInstrument_.identity=c.tableNoteSeed;const auto range=synthPatchRange(c);fmInstrument_.setPatchRange(range[0],range[1]);}
        const auto out=fmInstrument_.tick(c.fm.patches,tableLaneTarget_,c.tableNoteHz,outputSampleRate_,c.laneSlewMs,activeControlsLaneGains_);lanePosition_=fmInstrument_.position;
        for(std::size_t ch=0;ch<kChannels;++ch)wet[ch]=out[ch&1u];
        for(int lane=0;lane<4;++lane)tableScope_[lane][frame%128]=fmInstrument_.laneOutput[lane];
    }
    void renderNoiseFrame(const Controls& c,float* wet,std::size_t frame){
        if(!noiseInstrument_.started){noiseInstrument_.identity=c.tableNoteSeed;const auto range=synthPatchRange(c);noiseInstrument_.setPatchRange(range[0],range[1]);}
        const auto out=noiseInstrument_.tick(c.noise.patches,tableLaneTarget_,c.tableNoteHz,outputSampleRate_,c.laneSlewMs,activeControlsLaneGains_);lanePosition_=noiseInstrument_.position;
        for(std::size_t ch=0;ch<kChannels;++ch)wet[ch]=out[ch&1u];
        for(int lane=0;lane<4;++lane)tableScope_[lane][frame%128]=noiseInstrument_.laneOutput[lane];
    }
    void renderPartialsFrame(const Controls& c,float* wet,std::size_t frame){
        if(!partialsInstrument_.started){partialsInstrument_.identity=c.tableNoteSeed;const auto range=synthPatchRange(c);partialsInstrument_.setPatchRange(range[0],range[1]);}
        const auto out=partialsInstrument_.tick(c.partials.patches,tableLaneTarget_,c.tableNoteHz,outputSampleRate_,c.laneSlewMs,activeControlsLaneGains_);lanePosition_=partialsInstrument_.position;
        for(std::size_t ch=0;ch<kChannels;++ch)wet[ch]=out[ch&1u];
        for(int lane=0;lane<4;++lane)tableScope_[lane][frame%128]=partialsInstrument_.laneOutput[lane];
    }
    void renderResonFrame(const Controls& c,float* wet,std::size_t frame){
        if(!resonInstrument_.started){resonInstrument_.identity=c.tableNoteSeed;const auto range=synthPatchRange(c);resonInstrument_.setPatchRange(range[0],range[1]);}
        if(c.resonNoteReleased)resonInstrument_.release();
        const auto out=resonInstrument_.tick(c.reson.patches,tableLaneTarget_,c.tableNoteHz,outputSampleRate_,c.laneSlewMs,activeControlsLaneGains_);lanePosition_=resonInstrument_.position;
        for(std::size_t ch=0;ch<kChannels;++ch)wet[ch]=out[ch&1u];
        for(int lane=0;lane<4;++lane)tableScope_[lane][frame%128]=resonInstrument_.laneOutput[lane];
    }
    void renderLowformFrame(const Controls& c,float* wet,std::size_t frame){
        if(!lowformInstrument_.started){lowformInstrument_.identity=c.tableNoteSeed;const auto range=synthPatchRange(c);lowformInstrument_.setPatchRange(range[0],range[1]);}
        const auto out=lowformInstrument_.tick(c.lowform.patches,tableLaneTarget_,c.tableNoteHz,outputSampleRate_,c.laneSlewMs,activeControlsLaneGains_);lanePosition_=lowformInstrument_.position;
        for(std::size_t ch=0;ch<kChannels;++ch)wet[ch]=out[ch&1u];
        for(int lane=0;lane<4;++lane)tableScope_[lane][frame%128]=lowformInstrument_.laneOutput[lane];
    }
    void renderBoreFrame(const Controls& c,float* wet,std::size_t frame) {
        const auto out=boreInstrument_.tick(c.bore,c.boreGesture,tableLaneTarget_,
            c.tableNoteHz,outputSampleRate_,c.laneSlewMs,activeControlsLaneGains_,c.tableNoteSeed);
        lanePosition_=boreInstrument_.position;
        for(std::size_t ch=0;ch<kChannels;++ch)wet[ch]=out[ch&1u];
        for(int lane=0;lane<4;++lane)tableScope_[lane][frame%128]=boreInstrument_.laneOutput[lane];
    }
    void renderTableFrame(const Controls& c,float* wet,std::size_t frame) {
        if(!tableInstrument_.started){tableInstrument_.identity=c.tableNoteSeed;const auto range=synthPatchRange(c);tableInstrument_.setPatchRange(range[0],range[1]);}
        const auto audio=tableInstrument_.tick(c.table.patches,tableLaneTarget_,c.tableNoteHz,outputSampleRate_,c.laneSlewMs,activeControlsLaneGains_);
        lanePosition_=tableInstrument_.position;
        for(int lane=0;lane<4;++lane)tableScope_[lane][frame%128]=tableInstrument_.laneOutput[lane];
        for(std::size_t channel=0;channel<kChannels;++channel)wet[channel]=audio[channel&1u];
    }

    void renderSampleFrame(const Controls& controls, bool sliced, float* wet)
    {
        const auto& material = controls.materialSource;
        const Window window = currentEventWindow(controls);
        const int slice = material ? material.cursor->slice : -1;
        const bool windowOverlap=!sliced&&(material||controls.sampleWindowModulation||currentSampleConfig_.modulatedWindow
            ||(sampleEditRemaining_&&outgoingEditSample_.modulatedWindow));
        if ((!controls.sampleEditCrossfade || !sliced) && !windowOverlap) {
            sampleEditRemaining_ = 0u;
            prepareSampleConfig(controls, sliced);
            renderSampleReader(currentSampleConfig_,window,controls,phase_,sampleDone_,wet,true);
            return;
        }
        // Editor audition owns one voice and at most two moving readers. Finish
        // each overlap before adopting the newest edit; do not replace its tail
        // with a frozen output sample or restart an overlap on every knob tick.
        requestedSampleConfig_ = requestedSampleConfig(controls,sliced);
        sampleTransitionRemaining_ = 0u; sampleConfigPending_ = false;
        if (!sampleConfigInitialized_) {
            currentSampleConfig_ = requestedSampleConfig_;
            currentSampleMode_ = currentSampleConfig_.mode;
            materialSampleSlice_ = slice;
            sampleConfigInitialized_ = true;
        } else if (sampleEditRemaining_ == 0u
            && (!sameSampleConfig(currentSampleConfig_,requestedSampleConfig_)
                || materialSampleSlice_ != slice)) {
            const bool resetPhase=materialSampleSlice_ != slice || !windowOverlap
                || !sameSampleConfig(currentSampleConfig_,requestedSampleConfig_,false);
            materialSampleSlice_ = slice;
            outgoingEditSample_ = currentSampleConfig_;
            outgoingEditPhase_ = phase_; outgoingEditDone_ = sampleDone_;
            currentSampleConfig_ = requestedSampleConfig_;
            currentSampleMode_ = currentSampleConfig_.mode;
            // Window motion relocates two running readers; it must never
            // retrigger a held one-shot or reset its transport phase.
            if(resetPhase){phase_ = 0.0; sampleDone_ = false;}
            sampleEditRemaining_ = readerTransitionFrames_ * 2u;
        }
        const double oldStretch=stretchPhase_;
        const double previousPhase = phase_;
        renderSampleReader(currentSampleConfig_,window,controls,phase_,sampleDone_,wet,true);
        const double nextStretch=stretchPhase_;
        if (sampleEditRemaining_ != 0u) {
            float outgoing[kChannels] {};
            stretchPhase_=oldStretch;
            renderSampleReader(outgoingEditSample_,window,controls,outgoingEditPhase_,outgoingEditDone_,outgoing,false);
            stretchPhase_=nextStretch;
            if(windowOverlap){const auto old=outgoingEditSample_.modulatedWindow?outgoingEditSample_.window:window;
                fieldLow_=std::min(fieldLow_,old.low);fieldHigh_=std::max(fieldHigh_,old.high);}
            const float mix = smoothStep(1.0f-static_cast<float>(sampleEditRemaining_)
                / static_cast<float>(readerTransitionFrames_*2u));
            for (std::size_t ch=0;ch<kChannels;++ch) wet[ch]=outgoing[ch]+(wet[ch]-outgoing[ch])*mix;
            --sampleEditRemaining_;
        }
        if (material && currentSampleMode_ == SampleMode::loop && sampleEditRemaining_ == 0u
            && phase_ < previousPhase)
            material.select();
    }

    static float cutEnvelope(const CutReader& reader)
    {
        if (reader.age >= reader.gateFrames || reader.gateFrames <= 1u) return 0.0f;
        const float join = static_cast<float>(std::max<std::size_t>(1u, reader.joinFrames));
        return smoothStep(static_cast<float>(reader.age) / join)
            * smoothStep(static_cast<float>(reader.gateFrames - 1u - reader.age) / join);
    }

    static float cutReaderGain(const CutReader& reader)
    {
        if (!reader.active) return 0.0f;
        if (!reader.retiring) return cutEnvelope(reader) * reader.gain;
        const float mix = smoothStep(static_cast<float>(reader.retirementAge)
            / static_cast<float>(std::max<std::size_t>(1u, reader.joinFrames)));
        return (1.0f - mix) * reader.gain;
    }

    float readCut(const CutReader& reader, std::size_t channel) const
    {
        if (!reader.active) {
            return 0.0f;
        }
        const ReadHead head = makeEventReadHead(
            reader.position, reader.increment,
            reader.low, reader.high, reader.seam);
        const float sample = liveView_
            ? readLiveHead(channel,head.a,head.b,head.mix,head.gain,reader.liveAnchor)
            : stackMode_ && reader.lane < kStackLanes
            ? readLaneHead(reader.lane, channel, head)
                * activeControlsLaneGains_[reader.lane]
            : readHead(mapSourceChannel(channel), head);
        return sample * cutReaderGain(reader);
    }

    void advanceCutReader(CutReader& reader)
    {
        if (!reader.active) {
            return;
        }
        advanceEventPosition(reader.position,
                             reader.increment,
                             reader.low,
                             reader.high,
                             reader.seam);
        ++reader.age;
        if (!reader.retiring && reader.age >= reader.gateFrames) {
            reader.active = false;
        }
        if (reader.retiring && ++reader.retirementAge >= reader.joinFrames) {
            reader.active = false;
        }
    }

    void renderCutupsFrame(const Controls& controls, float* wet)
    {
        const Window window = controls.materialSource ? Window{} : smoothEventWindow(controls);
        if (cutCountdown_ <= 0.0) {
            double interval = 1.0;
            if (controls.cutClock == CutClock::tempo) {
                constexpr float beats[kCutDivisionCount] {
                    1.0f, 0.5f, 1.0f / 3.0f, 0.25f,
                    1.0f / 6.0f, 0.125f,
                };
                const std::size_t division = std::min<std::size_t>(
                    static_cast<std::size_t>(controls.cutDivision),
                    kCutDivisionCount - 1u);
                interval = static_cast<double>(outputSampleRate_) * 60.0
                    / static_cast<double>(clamp(
                        controls.cutTempoBpm, 1.0f, 999.0f))
                    * static_cast<double>(beats[division]);
                const float swing = clamp(controls.cutSwing, 0.5f, 0.75f);
                interval *= cutSwingPhase_
                    ? 2.0 * static_cast<double>(1.0f - swing)
                    : 2.0 * static_cast<double>(swing);
                cutSwingPhase_ = !cutSwingPhase_;
                const double beatFrames=static_cast<double>(outputSampleRate_)*60.0/clamp(controls.cutTempoBpm,1.0f,999.0f);
                const double length=interval/beatFrames;
                if(controls.timingWarp)interval=(
                    controls.timingWarp->map(cutWarpBeat_+length,false,controls.timingWarpBeats)
                    -controls.timingWarp->map(cutWarpBeat_,false,controls.timingWarpBeats))*beatFrames;
                cutWarpBeat_+=length;
            } else {
                interval = static_cast<double>(outputSampleRate_)
                    / static_cast<double>(clamp(
                        controls.cutRateHz, 0.25f, 64.0f));
            }
            const float timeVariation = clamp01(controls.cutTimeVariation);
            interval *= 1.0 + static_cast<double>(
                (randomUnit() * 2.0f - 1.0f) * timeVariation * 0.9f);
            const std::size_t intervalFrames = std::max<std::size_t>(1u,
                static_cast<std::size_t>(interval));
            beginCut(controls, window, intervalFrames);
            cutCountdown_ += static_cast<double>(intervalFrames);
        }
        cutCountdown_ -= 1.0;
        fieldLow_ = controls.materialSource ? cutCurrent_.low : window.low;
        fieldHigh_ = controls.materialSource ? cutCurrent_.high : window.high;

        float stereo[kLaneChannels] {};
        for (std::size_t channel = 0u;
             channel < kLaneChannels;
             ++channel) {
            stereo[channel] = readCut(cutTail_, channel)
                + readCut(cutCurrent_, channel);
        }
        for (std::size_t channel = 0u; channel < kChannels; ++channel) {
            wet[channel] = stereo[channel & 1u];
        }
        displayPosition_ = cutCurrent_.position;
        if(liveView_)displayPosition_+=cutCurrent_.liveAnchor-liveView_.anchor;
        advanceCutReader(cutTail_);
        advanceCutReader(cutCurrent_);
    }

    std::size_t wavesetGroupSize(const Controls& controls) const
    {
        const std::size_t requested = static_cast<std::size_t>(clamp(
            std::round(controls.wavesetGroup), 1.0f, 32.0f));
        constexpr std::size_t choices[6u] { 1u, 2u, 4u, 8u, 16u, 32u };
        std::size_t selected = choices[0u];
        for (const std::size_t choice : choices) {
            if (std::abs(static_cast<int>(choice) - static_cast<int>(requested))
                < std::abs(static_cast<int>(selected)
                    - static_cast<int>(requested))) selected = choice;
        }
        return selected;
    }

    WavesetControlState wavesetControlState(
        const Controls& controls) const
    {
        WavesetControlState result;
        result.groupSize = wavesetGroupSize(controls);
        result.repeats = static_cast<std::size_t>(clamp(
            std::round(controls.wavesetRepeats), 1.0f, 16.0f));
        result.stride = static_cast<std::size_t>(clamp(
            std::round(controls.wavesetStride), 1.0f, 16.0f));
        result.advance = controls.wavesetAdvance;
        result.direction = controls.wavesetDirection;
        result.process = sanitizeWavesetProcess(controls.wavesetProcess);
        result.detail = controls.wavesetDetail;
        result.processAmount = clamp01(controls.wavesetProcessAmount);
        result.join = clamp01(controls.join);
        return result;
    }

    static bool sameWavesetStructure(const WavesetControlState& first,
                                      const WavesetControlState& second)
    {
        return first.groupSize == second.groupSize
            && first.repeats == second.repeats
            && first.stride == second.stride
            && first.advance == second.advance
            && first.direction == second.direction
            && first.process == second.process
            && first.detail == second.detail;
    }

    static float wavesetOmitTarget(const WavesetReader& reader)
    {
        std::uint32_t hash = static_cast<std::uint32_t>(
            std::max(0.0, std::floor(reader.groupCursor))) * 747796405u + 2891336453u;
        hash = ((hash >> ((hash >> 28u) + 4u)) ^ hash) * 277803737u;
        hash = (hash >> 22u) ^ hash;
        const float choice = static_cast<float>(hash & 0xffffu) / 65535.0f;
        return choice < reader.processAmount ? 1.0f - reader.processAmount : 1.0f;
    }

    static void updateWavesetProcessOrder(WavesetReader& reader)
    {
        const float order = 2.0f + clamp01(reader.processAmount) * 6.0f;
        reader.processMultiple = std::min<std::size_t>(8u,
            static_cast<std::size_t>(order));
        reader.processFraction = smoothStep(order - reader.processMultiple);
    }

    void glideWavesetControls(WavesetReader& reader, float amount, float join)
    {
        const auto glide = [&](float current, float target) {
            return std::abs(target - current) < 1.0e-6f
                ? target : current + wavesetControlSlew_ * (target - current);
        };
        reader.processAmount = glide(reader.processAmount, amount);
        reader.join = glide(reader.join, join);
        updateWavesetProcessOrder(reader);
        if (reader.process == WavesetProcess::omit)
            reader.omitGain += wavesetControlSlew_ * (wavesetOmitTarget(reader) - reader.omitGain);
    }

    void prepareWavesetControlsBlock(const Controls& requested,
                                     std::size_t, Controls&)
    {
        wavesetRequestedControls_ = wavesetControlState(requested);
        wavesetBlockControls_ = requested;
    }

    float wavesetChannelSample(std::size_t channel, double position,
                               const LaneBlend& lanes) const
    {
        if (!stackMode_) return ThruWavesetBank::read(
            storage_[mapSourceChannel(channel)], sourceFrames_, position);
        const auto lane = std::min(lanes.first, kStackLanes - 1u);
        return ThruWavesetBank::read(laneData(lane, channel),
            laneFrames_[lane], position);
    }

    float wavesetChannelSlope(std::size_t channel, double position,
                              const LaneBlend& lanes) const
    {
        if (!stackMode_) return ThruWavesetBank::slope(
            storage_[mapSourceChannel(channel)], sourceFrames_, position);
        const auto lane = std::min(lanes.first, kStackLanes - 1u);
        return ThruWavesetBank::slope(laneData(lane, channel), laneFrames_[lane], position);
    }

    void cacheWavesetUnit(WavesetUnit& unit,
                         const std::vector<ThruWavesetCrossing>& map,
                         std::size_t index) const
    {
        unit.start = map[index].position;
        unit.end = map[index + 1u].position;
        unit.peak = map[index].peak;
        for (std::size_t ch = 0u; ch < 2u; ++ch) {
            unit.startLevel[ch] = map[index].level[ch];
            unit.endLevel[ch] = map[index + 1u].level[ch];
            unit.startSlope[ch] = map[index].slope[ch];
            unit.endSlope[ch] = map[index + 1u].slope[ch];
        }
    }

    bool buildPreparedWavesetGroup(WavesetReader& reader,
        const WavesetControlState& control, const Window& window,
        std::size_t lane, double cursor, std::size_t exactBase = kNoWavesetUnit,
        bool completeCyclesOnly = false)
    {
        const bool initializeControls = !reader.initialized;
        const auto* bank = wavesetBanks_[lane];
        const std::size_t frames = stackMode_ ? laneFrames_[lane] : sourceFrames_;
        if (bank && bank->frames != frames) bank = nullptr;
        const double scale = sourceFrames_ > 1u
            ? static_cast<double>(frames - 1u) / (sourceFrames_ - 1u) : 1.0;
        const double materialScale = static_cast<double>(frames) / std::max<std::size_t>(1u, sourceFrames_);
        const double low = completeCyclesOnly ? window.low * materialScale : std::floor(window.low * scale);
        const double high = completeCyclesOnly ? window.high * materialScale
            : std::max(low + 1.0, std::floor(window.high * scale));
        const auto detail = std::min<std::size_t>(
            static_cast<std::size_t>(control.detail), 4u);
        const auto* map = bank ? &bank->crossings[detail] : nullptr;
        const bool reusableBounds = reader.initialized && bank
            && reader.mapRevision == bank->revision && reader.detail == control.detail
            && reader.windowLow == low && reader.windowHigh == high;
        std::size_t first = 0u, last = 0u;
        if (map && map->size() > 1u) {
            if (reusableBounds) {
                first = reader.lowUnit;
                last = reader.highUnit;
            } else {
                first = static_cast<std::size_t>(std::lower_bound(map->begin(),
                    map->end(), low, [](const auto& crossing, double position) {
                        return crossing.position < position;
                    }) - map->begin());
                const auto end = std::upper_bound(map->begin(), map->end(), high,
                    [](double position, const auto& crossing) {
                        return position < crossing.position;
                    });
                last = end == map->begin() ? 0u
                    : static_cast<std::size_t>(end - map->begin() - 1u);
            }
        }
        if (completeCyclesOnly && (!map || last <= first)) return false;
        ++wavesetGroupBuilds_;
        reader.availableCycleSpan = map && last > first
            ? (*map)[last].position - (*map)[first].position : high - low;
        reader.sourceFrames = frames;
        reader.sampleRate = stackMode_ ? laneSampleRates_[lane] : sourceSampleRate_;
        reader.mapRevision = bank ? bank->revision : 0u;
        reader.windowLow = low;
        reader.windowHigh = high;
        reader.lowUnit = first;
        reader.highUnit = last;
        reader.requestedGroupSize = control.groupSize;
        reader.groupSize = control.groupSize;
        reader.repeats = control.repeats;
        reader.stride = control.stride;
        reader.advance = control.advance;
        reader.direction = control.direction;
        reader.process = control.process;
        if (initializeControls) {
            reader.processAmount = control.processAmount;
            reader.join = control.join;
        }
        reader.detail = control.detail;
        updateWavesetProcessOrder(reader);
        reader.lanes.first = lane;
        reader.lanes.second = lane;
        reader.referenceChannel = bank ? bank->referenceChannel : 0u;
        reader.cycleOffset = reader.repeatIndex = reader.strongestUnit = 0u;
        reader.initialized = true;
        reader.adjacentUnitValid = false;
        reader.fallback = !map || last <= first;
        if (reader.fallback) {
            reader.groupSize = 1u;
            auto& unit = reader.units[0u];
            const double span = std::min(high - low,
                std::max(4.0, static_cast<double>(reader.sampleRate) * 0.020));
            cursor = std::clamp(cursor, low, std::max(low, high - span));
            unit.start = cursor;
            unit.end = cursor + span;
            unit.peak = 0.0f;
            for (std::size_t ch = 0u; ch < 2u; ++ch) {
                unit.startLevel[ch] = wavesetChannelSample(ch, unit.start, reader.lanes);
                unit.endLevel[ch] = wavesetChannelSample(ch, unit.end, reader.lanes);
                unit.startSlope[ch] = wavesetChannelSlope(ch, unit.start, reader.lanes);
                unit.endSlope[ch] = wavesetChannelSlope(ch, unit.end, reader.lanes);
                unit.peak = std::max(unit.peak, std::max(
                    std::abs(unit.startLevel[ch]), std::abs(unit.endLevel[ch])));
            }
            reader.groupCursor = unit.start;
            if (initializeControls) reader.omitGain = wavesetOmitTarget(reader);
            updateWavesetRate(reader);
            return true;
        }
        const auto count = last - first;
        reader.groupSize = std::min(control.groupSize, count);
        std::size_t base;
        if (exactBase != kNoWavesetUnit) {
            base = first + (exactBase - std::min(exactBase, first)) % count;
        } else {
            base = static_cast<std::size_t>(std::lower_bound(
                map->begin() + first, map->begin() + last, cursor,
                [](const auto& crossing, double position) {
                    return crossing.position < position - 1.0e-7;
                }) - map->begin());
            if (base >= last) base = first;
        }
        reader.baseUnit = base;
        for (std::size_t offset = 0u; offset < reader.groupSize; ++offset) {
            const auto index = first + (base - first + offset) % count;
            cacheWavesetUnit(reader.units[offset], *map, index);
            if (reader.units[offset].peak > reader.units[reader.strongestUnit].peak)
                reader.strongestUnit = offset;
        }
        cacheWavesetUnit(reader.adjacentUnit, *map,
            first + (base - first + reader.groupSize) % count);
        reader.adjacentUnitValid = true;
        reader.groupCursor = reader.units[0u].start;
        if (initializeControls) reader.omitGain = wavesetOmitTarget(reader);
        updateWavesetRate(reader);
        return true;
    }

    std::size_t orderedWavesetIndex(const WavesetReader& reader,
                                    std::size_t offset) const
    {
        const std::size_t count = std::max<std::size_t>(
            1u, reader.groupSize);
        offset %= count;
        switch (reader.direction) {
            case WavesetDirection::reverse:
                return count - 1u - offset;
            case WavesetDirection::pendulum:
                return reader.pendulumForward ? offset
                    : count - 1u - offset;
            case WavesetDirection::shuffle: {
                std::uint32_t mixed = reader.randomState
                    ^ (static_cast<std::uint32_t>(offset) * 0x9e3779b9u
                        + 0x7f4a7c15u);
                mixed ^= mixed >> 16u;
                return static_cast<std::size_t>(mixed) % count;
            }
            case WavesetDirection::forward:
                return offset;
        }
        return offset;
    }

    float wavesetUnitSample(const WavesetReader& reader,
                            std::size_t channel,
                            const WavesetUnit& unit,
                            double phase, float join, bool periodic = true) const
    {
        // Reverse reads include the final endpoint. Periodic folding is only
        // appropriate for repeated copies, never reverse phase 1.0.
        phase = periodic ? phase - std::floor(phase) : clamp(phase, 0.0, 1.0);
        const double length = std::max(1.0, unit.end - unit.start);
        const double position = unit.start + phase * length;
        const auto read = [&](double at) {
            return wavesetChannelSample(channel, at, reader.lanes);
        };
        const float raw = read(position);
        const float start = unit.startLevel[channel & 1u];
        const float end = unit.endLevel[channel & 1u];
        const float boundary = start + (end - start)
            * static_cast<float>(phase);
        // If a cycle repeats before a seam correction could finish, match
        // its endpoints locally. This prevents residual/DC accumulation
        // instead of clipping an ever-growing correction accumulator.
        return raw - boundary * std::max(clamp01(join), reader.endpointJoinFloor);
    }

    const WavesetUnit& adjacentWavesetUnit(const WavesetReader& reader,
                                           std::size_t sourceIndex) const
    {
        if (sourceIndex + 1u < reader.groupSize) {
            return reader.units[sourceIndex + 1u];
        }
        return reader.adjacentUnitValid
            ? reader.adjacentUnit : reader.units[0u];
    }

    static float wavesetCopyWeight(const WavesetReader& reader, std::size_t multiple)
    {
        // Taper ultrasonic added copies rather than folding them back into
        // the audible band when keyboard notes rise. No extra readers.
        const float rate = static_cast<float>(reader.phaseIncrement * multiple);
        return smoothStep((0.48f - rate) / 0.13f);
    }

    float renderWavesetSample(const WavesetReader& reader,
                              std::size_t channel, float join,
                              std::size_t cycleOffset,
                              std::size_t repeatIndex,
                              double oscillatorPhase) const
    {
        const std::size_t index = orderedWavesetIndex(
            reader, cycleOffset);
        const WavesetUnit& unit = reader.units[index];
        const float raw = wavesetUnitSample(reader, channel, unit,
            oscillatorPhase, join);
        const float amount = clamp01(reader.processAmount);
        if (amount <= 0.0f && reader.process != WavesetProcess::omit) return raw;
        const auto blend = [raw, amount](float processed) {
            return raw + (processed - raw) * amount;
        };
        const float processJoin = std::max(join, reader.processJoinFloor);
        switch (reader.process) {
            case WavesetProcess::omit:
                return raw * reader.omitGain;
            case WavesetProcess::replace: {
                return blend(wavesetUnitSample(reader, channel,
                    reader.units[reader.strongestUnit],
                    oscillatorPhase,
                    processJoin));
            }
            case WavesetProcess::envelope: {
                constexpr double pi = 3.14159265358979323846;
                const float envelope = static_cast<float>(std::sin(
                    pi * oscillatorPhase));
                return blend(raw * envelope * envelope);
            }
            case WavesetProcess::multiply: {
                const auto copy = [&](std::size_t multiple) {
                    const float weight = wavesetCopyWeight(reader, multiple);
                    if (weight <= 0.0f) return raw;
                    const float sample = wavesetUnitSample(reader, channel, unit,
                        oscillatorPhase * static_cast<double>(multiple), 1.0f);
                    return raw + (sample - raw) * (amount * weight);
                };
                const float lower = copy(reader.processMultiple);
                if (reader.processFraction <= 0.0f) return lower;
                return lower + (copy(reader.processMultiple + 1u) - lower)
                    * reader.processFraction;
            }
            case WavesetProcess::interpolate: {
                const WavesetUnit& targetUnit
                    = adjacentWavesetUnit(reader, index);
                const float target = wavesetUnitSample(reader, channel,
                    targetUnit, oscillatorPhase, processJoin);
                const float morph = clamp01(static_cast<float>(
                    (static_cast<double>(repeatIndex)
                        + oscillatorPhase)
                    / static_cast<double>(std::max<std::size_t>(1u,
                        reader.repeats))));
                return blend(raw + (target - raw) * morph);
            }
            case WavesetProcess::fractal: {
                float sum = raw;
                float normalization = 1.0f;
                for (std::size_t level = 1u; level <= 4u; ++level) {
                    const std::size_t multiple = 1u << level;
                    const float weight = wavesetCopyWeight(reader, multiple)
                        / static_cast<float>(multiple);
                    if (weight <= 0.0f) continue;
                    sum += wavesetUnitSample(reader, channel, unit,
                        oscillatorPhase
                            * static_cast<double>(multiple), 1.0f)
                        * weight;
                    normalization += weight;
                }
                return blend(sum / normalization);
            }
            case WavesetProcess::harmonic: {
                const std::size_t highest = reader.processMultiple
                    + (reader.processFraction > 0.0f ? 1u : 0u);
                float sum = raw;
                float normalization = 1.0f;
                for (std::size_t harmonic = 2u;
                     harmonic <= highest; ++harmonic) {
                    const float inclusion = harmonic > reader.processMultiple
                        ? reader.processFraction : 1.0f;
                    const float weight = wavesetCopyWeight(reader, harmonic)
                        * inclusion / static_cast<float>(harmonic);
                    if (weight <= 0.0f) continue;
                    sum += wavesetUnitSample(reader, channel, unit,
                        oscillatorPhase
                            * static_cast<double>(harmonic), 1.0f) * weight;
                    normalization += weight;
                }
                return blend(sum / normalization);
            }
            case WavesetProcess::groupReverse: {
                const std::size_t reverse = reader.groupSize - 1u
                    - (cycleOffset % reader.groupSize);
                return blend(wavesetUnitSample(reader, channel,
                    reader.units[orderedWavesetIndex(reader, reverse)],
                    1.0 - oscillatorPhase, processJoin, false));
            }
            case WavesetProcess::cycleReverse:
                return blend(wavesetUnitSample(reader, channel, unit,
                    1.0 - oscillatorPhase, processJoin, false));
            case WavesetProcess::repeat:
                return raw;
        }
        return raw;
    }

    WavesetEdge wavesetUnitEdge(const WavesetReader& reader, const WavesetUnit& unit,
        bool ending, float join, bool reverse = false, std::size_t multiple = 1u) const
    {
        WavesetEdge edge;
        const bool atEnd = ending != reverse;
        const float correction = std::max(clamp01(join), reader.endpointJoinFloor);
        const double length = std::max(1.0, unit.end - unit.start);
        const float rate = static_cast<float>(reader.phaseIncrement * length * multiple)
            * (reverse ? -1.0f : 1.0f);
        for (std::size_t ch = 0u; ch < 2u; ++ch) {
            edge.value[ch] = (atEnd ? unit.endLevel[ch] : unit.startLevel[ch])
                * (1.0f - correction);
            const float slope = atEnd ? unit.endSlope[ch] : unit.startSlope[ch];
            edge.slope[ch] = (slope - (unit.endLevel[ch] - unit.startLevel[ch])
                * correction / static_cast<float>(length)) * rate;
        }
        return edge;
    }

    static WavesetEdge blendWavesetEdges(const WavesetEdge& first,
        const WavesetEdge& second, float mix)
    {
        WavesetEdge edge;
        for (std::size_t ch = 0u; ch < 2u; ++ch) {
            edge.value[ch] = first.value[ch] + (second.value[ch] - first.value[ch]) * mix;
            edge.slope[ch] = first.slope[ch] + (second.slope[ch] - first.slope[ch]) * mix;
        }
        return edge;
    }

    WavesetEdge wavesetBoundary(const WavesetReader& reader, bool ending) const
    {
        const auto index = orderedWavesetIndex(reader, reader.cycleOffset);
        const auto& unit = reader.units[index];
        const auto raw = wavesetUnitEdge(reader, unit, ending,
            reader.fallback ? 1.0f : reader.join);
        if (reader.fallback) return raw;
        const float amount = clamp01(reader.processAmount);
        if (amount <= 0.0f && reader.process != WavesetProcess::omit) return raw;
        const float join = std::max(reader.join, reader.processJoinFloor);
        const auto copy = [&](std::size_t multiple) {
            return wavesetUnitEdge(reader, unit, ending, 1.0f, false, multiple);
        };
        switch (reader.process) {
            case WavesetProcess::repeat: return raw;
            case WavesetProcess::omit: return blendWavesetEdges({}, raw, reader.omitGain);
            case WavesetProcess::replace:
                return blendWavesetEdges(raw, wavesetUnitEdge(reader,
                    reader.units[reader.strongestUnit], ending, join), amount);
            case WavesetProcess::envelope: return blendWavesetEdges(raw, {}, amount);
            case WavesetProcess::multiply: {
                const auto multiplied = [&](std::size_t multiple) {
                    return blendWavesetEdges(raw, copy(multiple),
                        amount * wavesetCopyWeight(reader, multiple));
                };
                const auto lower = multiplied(reader.processMultiple);
                return reader.processFraction > 0.0f
                    ? blendWavesetEdges(lower, multiplied(reader.processMultiple + 1u),
                        reader.processFraction) : lower;
            }
            case WavesetProcess::interpolate: {
                const auto target = wavesetUnitEdge(reader,
                    adjacentWavesetUnit(reader, index), ending, join);
                const float morph = static_cast<float>(reader.repeatIndex + (ending ? 1u : 0u))
                    / std::max<std::size_t>(1u, reader.repeats);
                auto edge = blendWavesetEdges(raw, target, morph * amount);
                for (std::size_t ch = 0u; ch < 2u; ++ch)
                    edge.slope[ch] += (target.value[ch] - raw.value[ch]) * amount
                        * static_cast<float>(reader.phaseIncrement / reader.repeats);
                return edge;
            }
            case WavesetProcess::fractal:
            case WavesetProcess::harmonic: {
                auto sum = raw;
                float normalization = 1.0f;
                const bool fractal = reader.process == WavesetProcess::fractal;
                const auto highest = fractal ? 4u : reader.processMultiple
                    + (reader.processFraction > 0.0f ? 1u : 0u);
                for (std::size_t ordinal = fractal ? 1u : 2u; ordinal <= highest; ++ordinal) {
                    const auto multiple = fractal ? 1u << ordinal : ordinal;
                    const float inclusion = !fractal && multiple > reader.processMultiple
                        ? reader.processFraction : 1.0f;
                    const float weight = wavesetCopyWeight(reader, multiple) * inclusion / multiple;
                    if (weight <= 0.0f) continue;
                    const auto edge = copy(multiple);
                    for (std::size_t ch = 0u; ch < 2u; ++ch) {
                        sum.value[ch] += edge.value[ch] * weight;
                        sum.slope[ch] += edge.slope[ch] * weight;
                    }
                    normalization += weight;
                }
                for (std::size_t ch = 0u; ch < 2u; ++ch) {
                    sum.value[ch] /= normalization;
                    sum.slope[ch] /= normalization;
                }
                return blendWavesetEdges(raw, sum, amount);
            }
            case WavesetProcess::groupReverse: {
                const auto reverse = reader.groupSize - 1u - reader.cycleOffset % reader.groupSize;
                return blendWavesetEdges(raw, wavesetUnitEdge(reader,
                    reader.units[orderedWavesetIndex(reader, reverse)], ending, join, true), amount);
            }
            case WavesetProcess::cycleReverse:
                return blendWavesetEdges(raw,
                    wavesetUnitEdge(reader, unit, ending, join, true), amount);
        }
        return raw;
    }

    double wavesetPhaseIncrement(const WavesetReader& reader) const
    {
        const std::size_t index = orderedWavesetIndex(
            reader, reader.cycleOffset);
        double length = std::max(1.0,
            reader.units[index].end - reader.units[index].start);
        const double amount = static_cast<double>(clamp01(
            reader.processAmount));
        if (reader.process == WavesetProcess::interpolate) {
            const double morph = (static_cast<double>(reader.repeatIndex)
                    + reader.oscillatorPhase)
                / static_cast<double>(std::max<std::size_t>(
                    1u, reader.repeats));
            const WavesetUnit& target = adjacentWavesetUnit(reader, index);
            const double targetLength = std::max(
                1.0, target.end - target.start);
            length += (targetLength - length)
                * clamp(morph * amount, 0.0, 1.0);
        } else if (reader.process == WavesetProcess::groupReverse) {
            const std::size_t reverse = reader.groupSize - 1u
                - (reader.cycleOffset % reader.groupSize);
            const WavesetUnit& target
                = reader.units[orderedWavesetIndex(reader, reverse)];
            const double targetLength = std::max(
                1.0, target.end - target.start);
            length += (targetLength - length) * amount;
        }
        const double requested = static_cast<double>(reader.sampleRate)
            / static_cast<double>(outputSampleRate_)
            * static_cast<double>(speed_) * wavesetNotePitch_ * reader.materialPitch / length;
        // A physical near-Nyquist ceiling also bounds cycle advancement to
        // at most one boundary per output sample, even at extreme MIDI notes.
        return std::min(0.45, requested);
    }

    double updateWavesetRate(WavesetReader& reader) const
    {
        reader.phaseIncrement = wavesetPhaseIncrement(reader);
        // Protection rises continuously as the complete Field loop or an
        // individual repeated cycle becomes short. Neither activation nor
        // deactivation may hard-switch the waveform during a Speed glide.
        const double sourceRate = static_cast<double>(reader.sampleRate)
            / outputSampleRate_ * speed_ * wavesetNotePitch_ * reader.materialPitch;
        const double duration = 1.0 / std::max(1.0e-12, reader.phaseIncrement);
        const auto protection = [&](double frames) {
            return smoothStep(static_cast<float>((2.0 * wavesetMinimumOverlapFrames_ - frames)
                / std::max(1.0, static_cast<double>(wavesetMinimumOverlapFrames_))));
        };
        reader.processJoinFloor = protection(duration);
        const bool contiguous = reader.direction == WavesetDirection::forward
            && reader.repeats == 1u && reader.stride == 1u
            && reader.advance != WavesetAdvance::hold;
        const float loopProtection = protection(reader.availableCycleSpan
            / std::max(1.0e-12, sourceRate));
        reader.endpointJoinFloor = reader.processJoinFloor
            * (contiguous ? loopProtection : 1.0f);
        return reader.phaseIncrement;
    }

    void renderWavesetStereo(const WavesetReader& reader,
                             float* stereo) const
    {
        if (reader.fallback) {
            for (std::size_t channel = 0u;
                 channel < kLaneChannels; ++channel) {
                stereo[channel] = wavesetUnitSample(reader, channel,
                    reader.units[0u], reader.oscillatorPhase, 1.0f);
            }
            return;
        }
        for (std::size_t channel = 0u;
             channel < kLaneChannels; ++channel) {
            stereo[channel] = renderWavesetSample(
                reader, channel, reader.join, reader.cycleOffset,
                reader.repeatIndex, reader.oscillatorPhase);
        }
    }

    void advanceWavesetTransitionReader(WavesetReader& reader,
                                        WavesetSeam& seam, double increment,
                                        const Window& window, std::size_t lane, bool material)
    {
        reader.oscillatorPhase += increment;
        while (reader.oscillatorPhase >= 1.0 - 1.0e-12) {
            const double excessTime = std::max(0.0, reader.oscillatorPhase - 1.0)
                / std::max(1.0e-12, increment);
            const auto endpoint = wavesetBoundary(reader, true);
            const double outgoingIncrement = increment;
            if (++reader.cycleOffset >= reader.groupSize) {
                reader.cycleOffset = 0u;
                if (++reader.repeatIndex >= reader.repeats) {
                    reader.repeatIndex = 0u;
                    advancePreparedWavesetGroup(reader, window, lane, true, material);
                }
            }
            reader.oscillatorPhase = 0.0;
            increment = updateWavesetRate(reader);
            correctWavesetBoundary(reader, seam, endpoint, outgoingIncrement, excessTime);
            reader.oscillatorPhase = excessTime * increment;
        }
    }

    bool wavesetSafeControlPoint(const WavesetLaneState& state) const
    {
        return std::max(std::abs(state.last[0u]), std::abs(state.last[1u]))
            <= 0.0005f;
    }

    void beginWavesetOverlap(WavesetLaneState& state,
                             const WavesetReader& previous)
    {
        if (!previous.initialized || state.overlapRemaining != 0u) return;
        state.tail = previous;
        state.materialTailWindow = state.materialWindow;
        state.tailSeam = state.seam;
        state.seam = {};
        updateWavesetRate(state.tail);
        const double cycleFrames = std::max(1.0 / std::max(1.0e-12, state.tail.phaseIncrement),
            1.0 / std::max(1.0e-12, state.current.phaseIncrement));
        state.overlapLength = static_cast<std::size_t>(clamp(cycleFrames,
            static_cast<double>(wavesetOverlapFrames_),
            static_cast<double>(wavesetMaximumOverlapFrames_)));
        state.overlapRemaining = state.overlapLength;
        ++wavesetOverlapStarts_;
    }

    static float wavesetSeamValue(const WavesetSeam& seam, std::size_t channel,
                                  double frameOffset = 0.0)
    {
        if (seam.length == 0u) return 0.0f;
        const float t = static_cast<float>(clamp((seam.length - seam.remaining
            + seam.fraction + frameOffset) / seam.length, 0.0, 1.0));
        const float inverse = 1.0f - t;
        return inverse * inverse * (seam.offset[channel] * (1.0f + 2.0f * t)
            + seam.slope[channel] * static_cast<float>(seam.length) * t);
    }

    static float wavesetSeamSlope(const WavesetSeam& seam, std::size_t channel,
                                  double frameOffset)
    {
        if (seam.length == 0u) return 0.0f;
        const float t = static_cast<float>(clamp((seam.length - seam.remaining
            + seam.fraction + frameOffset) / seam.length, 0.0, 1.0));
        return seam.offset[channel] * (6.0f * t * (t - 1.0f)) / seam.length
            + seam.slope[channel] * (1.0f - 4.0f * t + 3.0f * t * t);
    }

    static void applyWavesetSeam(WavesetSeam& seam, float* stereo)
    {
        if (seam.remaining == 0u || seam.length == 0u) {
            // Retain the final fractional interval for boundary matching in
            // the previous frame, then retire it before another frame runs.
            seam = {};
            return;
        }
        const float t = static_cast<float>(clamp((seam.length - seam.remaining
            + seam.fraction) / seam.length, 0.0, 1.0));
        const float inverse = 1.0f - t;
        const float levelWeight = inverse * inverse * (1.0f + 2.0f * t);
        const float slopeWeight = inverse * inverse * t * seam.length;
        for (std::size_t ch = 0u; ch < 2u; ++ch)
            stereo[ch] += seam.offset[ch] * levelWeight + seam.slope[ch] * slopeWeight;
        --seam.remaining;
    }

    void applyWavesetOverlap(WavesetLaneState& state, const Window& window,
                              std::size_t lane, float* stereo, bool material)
    {
        if (state.overlapRemaining == 0u) return;
        glideWavesetControls(state.tail, state.tail.processAmount, state.tail.join);
        updateWavesetRate(state.tail);
        float old[2u] {};
        renderWavesetStereo(state.tail, old);
        applyWavesetSeam(state.tailSeam, old);
        const float progress = 1.0f
            - static_cast<float>(state.overlapRemaining - 1u)
                / static_cast<float>(state.overlapLength - 1u);
        // The first half of the prepared Hann table is the same raised
        // cosine, avoiding a transcendental call per lane/voice/sample.
        const float gain = windowTableValue(GrainWindow::hann, progress * 0.5f);
        for (std::size_t ch = 0u; ch < 2u; ++ch)
            stereo[ch] = old[ch] * (1.0f - gain) + stereo[ch] * gain;
        advanceWavesetTransitionReader(state.tail, state.tailSeam,
            state.tail.phaseIncrement, material ? state.materialTailWindow : window, lane, material);
        if (--state.overlapRemaining == 0u) {
            state.tail = {};
            state.tailSeam = {};
            state.overlapLength = 0u;
        }
    }

    void advancePreparedWavesetGroup(WavesetReader& reader,
        const Window& window, std::size_t lane, bool outgoing = false, bool material = false)
    {
        if (reader.direction == WavesetDirection::pendulum)
            reader.pendulumForward = !reader.pendulumForward;
        reader.randomState = reader.randomState * 1664525u + 1013904223u;
        if (reader.advance == WavesetAdvance::hold && !reader.fallback) return;
        const auto* bank = wavesetBanks_[lane];
        // A retired source map cannot be consulted by an outgoing reader.
        // Its cached cycles remain valid for the remainder of the overlap.
        if (outgoing && (bank ? bank->revision : 0u) != reader.mapRevision) return;
        const std::size_t step = reader.groupSize * reader.stride
            * (reader.advance == WavesetAdvance::preserve ? reader.repeats : 1u);
        const std::size_t base = reader.fallback ? kNoWavesetUnit : reader.baseUnit + step;
        double cursor = reader.fallback ? reader.units[0u].end : reader.groupCursor;
        if (cursor >= reader.windowHigh) cursor = reader.windowLow;
        WavesetControlState control;
        control.groupSize = reader.requestedGroupSize;
        control.repeats = reader.repeats;
        control.stride = reader.stride;
        control.advance = reader.advance;
        control.direction = reader.direction;
        control.process = reader.process;
        control.detail = reader.detail;
        control.processAmount = reader.processAmount;
        control.join = reader.join;
        buildPreparedWavesetGroup(reader, control, window, lane, cursor, base, material);
    }

    // Correct actual level/slope seams, preserving natural contiguous audio.
    // The cubic joins the outgoing tangent to the incoming reader and ends
    // at zero value/slope. Duration is bounded by both cycle time and severity.
    void correctWavesetBoundary(const WavesetReader& reader, WavesetSeam& seam,
        const WavesetEdge& outgoing, double outgoingIncrement, double fraction)
    {
        const auto incoming = wavesetBoundary(reader, false);
        const double cycleFrames = 1.0 / std::max(1.0e-12,
            std::max(outgoingIncrement, reader.phaseIncrement));
        // At very short cycles, endpoint protection handles the join; slope
        // repair fades out so it cannot repeatedly accumulate or reshape it.
        const float slopeWeight = smoothStep(static_cast<float>((cycleFrames
            - 2.0 * wavesetMinimumOverlapFrames_) / (2.0 * wavesetMinimumOverlapFrames_)));
        float offset[2u] {}, slope[2u] {};
        float magnitude = 0.0f, slopeMagnitude = 0.0f;
        bool discontinuity = false;
        for (std::size_t ch = 0u; ch < 2u; ++ch) {
            const float delta = outgoing.value[ch] - incoming.value[ch];
            const float derivative = (outgoing.slope[ch] - incoming.slope[ch]) * slopeWeight;
            discontinuity = discontinuity || std::abs(delta) > 1.0e-5f
                || std::abs(derivative) > 1.0e-6f;
            offset[ch] = delta + wavesetSeamValue(seam, ch, -fraction);
            slope[ch] = derivative + wavesetSeamSlope(seam, ch, -fraction);
            magnitude = std::max(magnitude, std::abs(offset[ch]));
            slopeMagnitude = std::max(slopeMagnitude, std::abs(slope[ch]));
        }
        if (!discontinuity) return;
        const float severity = clamp01((magnitude + slopeMagnitude * wavesetMinimumOverlapFrames_) / 0.5f);
        const double desired = outputSampleRate_ * (0.0015 + 0.0035 * severity);
        const double cycleLimit = std::max(static_cast<double>(wavesetMinimumOverlapFrames_),
            cycleFrames * 0.4);
        const double budget = 1.0 + 2.0 * magnitude;
        const double slopeLimit = budget / std::max(1.0e-12f, slopeMagnitude);
        const auto length = static_cast<std::size_t>(std::max(
            static_cast<double>(wavesetMinimumOverlapFrames_),
            std::min({desired, cycleLimit, slopeLimit})));
        for (std::size_t ch = 0u; ch < 2u; ++ch) {
            seam.offset[ch] = offset[ch];
            seam.slope[ch] = clamp(slope[ch], -static_cast<float>(budget / length),
                static_cast<float>(budget / length));
        }
        seam.length = seam.remaining = length;
        // A crossing usually lies between output samples. Evaluate the new
        // correction at the real fractional age, not one sample too early.
        seam.fraction = fraction;
        ++wavesetSeamCorrections_;
    }

    void refreshMaterialWaveset(WavesetLaneState& state, const Controls& controls,
                                std::size_t lane)
    {
        const auto& source = controls.materialSource;
        auto candidate = *source.cursor;
        if (candidate.slice < 0 || (source.advance && (candidate.focus != candidate.selectedFocus
                || state.current.advance != WavesetAdvance::hold))) {
            candidate.select(*source.map, source.spread);
        }
        const auto window = materialWindow(controls, source.map->slices[candidate.slice]);
        auto& reader = state.current;
        if (reader.initialized && candidate.slice == source.cursor->slice
            && reader.materialPitch == candidate.pitchRatio && state.materialWindow.low == window.low && state.materialWindow.high == window.high) {
            *source.cursor = candidate;
            return;
        }
        const auto previous = reader;
        if (!buildPreparedWavesetGroup(reader, wavesetRequestedControls_, window, lane, 0.0,
                                      kNoWavesetUnit, true)) return;
        if (reader.materialPitch != candidate.pitchRatio) {
            reader.materialPitch = candidate.pitchRatio;
            updateWavesetRate(reader);
        }
        reader.oscillatorPhase = 0.0;
        beginWavesetOverlap(state, previous);
        state.materialWindow = window;
        state.active = wavesetRequestedControls_;
        state.waitFrames = 0u;
        *source.cursor = candidate;
    }

    void renderWavesetLane(WavesetLaneState& state, Window window,
        std::size_t lane, float* stereo, const Controls& controls, bool blockStart)
    {
        auto& reader = state.current;
        const auto& requested = wavesetRequestedControls_;
        const bool material = static_cast<bool>(controls.materialSource);
        if (material) {
            if ((!reader.initialized && blockStart)
                || (state.materialGroupBoundary && state.overlapRemaining == 0u)) {
                refreshMaterialWaveset(state, controls, lane);
            }
            state.materialGroupBoundary = false;
            if (!reader.initialized) return;
            window = state.materialWindow;
        }
        const auto* bank = wavesetBanks_[lane];
        const std::uint64_t revision = bank ? bank->revision : 0u;
        const bool change = !sameWavesetStructure(state.active, requested)
            || reader.mapRevision != revision;
        if (!change) {
            state.active.processAmount = requested.processAmount;
            state.active.join = requested.join;
        }
        if (!reader.initialized) {
            state.active = requested;
            const double scale = stackMode_ && sourceFrames_ > 1u
                ? static_cast<double>(laneFrames_[lane] - 1u) / (sourceFrames_ - 1u) : 1.0;
            const double launch = (window.low + clamp(phase_, 0.0, 1.0)
                * (window.high - window.low)) * scale;
            buildPreparedWavesetGroup(reader, requested, window, lane, launch);
            state.waitFrames = 0u;
        } else if (change) {
            ++state.waitFrames;
            const auto maximumWait = static_cast<std::size_t>(outputSampleRate_ * 0.020f);
            if (state.overlapRemaining == 0u && (!material || blockStart) && (state.atBoundary
                || wavesetSafeControlPoint(state) || state.waitFrames >= maximumWait)) {
                const WavesetReader previous = reader;
                const auto index = orderedWavesetIndex(reader, reader.cycleOffset);
                const double cursor = reader.units[index].start;
                const bool rebuild = previous.requestedGroupSize != requested.groupSize
                    || previous.detail != requested.detail || previous.mapRevision != revision;
                const bool ready = !rebuild || buildPreparedWavesetGroup(reader, requested, window, lane, cursor,
                                                kNoWavesetUnit, material);
                if (ready) {
                    state.active = requested;
                    if (!rebuild) {
                        reader.repeats = requested.repeats;
                        reader.stride = requested.stride;
                        reader.advance = requested.advance;
                        reader.direction = requested.direction;
                        reader.process = requested.process;
                    }
                    reader.repeatIndex = std::min(previous.repeatIndex, reader.repeats - 1u);
                    updateWavesetRate(reader);
                    beginWavesetOverlap(state, previous);
                }
                if (ready || blockStart) state.waitFrames = 0u;
            }
        } else state.waitFrames = 0u;
        state.atBoundary = false;
        glideWavesetControls(reader, state.active.processAmount, state.active.join);
        updateWavesetRate(reader);
        renderWavesetStereo(reader, stereo);
        applyWavesetSeam(state.seam, stereo);
        applyWavesetOverlap(state, window, lane, stereo, material);
        state.last[0u] = stereo[0u];
        state.last[1u] = stereo[1u];

        double increment = reader.phaseIncrement;
        reader.oscillatorPhase += increment;
        while (reader.oscillatorPhase >= 1.0 - 1.0e-12) {
            const double excessTime = std::max(0.0, reader.oscillatorPhase - 1.0)
                / std::max(1.0e-12, increment);
            const auto endpoint = wavesetBoundary(reader, true);
            const double outgoingIncrement = increment;
            reader.oscillatorPhase = 0.0;
            state.atBoundary = true;
            if (++reader.cycleOffset >= reader.groupSize) {
                reader.cycleOffset = 0u;
                if (++reader.repeatIndex >= reader.repeats) {
                    reader.repeatIndex = 0u;
                    advancePreparedWavesetGroup(reader, window, lane, false, material);
                    state.materialGroupBoundary = material;
                }
            }
            increment = updateWavesetRate(reader);
            correctWavesetBoundary(reader, state.seam, endpoint, outgoingIncrement, excessTime);
            reader.oscillatorPhase = excessTime * increment;
        }
    }

    void renderWavesetsFrame(const Controls& controls, float* wet, bool blockStart)
    {
        const float notePitch = clamp(wavesetBlockControls_.notePitch, 0.001f, 512.0f);
        if (!wavesetPitchInitialized_) {
            wavesetNotePitch_ = notePitch;
            wavesetPitchInitialized_ = true;
        } else wavesetNotePitch_ += (notePitch - wavesetNotePitch_) * speedSlew_;
        const Window window = controls.materialSource ? Window{} : smoothEventWindow(wavesetBlockControls_);
        fieldLow_ = window.low;
        fieldHigh_ = window.high;
        float mixed[2u] {};
        float strongest = -1.0f;
        const std::size_t count = stackMode_ ? kStackLanes : 1u;
        for (std::size_t lane = 0u; lane < count; ++lane) {
            const float weight = stackMode_ ? laneWeights_[lane] : 1.0f;
            if ((stackMode_ && laneFrames_[lane] == 0u) || weight <= 1.0e-5f) continue;
            float stereo[2u] {};
            if (controls.materialSource && lane != static_cast<std::size_t>(controls.sampleLane)) continue;
            renderWavesetLane(wavesetLanes_[lane], window, lane, stereo, controls, blockStart);
            const float gain = weight * (stackMode_ ? activeControlsLaneGains_[lane] : 1.0f);
            mixed[0u] += stereo[0u] * gain;
            mixed[1u] += stereo[1u] * gain;
            if (gain > strongest) { strongest = gain; wavesetDisplayLane_ = lane; }
        }
        for (std::size_t channel = 0u; channel < kChannels; ++channel)
            wet[channel] = mixed[channel & 1u];
        const auto& display = wavesetLanes_[wavesetDisplayLane_];
        const auto& reader = display.current;
        if (controls.materialSource) {
            fieldLow_ = display.materialWindow.low;
            fieldHigh_ = display.materialWindow.high;
        }
        if (reader.initialized && reader.sourceFrames != 0u) {
            const auto& unit = reader.units[orderedWavesetIndex(reader, reader.cycleOffset)];
            displayPosition_ = (unit.start + reader.oscillatorPhase * (unit.end - unit.start))
                / static_cast<double>(reader.sourceFrames) * sourceFrames_;
        }
    }

    void refreshWavesetTelemetry()
    {
        const auto& state = wavesetLanes_[wavesetDisplayLane_];
        waveset_ = state.current;
        wavesetOverlapFrom_ = state.tail;
        wavesetOverlapRemaining_ = state.overlapRemaining;
        wavesetActiveControls_ = state.active;
        wavesetControlsPending_ = false;
        for (std::size_t lane = 0u; lane < (stackMode_ ? kStackLanes : 1u); ++lane) {
            if (stackMode_ && (laneFrames_[lane] == 0u || laneWeights_[lane] <= 1.0e-5f)) continue;
            if (wavesetLanes_[lane].current.initialized
                && !sameWavesetStructure(wavesetLanes_[lane].active,
                    wavesetRequestedControls_)) wavesetControlsPending_ = true;
        }
    }

    static std::size_t wrapGlitchIndex(std::size_t index)
    {
        return index & (kGlitchBufferFrames - 1u);
    }

    double glitchIntervalFrames(const Controls& controls) const
    {
        if (controls.glitchClock == CutClock::free) {
            return static_cast<double>(outputSampleRate_)
                / static_cast<double>(clamp(
                    controls.glitchRateHz, 0.25f, 64.0f));
        }
        constexpr float beats[kCutDivisionCount] {
            1.0f, 0.5f, 1.0f / 3.0f, 0.25f,
            1.0f / 6.0f, 0.125f,
        };
        const std::size_t division = std::min<std::size_t>(
            static_cast<std::size_t>(controls.glitchDivision),
            kCutDivisionCount - 1u);
        return static_cast<double>(outputSampleRate_) * 60.0
            / static_cast<double>(clamp(
                controls.cutTempoBpm, 1.0f, 999.0f))
            * static_cast<double>(beats[division]);
    }

    bool glitchPatternHit(const Controls& controls, std::size_t step) const
    {
        const std::size_t steps = static_cast<std::size_t>(clamp(
            std::round(controls.glitchSteps), 1.0f, 16.0f));
        const std::size_t pulses = static_cast<std::size_t>(clamp(
            std::round(controls.glitchPulses), 0.0f,
            static_cast<float>(steps)));
        if (pulses == 0u) return false;
        const std::size_t rotate = static_cast<std::size_t>(clamp(
            std::round(controls.glitchRotate), 0.0f, 15.0f)) % steps;
        const std::size_t rotated = (step + steps - rotate) % steps;
        return (rotated * pulses) % steps < pulses;
    }

    struct GlitchSliceSource {
        double start = 0.0, step = 0.0;
        std::size_t lane = kNoLane;
    };

    void prepareMaterialGlitchSlice(const Controls& controls, std::size_t requested,
                                    float jumpChoice)
    {
        const Window window = materialWindow(controls);
        const auto lane = static_cast<std::size_t>(controls.sampleLane);
        const double width = window.high - window.low;
        const double normalStep = laneSampleRates_[lane] / outputSampleRate_
            / std::max(1.0e-12, lanePositionScales_[lane]) * std::max(0.05f, speed_)
            * controls.materialSource.pitch();
        glitchSliceFrames_ = std::max<std::size_t>(8u,
            std::min(requested, static_cast<std::size_t>(width / normalStep)));
        const double step = std::min(normalStep, width / glitchSliceFrames_);
        const double available = std::max(0.0, width - glitchSliceFrames_ * step);
        const double maxJump = controls.glitchMode == GlitchMode::scatter
            || controls.glitchMode == GlitchMode::override
            ? outputSampleRate_ * clamp(controls.glitchJumpMs, 0.0f, 160.0f) * 0.001 * step
            : 0.0;
        const double offset = available - jumpChoice * std::min(available, maxJump);
        glitchMaterialSource_ = { window.low + offset, step, lane };
    }

    void retireGlitch()
    {
        if (!glitchActive_ || glitchSliceFrames_ == 0u) return;
        glitchTailReadStart_ = glitchReadStart_;
        glitchTailMaterialSource_ = glitchMaterialSource_;
        glitchTailSliceFrames_ = glitchSliceFrames_;
        glitchTailRepeatIndex_ = glitchRepeatIndex_;
        glitchTailReadPhase_ = glitchReadPhase_;
        glitchTailReadIncrement_ = glitchReadIncrement_;
        glitchTailMix_ = glitchMix_;
        glitchTailDecay_ = glitchDecay_;
        glitchTailAge_ = 0u;
        glitchTailActive_ = true;
    }

    void beginGlitch(const Controls& controls, std::size_t intervalFrames)
    {
        const bool material = static_cast<bool>(controls.materialSource);
        if (!material && (glitchHistoryFrames_ < 16u
            || (controls.glitchBufferLocked && glitchHistoryFrames_ < kGlitchBufferFrames))) return;
        retireGlitch();
        const std::size_t requested = static_cast<std::size_t>(
            outputSampleRate_ * clamp(
                controls.glitchSliceMs, 2.0f, 160.0f) * 0.001f);
        const std::uint32_t seed = static_cast<std::uint32_t>(clamp(
            std::round(controls.glitchSeed), 1.0f, 9999.0f));
        const std::uint32_t salt = static_cast<std::uint32_t>(
            std::max(0.0f, controls.cutVoiceIndex));
        const std::uint32_t hash = seed * 0x9e3779b9u
            + static_cast<std::uint32_t>(glitchStep_) * 0x85ebca6bu
            + glitchCycle_ * 0xc2b2ae35u + salt * 0x27d4eb2du;
        const float randomA = hashUnit(hash);
        const float randomB = hashUnit(hash ^ 0x68bc21ebu);
        const float randomC = hashUnit(hash ^ 0x02e5be93u);
        if (material) {
            if (!glitchActive_ && !controls.glitchBufferLocked && materialGlitchStarted_) {
                const auto previous = *controls.materialSource.cursor;
                controls.materialSource.select();
                const auto& next = *controls.materialSource.cursor;
                if (next.slice != previous.slice || next.pitchRatio != previous.pitchRatio)
                    glitchSourceCountdown_ = 0u;
            }
            prepareMaterialGlitchSlice(controls, requested, randomA);
            materialGlitchStarted_ = true;
        } else {
            glitchSliceFrames_ = std::max<std::size_t>(8u,
                std::min({ requested, glitchHistoryFrames_, kGlitchBufferFrames - 1u }));
            const std::size_t maximumJump = std::min<std::size_t>(
                glitchHistoryFrames_ - glitchSliceFrames_,
                static_cast<std::size_t>(outputSampleRate_
                    * clamp(controls.glitchJumpMs, 0.0f, 160.0f) * 0.001f));
            std::size_t jump = 0u;
            if (controls.glitchMode == GlitchMode::scatter
                || controls.glitchMode == GlitchMode::override) {
                jump = static_cast<std::size_t>(randomA * static_cast<float>(maximumJump));
            }
            glitchReadStart_ = wrapGlitchIndex(
                glitchWriteIndex_ + kGlitchBufferFrames - glitchSliceFrames_ - jump);
        }
        glitchReadPhase_ = 0.0;
        glitchRepeatIndex_ = 0u;
        glitchRepeatLimit_ = static_cast<std::size_t>(clamp(
            std::round(controls.glitchRepeats), 1.0f, 16.0f));
        if (controls.glitchMode == GlitchMode::stutter) {
            const std::size_t durationRepeats = std::max<std::size_t>(1u,
                intervalFrames / std::max<std::size_t>(1u, glitchSliceFrames_));
            glitchRepeatLimit_ = std::max(glitchRepeatLimit_, durationRepeats + 1u);
        }
        float semitones = (randomB * 2.0f - 1.0f)
            * clamp(controls.glitchPitch, 0.0f, 24.0f);
        if (controls.glitchMode != GlitchMode::override) {
            semitones = 0.0f;
        }
        glitchReadIncrement_ = std::pow(2.0,
            static_cast<double>(semitones) / 12.0);
        if (randomC < clamp01(controls.glitchReverseChance)) {
            glitchReadIncrement_ = -glitchReadIncrement_;
            glitchReadPhase_ = static_cast<double>(glitchSliceFrames_ - 1u);
        }
        glitchActive_ = true;
    }

    void renderGlitchReader(std::size_t readStart,
                            std::size_t sliceFrames,
                            double readPhase,
                            double readIncrement,
                            std::size_t repeatIndex,
                            float mix,
                            float decayControl,
                            const GlitchSliceSource& source,
                            const float* dry,
                            float* stereo) const
    {
        stereo[0u] = dry[0u];
        stereo[1u] = dry[1u];
        if (sliceFrames == 0u) return;
        const double wrappedPhase = readPhase < 0.0
            ? readPhase + static_cast<double>(sliceFrames) : readPhase;
        const std::size_t offset = std::min<std::size_t>(
            static_cast<std::size_t>(wrappedPhase), sliceFrames - 1u);
        const std::size_t read = wrapGlitchIndex(readStart + offset);
        const float decay = std::pow(clamp01(decayControl),
            static_cast<float>(repeatIndex));
        const std::size_t fadeFrames = std::min<std::size_t>(
            std::max<std::size_t>(1u, sliceFrames / 8u),
            static_cast<std::size_t>(outputSampleRate_ * 0.004f));
        const std::size_t age = readIncrement >= 0.0
            ? offset : sliceFrames - 1u - offset;
        const float edge = std::min(1.0f,
            static_cast<float>(std::min(age, sliceFrames - 1u - age))
                / static_cast<float>(fadeFrames));
        const float amount = clamp01(mix) * smoothStep(edge);
        for (std::size_t channel = 0u; channel < kLaneChannels; ++channel) {
            const float captured = source.lane < kStackLanes
                ? sampleLaneAt(source.lane, channel,
                    source.start + std::min(wrappedPhase, double(sliceFrames - 1u)) * source.step)
                : glitchBuffer_[channel][read];
            const float repeated = captured * decay;
            stereo[channel] = dry[channel]
                + (repeated - dry[channel]) * amount;
        }
    }

    // Two bounded window readers feed Glitch's existing repeat buffer. At 1x
    // their overlapping histories align; pitch changes retain the captured
    // source and window until its short crossfade completes.
    std::array<LongGrain,2> glitchSourceHeads_{};
    std::size_t glitchSourceCountdown_=0;
    GlitchSliceSource glitchMaterialSource_{}, glitchTailMaterialSource_{};
    bool materialGlitchStarted_ = false;

    void renderWindowedGlitchSource(const Controls& controls, float* dry) {
        const bool material = static_cast<bool>(controls.materialSource);
        if (material && !glitchActive_ && !controls.glitchBufferLocked
            && controls.materialSource.cursor->focus != controls.materialSource.cursor->selectedFocus) {
            controls.materialSource.select();
            glitchSourceCountdown_ = 0u;
        }
        const auto window=currentEventWindow(controls);
        fieldLow_=window.low;fieldHigh_=window.high;
        if(!glitchSourceCountdown_) {
            for(auto& h:glitchSourceHeads_)if(!h.active) {
                h={};h.active=true;h.liveAnchor=liveBirthAnchor();
                h.low=window.low;h.high=window.high;
                h.position=window.low+clamp(double(controls.noteStartOffset),0.,.99)*(window.high-window.low);
                h.increment=std::max(.05f,speed_);
                double limit = double(liveView_.safeFrames);
                if (material) {
                    const auto lane = static_cast<std::size_t>(controls.sampleLane);
                    h.lanes.first = h.lanes.second = lane;
                    h.increment *= laneSampleRates_[lane] / outputSampleRate_
                        / std::max(1.0e-12, lanePositionScales_[lane]) * controls.materialSource.pitch();
                    limit = double(outputSampleRate_) * .128;
                }
                const double duration=std::min({double(outputSampleRate_)*.128,
                    (window.high-window.low)/h.increment,limit});
                h.duration=std::max<std::size_t>(16,std::size_t(std::max(16.,duration)));
                h.edgeFrames=std::max<std::size_t>(1,std::min(h.duration/4,std::size_t(outputSampleRate_*.005f)));
                h.shape=LongGrainShape::plateau;h.seam=joinFrames(window,controls.join);
                glitchSourceCountdown_=h.duration-h.edgeFrames;
                break;
            }
        }
        if(glitchSourceCountdown_)--glitchSourceCountdown_;
        float sum=0;
        for(auto& h:glitchSourceHeads_)if(h.active) {
            const float gain=longGrainEnvelope(h);sum+=gain;
            const auto head=makeEventReadHead(h.position,h.increment,h.low,h.high,h.seam);
            for(std::size_t ch=0;ch<kChannels;++ch)
                dry[ch] += (material ? readLaneBlendHead(ch, head, h.lanes)
                    : readLiveHead(ch,head.a,head.b,head.mix,head.gain,h.liveAnchor)) * gain;
            displayPosition_ = material ? h.position : h.liveAnchor+h.position-liveBirthAnchor();
            advanceEventPosition(h.position,h.increment,h.low,h.high,h.seam);
            if(++h.age>=h.duration)h.active=false;
        }
        for(std::size_t ch=0;ch<kChannels;++ch)dry[ch]/=std::max(1.f,sum);
    }
    void renderGlitchFrame(const Controls& controls, float join, float* wet)
    {
        Controls source = controls;
        source.motion = MotionMode::forward;
        source.motionSound = MotionSound::continuous;
        float dry[kChannels] {};
        if (liveView_ || source.materialSource) renderWindowedGlitchSource(source,dry);
        else renderContinuousFrame(source, join, false, false, dry);
        if (!glitchControlInitialized_) {
            glitchMix_ = clamp01(controls.glitchMix);
            glitchDecay_ = clamp01(controls.glitchDecay);
            glitchControlInitialized_ = true;
        } else {
            glitchMix_ += controlGainSlew_
                * (clamp01(controls.glitchMix) - glitchMix_);
            glitchDecay_ += controlGainSlew_
                * (clamp01(controls.glitchDecay) - glitchDecay_);
        }

        // A newly started voice always fills one complete short history before
        // honoring a global lock. This keeps notes triggered while locked from
        // inheriting an empty or unusably tiny repeat buffer.
        const bool fillingLockedHistory = controls.glitchBufferLocked
            && glitchHistoryFrames_ < kGlitchBufferFrames;
        if (!controls.materialSource && !glitchActive_
            && (!controls.glitchBufferLocked || fillingLockedHistory)) {
            glitchBuffer_[0u][glitchWriteIndex_] = dry[0u];
            glitchBuffer_[1u][glitchWriteIndex_] = dry[1u];
            glitchWriteIndex_ = wrapGlitchIndex(glitchWriteIndex_ + 1u);
            glitchHistoryFrames_ = std::min(
                kGlitchBufferFrames, glitchHistoryFrames_ + 1u);
        }

        if (glitchCountdown_ <= 0.0) {
            const std::size_t intervalFrames = std::max<std::size_t>(1u,
                static_cast<std::size_t>(glitchIntervalFrames(controls)));
            const std::size_t steps = static_cast<std::size_t>(clamp(
                std::round(controls.glitchSteps), 1.0f, 16.0f));
            const bool hit = glitchPatternHit(controls, glitchStep_);
            const std::uint32_t seed = static_cast<std::uint32_t>(clamp(
                std::round(controls.glitchSeed), 1.0f, 9999.0f));
            const float chance = hashUnit(seed + glitchCycle_ * 257u
                + static_cast<std::uint32_t>(glitchStep_) * 17u);
            if (hit && chance <= clamp01(controls.glitchChance)) {
                beginGlitch(controls, intervalFrames);
            } else if (controls.glitchMode == GlitchMode::stutter) {
                retireGlitch();
                glitchActive_ = false;
            }
            glitchStep_ = (glitchStep_ + 1u) % steps;
            if (glitchStep_ == 0u) ++glitchCycle_;
            glitchCountdown_ += static_cast<double>(intervalFrames);
        }
        glitchCountdown_ -= 1.0;

        float stereo[kLaneChannels] { dry[0u], dry[1u] };
        if (glitchActive_ && glitchSliceFrames_ != 0u) {
            renderGlitchReader(glitchReadStart_, glitchSliceFrames_,
                glitchReadPhase_, glitchReadIncrement_, glitchRepeatIndex_,
                glitchMix_, glitchDecay_, glitchMaterialSource_, dry, stereo);
            if (controls.materialSource)
                displayPosition_ = glitchMaterialSource_.start + glitchReadPhase_ * glitchMaterialSource_.step;
            glitchReadPhase_ += glitchReadIncrement_;
            bool wrapped = false;
            if (glitchReadPhase_ >= static_cast<double>(glitchSliceFrames_)) {
                glitchReadPhase_ -= static_cast<double>(glitchSliceFrames_);
                wrapped = true;
            } else if (glitchReadPhase_ < 0.0) {
                glitchReadPhase_ += static_cast<double>(glitchSliceFrames_);
                wrapped = true;
            }
            if (wrapped) {
                if (controls.materialSource && !controls.glitchBufferLocked && controls.materialSource.advance
                    && controls.materialSource.cursor->focus != controls.materialSource.cursor->selectedFocus) {
                    controls.materialSource.select();
                    prepareMaterialGlitchSlice(controls, glitchSliceFrames_, 0.5f);
                    glitchReadPhase_ = glitchReadIncrement_ < 0.0 ? glitchSliceFrames_ - 1.0 : 0.0;
                    glitchSourceCountdown_ = 0u;
                }
                ++glitchRepeatIndex_;
                if (controls.glitchMode == GlitchMode::divide
                    && glitchSliceFrames_ > 16u) {
                    glitchSliceFrames_ = std::max<std::size_t>(
                        16u, glitchSliceFrames_ / 2u);
                    glitchReadPhase_ = glitchReadIncrement_ < 0.0
                        ? static_cast<double>(glitchSliceFrames_ - 1u) : 0.0;
                }
                if (glitchRepeatIndex_ >= glitchRepeatLimit_) {
                    glitchActive_ = false;
                }
            }
        }
        if (glitchTailActive_ && glitchTailSliceFrames_ != 0u) {
            float tail[kLaneChannels] {};
            renderGlitchReader(glitchTailReadStart_, glitchTailSliceFrames_,
                glitchTailReadPhase_, glitchTailReadIncrement_,
                glitchTailRepeatIndex_, glitchTailMix_, glitchTailDecay_,
                glitchTailMaterialSource_, dry, tail);
            const float transition = smoothStep(static_cast<float>(
                glitchTailAge_) / static_cast<float>(
                    std::max<std::size_t>(1u, safetyFadeFrames_)));
            stereo[0u] = tail[0u] + (stereo[0u] - tail[0u]) * transition;
            stereo[1u] = tail[1u] + (stereo[1u] - tail[1u]) * transition;
            glitchTailReadPhase_ += glitchTailReadIncrement_;
            while (glitchTailReadPhase_
                    >= static_cast<double>(glitchTailSliceFrames_)) {
                glitchTailReadPhase_
                    -= static_cast<double>(glitchTailSliceFrames_);
                ++glitchTailRepeatIndex_;
            }
            while (glitchTailReadPhase_ < 0.0) {
                glitchTailReadPhase_
                    += static_cast<double>(glitchTailSliceFrames_);
                ++glitchTailRepeatIndex_;
            }
            if (++glitchTailAge_ >= safetyFadeFrames_) {
                glitchTailActive_ = false;
            }
        }
        for (std::size_t channel = 0u; channel < kChannels; ++channel) {
            wet[channel] = stereo[channel & 1u];
        }
    }

    void advanceLaneClock()
    {
        if (!stackMode_ && !sourceFree(currentAlgorithm_)) {
            return;
        }
        lanePhase_ += lanePhaseIncrement_;
        if (lanePhase_ >= 1.0f) {
            lanePhase_ -= 1.0f;
        }
    }

    std::size_t mapSourceChannel(std::size_t outputChannel) const
    {
        if (sourceChannels_ <= 1u) {
            return 0u;
        }
        if (sourceChannels_ == 2u) {
            return outputChannel & 1u;
        }
        return outputChannel < sourceChannels_
            ? outputChannel : sourceChannels_ - 1u;
    }

    float* storage_[kChannels] { nullptr, nullptr, nullptr, nullptr };
    std::size_t capacityFrames_ = 0u;
    std::size_t laneCapacityFrames_ = 0u;
#include "thru_new_engines.inc"
#include "thru_stochastic_engine.inc"
#include "thru_pulsar_engine.inc"

    float outputSampleRate_ = 48000.0f;
    std::size_t sourceFrames_ = 0u;
    std::size_t sourceChannels_ = 0u;
    float sourceSampleRate_ = 48000.0f;
    std::size_t recordFrames_ = 0u;
    std::size_t recordChannels_ = 0u;
    std::size_t recordingLane_ = kNoLane;
    std::size_t lastRecordedLane_ = kNoLane;
    float recordPeak_ = 0.0f;
    float recordMeterPeak_ = 0.0f;
    float lastRecordedPeak_ = 0.0f;
    float recordMeterRelease_ = 0.9999f;
    float recordLimiterGain_ = 1.0f;
    float recordLimiterRelease_ = 0.0001f;
    float recordInputGain_ = 1.0f;
    bool recordLimited_ = false;
    bool lastRecordLimited_ = false;
    std::size_t recordInputOffset_ = 0u;
    std::size_t laneFrames_[kStackLanes] {};
    float laneSampleRates_[kStackLanes] {
        48000.0f, 48000.0f, 48000.0f, 48000.0f,
    };
    double lanePositionScales_[kStackLanes] {};
    float laneRegionBoundaries_[kStackLanes][kRegionBoundaryCount] {};
    std::size_t laneRegionCounts_[kStackLanes] {};
    std::size_t referenceLane_ = 0u;
    float lanePosition_ = 0.0f;
    float performanceEventAmount_=0, performanceEventTarget_=0;
    float laneWeights_[kStackLanes] {};
    float laneWeightTargets_[kStackLanes] {};
    float materialLaneGain_ = 1.0f;
    float activeControlsLaneGains_[kStackLanes] {
        1.0f, 1.0f, 1.0f, 1.0f,
    };
    float targetControlsLaneGains_[kStackLanes] {
        1.0f, 1.0f, 1.0f, 1.0f,
    };
    bool noteStartPending_=true;
    double phase_ = 0.0;
    double lanePhase_ = 0.0;
    double lanePhaseIncrement_ = 0.0;
    float laneFrozenPhase_ = 0.0f;
    bool laneScanPaused_ = false;
    double stretchPhase_ = 0.0;
    float stretchMix_ = 0.0f;
    Grain grains_[kGrainVoiceCount] {};
    std::size_t grainVoiceLimit_ = 8u;
    double grainCountdown_ = 0.0;
    bool materialGrainStarted_ = false;
    double grainIntervalFrames_ = 2000.0;
    std::size_t grainDurationFrames_ = 4320u;
    float grainDensityHz_ = 24.0f;
    float grainPitch_ = 1.0f;
    float grainGain_ = 1.0f;
    std::size_t grainSerial_ = 0u;
    std::size_t grainProcessIndex_ = 0u;
    double grainSourcePhase_ = 0.0;
    double grainStutterAnchor_ = -1.0;
    bool grainDoubletPending_ = false;
    double grainDoubletPosition_ = 0.0;
    LongGrain longGrains_[kLongGrainVoiceCount] {};
    double longGrainCountdown_ = 0.0;
    double longGrainIntervalFrames_ = 48000.0;
    std::size_t longGrainDurationFrames_ = 96000u;
    std::size_t longGrainLayerLimit_ = 2u;
    float longGrainPitch_ = 1.0f;
    std::size_t longGrainSerial_ = 0u;
    double longGrainSourcePhase_ = 0.0;
    std::uint8_t sorterRanking_[kRegionCount] {};
    float sorterEnergies_[kRegionCount] {};
    std::size_t sorterRegionCount_ = 0u;
    std::size_t sorterLane_ = kNoLane;
    double sorterWindowLow_ = 0.0;
    double sorterWindowHigh_ = 0.0;
    bool sorterCacheValid_ = false;
    static constexpr std::size_t kGrainWindowTableSize = 257u;
    float grainWindowTables_[kGrainWindowCount][kGrainWindowTableSize] {};
    CutReader cutCurrent_ {};
    CutReader cutTail_ {};
    bool cutHasSelection_ = false;
    bool cutOverrideValid_ = false;
    float cutLastOverride_ = 0.0f;
    std::size_t cutSelectedLane_ = kNoLane, cutAnchorLane_ = kNoLane;
    std::size_t cutLaneStep_ = 0u, cutLaneCuts_ = 0u, cutLaneAdvance_ = 1u;
    int cutLaneBase_ = -1, cutLanePressure_ = -1;
    CutLaneOrder cutLaneOrder_ = CutLaneOrder::down;
    CutPolyPath cutLanePoly_ = CutPolyPath::together;
    double cutCountdown_ = 0.0;
    bool materialCutStarted_ = false;
    double cutWarpBeat_ = 0;
    std::size_t cutStep_ = 0u;
    std::size_t cutWalkRegion_ = 0u;
    std::size_t cutRepeatIndex_ = 0u;
    std::size_t cutRepeatedRegion_ = 0u;
    bool cutSwingPhase_ = false;
    static constexpr std::size_t kGlitchBufferFrames = 8192u;
    static_assert((kGlitchBufferFrames & (kGlitchBufferFrames - 1u)) == 0u,
                  "glitch buffer wrapping requires a power of two");
    float glitchBuffer_[kLaneChannels][kGlitchBufferFrames] {};
    std::size_t glitchWriteIndex_ = 0u;
    std::size_t glitchHistoryFrames_ = 0u;
    std::size_t glitchReadStart_ = 0u;
    std::size_t glitchSliceFrames_ = 0u;
    std::size_t glitchRepeatIndex_ = 0u;
    std::size_t glitchRepeatLimit_ = 0u;
    std::size_t glitchStep_ = 0u;
    std::uint32_t glitchCycle_ = 0u;
    double glitchCountdown_ = 0.0;
    double glitchReadPhase_ = 0.0;
    double glitchReadIncrement_ = 1.0;
    bool glitchActive_ = false;
    std::size_t glitchTailReadStart_ = 0u;
    std::size_t glitchTailSliceFrames_ = 0u;
    std::size_t glitchTailRepeatIndex_ = 0u;
    std::size_t glitchTailAge_ = 0u;
    double glitchTailReadPhase_ = 0.0;
    double glitchTailReadIncrement_ = 1.0;
    float glitchTailMix_ = 1.0f;
    float glitchTailDecay_ = 0.9f;
    float glitchMix_ = 1.0f;
    float glitchDecay_ = 0.9f;
    bool glitchTailActive_ = false;
    bool glitchControlInitialized_ = false;
    const ThruWavesetBank* wavesetBanks_[kStackLanes] {};
    WavesetLaneState wavesetLanes_[kStackLanes] {};
    Controls wavesetBlockControls_ {};
    float wavesetNotePitch_ = 1.0f;
    bool wavesetPitchInitialized_ = false;
    std::size_t wavesetDisplayLane_ = 0u;
    std::uint64_t wavesetGroupBuilds_ = 0u, wavesetOverlapStarts_ = 0u;
    std::uint64_t wavesetSeamCorrections_ = 0u;
    WavesetReader waveset_ {};
    WavesetReader wavesetOverlapFrom_ {};
    WavesetControlState wavesetActiveControls_ {};
    WavesetControlState wavesetRequestedControls_ {};
    bool wavesetControlsPending_ = false;
    std::uint32_t randomState_ = 0x51f15e5du;
    float speed_ = 1.0f;
    float speedSlew_ = 1.0f;
    float join_ = 1.0f;
    float joinSlew_ = 1.0f;
    bool joinInitialized_ = false;
    float stretchRatio_ = 1.0f;
    float stretchRatioTarget_ = 1.0f;
    float stretchRatioSlew_ = 1.0f;
    bool stretchRatioInitialized_ = false;
    float laneSlew_ = 1.0f;
    float lastLaneSlewMs_ = -1.0f;
    float eventWindowSlew_ = 1.0f;
    float motionEnvelopeSlew_ = 1.0f;
    float controlGainSlew_ = 1.0f;
    float motionControlSlew_ = 1.0f;
    float wavesetControlSlew_ = 0.001f;
    std::size_t wavesetOverlapFrames_ = 720u, wavesetMaximumOverlapFrames_ = 1440u;
    std::size_t wavesetMinimumOverlapFrames_ = 32u;
    std::size_t wavesetOverlapRemaining_ = 0u;
    float motionInnerPhase_ = 0.0f;
    float motionOuterPhase_ = 0.5f;
    float motionSoundPhaseIncrement_ = 0.0f;
    float motionSoundPhaseIncrementTarget_ = 0.0f;
    float motionMotorPhaseIncrement_ = 0.0f;
    float motionMotorPhaseIncrementTarget_ = 0.0f;
    float motionPacketDuty_ = 0.65f;
    float motionPacketDutyTarget_ = 0.65f;
    float motionMotorSymmetry_ = 0.5f;
    float motionMotorSymmetryTarget_ = 0.5f;
    float motionTravel_ = 1.0f;
    float motionTravelTarget_ = 1.0f;
    float motionJitter_ = 0.0f;
    float motionJitterTarget_ = 0.0f;
    MotorShape motionMotorShape_ = MotorShape::rounded;
    MotorShape motionShapeTo_ = MotorShape::rounded;
    MotorShape motionShapeTarget_ = MotorShape::rounded;
    std::size_t motionShapeRemaining_ = 0u;
    float motionEnvelope_ = 1.0f;
    double lastMotionPhaseIncrement_ = 0.0;
    float motionInnerRateScale_ = 1.0f;
    MotionSegment motionSegments_[kMotionSegmentSlotCount] {};
    std::uint32_t motionSegmentAge_ = 0u;
    double motionEventPhase_ = 0.0;
    std::size_t motionEventRepeatIndex_ = 0u;
    double motionEventBasePosition_ = 0.5;
    float motionEventRateScale_ = 1.0f;
    std::uint32_t motionSeed_ = 1u;
    std::uint32_t pendingMotionSeed_ = 1u;
    bool motionSeedPending_ = false;
    std::size_t motionSeedTransitionRemaining_ = 0u;
    bool motionControlsInitialized_ = false;
    std::uint32_t motionRandomCycle_ = 0u;
    bool motionEventStarted_ = false;
    bool motionPacketEvent_ = false;
    bool motionTurnEvent_ = false;
    bool motionPathForward_ = true;
    double displayPosition_ = 0.0;
    double fieldLow_ = 0.0;
    double fieldHigh_ = 0.0;
    Window currentWindow_ {};
    Window fromWindow_ {};
    Window toWindow_ {};
    Window eventWindow_ {};
    MotionMode currentMode_ = MotionMode::forward;
    MotionMode fromMode_ = MotionMode::forward;
    MotionMode toMode_ = MotionMode::forward;
    MotionMode requestedMode_ = MotionMode::forward;
    MotionSound currentMotionSound_ = MotionSound::continuous;
    MotionSound pendingMotionSound_ = MotionSound::continuous;
    bool motionSoundChangePending_ = false;
    SampleMode currentSampleMode_ = SampleMode::forward;
    SampleReaderConfig currentSampleConfig_ {};
    SampleReaderConfig requestedSampleConfig_ {};
    SampleReaderConfig pendingSampleConfig_ {};
    SampleReaderConfig outgoingEditSample_ {};
    double outgoingEditPhase_ = 0.0;
    bool outgoingEditDone_ = false;
    std::size_t sampleEditRemaining_ = 0u;
    bool sampleConfigInitialized_ = false;
    int materialSampleSlice_ = -1;
    bool sampleConfigPending_ = false;
    PlaybackAlgorithm currentAlgorithm_ = PlaybackAlgorithm::motion;
    PlaybackAlgorithm pendingAlgorithm_ = PlaybackAlgorithm::motion;
    PlaybackAlgorithm requestedAlgorithm_ = PlaybackAlgorithm::motion;
    std::size_t windowFadeFrames_ = 1440u;
    std::size_t windowFadeRemaining_ = 0u;
    std::size_t retriggerFadeFrames_ = 144u;
    std::size_t retriggerFadeRemaining_ = 0u;
    std::size_t retriggerTransitionFrames_ = 240u;
    std::size_t retriggerTransitionRemaining_ = 0u;
    std::size_t safetyFadeFrames_ = 144u;
    std::size_t readerTransitionFrames_ = 240u;
    std::size_t motionSoundTransitionRemaining_ = 0u;
    std::size_t sampleTransitionRemaining_ = 0u;
    double pendingSeekPhase_ = 0.0;
    bool seekPending_ = false;
    std::size_t algorithmFadeFrames_ = 480u;
    std::size_t algorithmFadeRemaining_ = 0u;
    bool inaudibleNoteStart_ = false;
    std::size_t recordTransitionFrames_ = 240u;
    std::size_t recordTransitionRemaining_ = 0u;
    LaneTransition laneTransition_ = LaneTransition::none;
    std::size_t transitionLane_ = kNoLane;
    std::size_t transitionFrames_ = 0u;
    float transitionSampleRate_ = 48000.0f;
    double movingCenterTarget_ = 0.0;
    float lastControlLocus_ = -1.0f;
    bool prepared_ = false;
    s3g_thru_table::Instrument tableInstrument_;
    s3g_thru_scanned::Instrument scannedInstrument_;
    s3g_thru_fm::Instrument fmInstrument_;
    s3g_thru_noise::Instrument noiseInstrument_;
    s3g_thru_partials::Instrument partialsInstrument_;
    s3g_thru_reson::Instrument resonInstrument_;
    s3g_thru_lowform::Instrument lowformInstrument_;
    s3g_thru_bore::Instrument boreInstrument_;
    float tableLaneTarget_=0;
    std::array<std::array<float,128>,4> tableScope_{};
    bool playing_ = false;
    bool recording_ = false;
    bool recordWriteActive_ = false;
    bool windowInitialized_ = false;
    bool eventWindowInitialized_ = false;
    bool movingCenterInitialized_ = false;
    bool stackMode_ = false;
    bool laneWeightsInitialized_ = false;
    bool sampleDone_ = false;
};

} // namespace s3g_daisy
