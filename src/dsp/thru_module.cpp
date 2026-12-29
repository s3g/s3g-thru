#include "sample_motion_app.h"
#include "thru_slice_model.h"
#include "thru_wave_markers.h"
#include "thru_storage.h"
#include "thru_project_zip.h"
#include <sys/statvfs.h>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "thru_waveset_worker.h"
#include "thru_midi_parameters.h"
#include "thru_midi_custom.h"
#include "thru_nano_profile.h"
#include "thru_e16_adaptive.h"
#include "thru_midi_decoder.h"
#include "thru_output_limiter.h"
#include "thru_reson_density.h"
#include "thru_lofi.h"
#include "thru_part_effects.h"
#include "thru_drive.h"
#include "thru_reverb.h"
#include "thru_layers.h"
#include "thru_control_lfo.h"
#include "thru_table_scope.h"
#include "thru_control_lfo_mapping.h"
#include "thru_sequence.h"
#include "thru_sample_analysis.h"
#include "thru_sequence_generate.h"
#include "thru_synth_worker.h"
#include "thru_synth_session.h"
#include "thru_naming.h"
#include "thru_composer_archive.h"
#include <tuple>
#include "thru_sequence_mix.h"
#include <bitset>
#include "thru_effect_order.h"
#include "thru_background_thread.h"
#include "thru_thread_signal.h"
#include "thru_audio_float.h"
#include "thru_fade_lookahead.h"
#include "thru_schwung_abi.h"

#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <cctype>
#include <memory>
#include <new>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#include <type_traits>

namespace {

using Engine = s3g_daisy::SampleMotionApp;
static_assert(s3g_thru_lfo::engineCount==Engine::kPlaybackAlgorithmCount,
              "LFO validation must cover every playback engine");
bool readRenderCpuClock(timespec& value);
std::uint64_t elapsedNanos(const timespec& before,const timespec& after);
void recordMaximum(std::atomic<std::uint64_t>& maximum,std::uint64_t value);

constexpr std::size_t kLaneCount = Engine::kStackLanes;
constexpr std::size_t kChannelCount = Engine::kChannels;
constexpr std::size_t kBlockFrames = MOVE_FRAMES_PER_BLOCK;
constexpr std::size_t kLaneSeconds = 12u;
constexpr std::size_t kWaveBins = 112u;
constexpr std::size_t kWaveTextSize = kLaneCount * kWaveBins * 2u
    + (kLaneCount - 1u) + 1u;
constexpr std::size_t kVoiceCount = 8u;
constexpr std::size_t kRollCount = 8u;
constexpr float kMaximumRollSeconds = 1.5f;
constexpr std::size_t kClipBankCount = 4u;
constexpr std::size_t kClipsPerBank = 16u;
constexpr std::size_t kClipSlotCount = kClipBankCount * kClipsPerBank;
constexpr std::size_t kClipChainLength = 64u;
constexpr std::size_t kSavedChainCount = 16u;
constexpr std::size_t kLegacyChainLength = 16u;
constexpr std::size_t kCueCount = 8u;
constexpr std::size_t kClipNoteCapacity = 1024u;
constexpr std::size_t kClipPointCapacity = 8192u;
constexpr std::uint8_t kClipTakeLimit = 255u;
constexpr std::uint32_t kClipMinimumDurationMs = 50u;
constexpr std::uint32_t kClipMaximumDurationMs = 120000u;
// Authored Sequence clips may span 64 beats at 1 BPM; live capture remains capped above.
constexpr std::uint32_t kClipMaximumStoredDurationMs = 64u * 60000u;
constexpr int kFirstPadNote = 68;
constexpr int kLastPadNote = 99;
constexpr int kDeleteControlChange = 119; // Move's X key; Menu is CC 50.
constexpr int kPadColumns = 8;
constexpr int kPadRowInterval = 5;
constexpr int kPadBaseNote = 48;
constexpr std::uint32_t kClipBankVersion = 80u;
constexpr std::size_t kPersistencePathSize = 768u;
// Numeric engine state plus all clip, chain and Bank labels plus the project title.
constexpr std::size_t kStateTextSize = 196608u;
constexpr std::size_t kWavIoFrames = 512u;
constexpr std::size_t kLibraryCopyFrames = 4096u;
constexpr std::uint64_t kAnyPersistenceGeneration = ~std::uint64_t { 0u };
constexpr const char* kSampleLibraryRoot = "/data/UserData/UserLibrary/Samples/";
constexpr float kOutputCeiling = 0.8912509381337456f; // -1 dBFS
constexpr float kProgramCompressorThreshold = 0.251188643150958f; // -12 dBFS
constexpr float kProgramMakeupGain = 1.4125375446227544f; // +3 dB
constexpr float kCueZeroCrossingWindowSeconds = 0.010f;
constexpr float kBankMinimumCaptureSeconds = 0.250f;
constexpr float kBankCaptureSilenceFloor = 0.0000316227766f; // -90 dBFS peak, either channel.

using WaveBins = std::array<std::int8_t, kWaveBins>;

enum class LaneSourceKind : std::uint8_t {
    file = 0u,
    capture,
    empty,
};

enum class PadMode : std::uint8_t {
    keys = 0u,
    slices,
    cues,
    rolls,
};

enum class PadScale : std::uint8_t {
    chromatic = 0u,
    major,
    minor,
    dorian,
    mixolydian,
    lydian,
    phrygian,
    locrian,
    wholeTone,
    halfWholeDiminished,
    wholeHalfDiminished,
    minorBlues,
    minorPentatonic,
    majorPentatonic,
    harmonicMinor,
    harmonicMajor,
    dorianSharpFour,
    phrygianDominant,
    melodicMinor,
    lydianAugmented,
    lydianDominant,
    superLocrian,
    eightToneSpanish,
    bhairav,
    hungarianMinor,
};

struct ScaleDefinition {
    std::array<std::uint8_t, 12u> intervals {};
    std::uint8_t count = 0u;
};

// Current 12-TET scale menu shared by Ableton Live and Push. Chromatic keeps
// the legacy isomorphic semitone grid; the named scales use folded degrees.
constexpr ScaleDefinition kScaleDefinitions[] {
    {{{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}}, 12},
    {{{0, 2, 4, 5, 7, 9, 11}}, 7},
    {{{0, 2, 3, 5, 7, 8, 10}}, 7},
    {{{0, 2, 3, 5, 7, 9, 10}}, 7},
    {{{0, 2, 4, 5, 7, 9, 10}}, 7},
    {{{0, 2, 4, 6, 7, 9, 11}}, 7},
    {{{0, 1, 3, 5, 7, 8, 10}}, 7},
    {{{0, 1, 3, 5, 6, 8, 10}}, 7},
    {{{0, 2, 4, 6, 8, 10}}, 6},
    {{{0, 1, 3, 4, 6, 7, 9, 10}}, 8},
    {{{0, 2, 3, 5, 6, 8, 9, 11}}, 8},
    {{{0, 3, 5, 6, 7, 10}}, 6},
    {{{0, 3, 5, 7, 10}}, 5},
    {{{0, 2, 4, 7, 9}}, 5},
    {{{0, 2, 3, 5, 7, 8, 11}}, 7},
    {{{0, 2, 4, 5, 7, 8, 11}}, 7},
    {{{0, 2, 3, 6, 7, 9, 10}}, 7},
    {{{0, 1, 4, 5, 7, 8, 10}}, 7},
    {{{0, 2, 3, 5, 7, 9, 11}}, 7},
    {{{0, 2, 4, 6, 8, 9, 11}}, 7},
    {{{0, 2, 4, 6, 7, 9, 10}}, 7},
    {{{0, 1, 3, 4, 6, 8, 10}}, 7},
    {{{0, 1, 3, 4, 5, 6, 8, 10}}, 8},
    {{{0, 1, 4, 5, 7, 8, 11}}, 7},
    {{{0, 2, 3, 6, 7, 8, 11}}, 7},
};

enum class LaneVariation : std::uint8_t {
    manual = 0u,
    cycle,
    random,
    noRepeat,
    velocity,
};

struct RegionMap {
    std::array<float, Engine::kRegionBoundaryCount> boundaries {};
    std::array<float, Engine::kRegionBoundaryCount> onsets {};
    std::size_t count = 0u;
};

enum class ClipRecordMode : std::uint8_t {
    replace = 0u,
    overdub,
};

enum class ClipTimingMode : std::uint8_t {
    free = 0u,
    beatSync,
};

enum class LaunchQuantize : std::uint8_t {
    off = 0u,
    beat,
    bar,
};

enum class ClipPointType : std::uint8_t {
    parameter = 0u,
    pressure,
    stackPosition,
    stackHold,
    rollPosition,
    rollLanePosition,
    partParameter,
    partHold,
    performance,
    stackPath,
    notePressure,
    midiExpression,
    layersParameter, layersBaseline, sequenceLane, sequenceRecipe, controlLfo, pooledLfo, tableParameter, scannedParameter, fmParameter, noiseParameter, resonParameter, partialsParameter, lowformParameter, resonDensity, sourceParameter, timing, boreParameter,
};

struct VoiceEntryVariation {
    int octave=0;
    float position=0,stack=0,pan=0;
};

std::atomic<std::uint32_t> composerEventCounter{1};
static std::uint32_t nextComposerEventId(){const auto id=composerEventCounter.fetch_add(1,std::memory_order_relaxed);return id?id:composerEventCounter.fetch_add(1,std::memory_order_relaxed);}

struct ClipNote {
    std::uint32_t startMs = 0u;
    std::uint32_t durationMs = 1u;
    std::uint8_t note = 60u;
    std::uint8_t velocity = 100u;
    std::uint8_t sourcePad = 255u;
    std::uint8_t take = 0u;
    std::uint8_t engineSlot = 255u, engineAlgorithm = 255u;
    VoiceEntryVariation engineVariation {};
    float initialPressure=0;
    std::uint8_t part = 0u; // 0: legacy/single, 1: A, 2: B
    std::uint8_t materialLane = 255;
    bool materialLegato = false;
    std::uint32_t editorId=0; // Runtime only; explicit disk encoding is unchanged.
};

struct ClipPoint {
    std::uint32_t timeMs = 0u;
    float value = 0.0f;
    // Low byte: LockParameter. High byte: overdub take index.
    std::uint16_t parameter = 0u;
    std::uint8_t sourcePad = 255u;
    ClipPointType type = ClipPointType::parameter;
    std::uint32_t editorId=0; // Runtime only.
};
static_assert(sizeof(ClipPoint) == 16u,
              "Runtime editing IDs add four bytes per gesture; disk encoding is unchanged");

enum class LockParameter : std::uint32_t {
    locus = 0u,
    field,
    speed,
    manualLane,
    laneCycles,
    algorithm,
    join,
    outputGain,
    motionMode,
    motionSound,
    motionRate,
    lanesMode,
    lanePath,
    lanesStretch,
    stretchRatio,
    lane1Gain,
    lane2Gain,
    lane3Gain,
    lane4Gain,
    grainMode,
    grainSize,
    grainDensity,
    grainPitch,
    grainWindow,
    grainSpread,
    cutupsMode,
    motionTravel,
    motionJitter,
    packetDuty,
    motorRate,
    motorSymmetry,
    motorShape,
    laneBlend,
    lanePathShape,
    lanePathOffset,
    lanePathSkew,
    lanePathCurve,
    laneSlew,
    grainSpray,
    grainBias,
    grainPitchSpray,
    grainReverse,
    grainSizeVariation,
    grainLevelVariation,
    grainTiming,
    grainTimingScatter,
    grainEnvelopeSkew,
    grainProcess,
    grainProcessAmount,
    grainRegionCount,
    grainAdvance,
    cutClock,
    cutDivision,
    cutRate,
    cutTimeVariation,
    cutGate,
    cutJoin,
    cutRegionCount,
    cutRepeats,
    cutReverse,
    cutPitchVariation,
    cutLevelVariation,
    cutLaneOrder,
    cutPolyPath,
    cutRegionMode,
    sampleMode,
    sampleRegionMode,
    sampleRegionCount,
    motionRateBasis,
    motionPathRate,
    motionStep,
    motionSeed,
    segmentTrigger,
    segmentOverlap,
    segmentLayers,
    segmentRate,
    segmentRepeats,
    segmentStep,
    segmentPitch,
    segmentLevel,
    segmentCurve,
    glitchMode,
    glitchClock,
    glitchDivision,
    glitchRate,
    glitchSlice,
    glitchRepeats,
    glitchChance,
    glitchMix,
    glitchSteps,
    glitchPulses,
    glitchRotate,
    glitchJump,
    glitchPitch,
    glitchReverse,
    glitchDecay,
    glitchSeed,
    effectTone,
    effectDrive,
    effectBits,
    effectRate,
    effectDelay,
    effectFeedback,
    effectWidth,
    effectMix,
    longGrainMode,
    longGrainLength,
    longGrainLayers,
    longGrainPitch,
    longGrainShape,
    longGrainEdge,
    longGrainSpread,
    longGrainReverse,
    longGrainSpray,
    longGrainBias,
    longGrainDurationVariation,
    longGrainPitchSpray,
    longGrainLevelVariation,
    longGrainPhase,
    longGrainAdvance,
    ampAttack,
    ampDecay,
    ampSustain,
    ampRelease,
    effectCrossPan,
    effectRotaryRate,
    effectRotaryDepth,
    effectRotaryMix,
    effectRotaryRamp,
    effectRotaryBalance,
    effectRotaryCrossover,
    effectRotarySpread,
    effectTapeFormat,
    effectTapeDrive,
    effectTapeWowRate,
    effectTapeWowDepth,
    effectTapeFlutterRate,
    effectTapeFlutterDepth,
    effectTapeHiss,
    effectTapeMix,
    effectTapeAge,
    effectTapeCrinkle,
    effectTapeMechanics,
    effectTapeInertia,
    wavesetGroup,
    wavesetRepeats,
    wavesetStride,
    wavesetAdvance,
    wavesetDirection,
    wavesetProcess,
    wavesetProcessAmount,
    wavesetDetail,
    effectReverbAlgorithm,
    effectReverbDecay,
    effectReverbPre,
    effectReverbDamp,
    effectReverbDiff,
    effectReverbMod,
    effectReverbWidth,
    effectReverbMix,
    effectOrder,
    cutLaneAdvance,
    splitBlend, splitLevelA, splitLevelB, splitDelayA, splitDelayB,
    splitReverbA, splitReverbB, splitCurve,
    splitLevelC, splitLevelD, splitDelayC, splitDelayD, splitReverbC, splitReverbD,
    prismMode,
    prismBlurMs,
    prismDecayMs,
    prismPitch,
    prismTilt,
    prismSmear,
    morphAmplitude,
    morphFrequency,
    morphOffset,
    morphBlurMs,
    morphPitch,
    textureMode,
    textureRate,
    textureLengthMs,
    textureScatter,
    textureRange,
    textureGroup,
    textureSpread,
    textureSeed,
    morphMode,
    formantPitch, formantShift, formantSmoothingMs,
    formantTune, formantFreeze, formantKeytrack, formantRough, formantSub, formantFreezePosition,
    stochasticSize, stochasticAmplitude, stochasticTiming, stochasticEvolution, stochasticMemory, stochasticPull, stochasticLaw, stochasticDrift, stochasticSourceHold, stochasticHoldPosition, stochasticCapture,
    pulsarRate, pulsarForm, pulsarSize, pulsarWindow, pulsarSkew, pulsarOmit, pulsarBurst, pulsarJitter, pulsarSourceHold, pulsarHoldPosition,
    pulsarEmitModRate, pulsarEmitModDepth, pulsarFormModRate, pulsarFormModDepth, pulsarSpray, pulsarFormVariation, pulsarReverse, pulsarKeytrack,
    splitPriority, splitDuckThreshold, splitDuckAttack, splitDuckHold,
    splitDuckRelease, splitDuckHpf, splitDuckKnee, splitDuckRoute,
    textureRegionMode, textureRegionCount,
    count
};

constexpr std::size_t kLockParameterCount =
    static_cast<std::size_t>(LockParameter::count);
constexpr std::size_t kLegacyLockParameterCount = 68u;
constexpr std::size_t kVersion3LockParameterCount = 81u;
constexpr std::size_t kVersion4LockParameterCount = 105u;
constexpr std::size_t kVersion5LockParameterCount = 120u;
constexpr std::size_t kVersion6LockParameterCount = 124u;
constexpr std::size_t kVersion7LockParameterCount = 128u;
constexpr std::size_t kVersion8LockParameterCount = 132u;
constexpr std::size_t kVersion9LockParameterCount = 140u;
constexpr std::size_t kVersion10LockParameterCount = 144u;
constexpr std::size_t kVersion11LockParameterCount = 152u;
constexpr std::size_t kVersion12LockParameterCount = 161u;
constexpr std::size_t kVersion13LockParameterCount = 162u;
constexpr std::size_t kVersion14LockParameterCount = 170u;
constexpr std::size_t kVersion19LockParameterCount=176u;
constexpr std::size_t kVersion20LockParameterCount=195u;
constexpr std::size_t kVersion21LockParameterCount=196u;
constexpr std::size_t kVersion22LockParameterCount=199u;
constexpr std::size_t kVersion25LockParameterCount=205u;
constexpr std::size_t kVersion26LockParameterCount=213u;
constexpr std::size_t kVersion27LockParameterCount=215u;
constexpr std::size_t kVersion28LockParameterCount=216u;
constexpr std::size_t kVersion29LockParameterCount=226u;
constexpr std::size_t kVersion30LockParameterCount=234u;
constexpr std::size_t kVersion31LockParameterCount=242u;
static_assert(kLockParameterCount == 244u,
              "clip point descriptors support up to 255 lock parameters");
constexpr std::size_t kClipPressureLaneOffset = kLockParameterCount;
constexpr std::size_t kClipStackPositionLaneOffset =
    kClipPressureLaneOffset + 32u;
constexpr std::size_t kClipStackHoldLane =
    kClipStackPositionLaneOffset + 32u;
constexpr std::size_t kClipRollPositionLaneOffset = kClipStackHoldLane + 1u;
constexpr std::size_t kClipRollLanePositionLaneOffset =
    kClipRollPositionLaneOffset + 32u;
constexpr std::size_t kClipPartParameterOffset = kClipRollLanePositionLaneOffset + 32u;
constexpr std::size_t kClipPartHoldOffset = kClipPartParameterOffset + kLockParameterCount * 4u;
constexpr std::size_t kClipPerformanceOffset = kClipPartHoldOffset + 4u;
constexpr std::size_t kClipStackPathOffset = kClipPerformanceOffset + 4u * 9u;
constexpr std::size_t kClipNotePressureOffset = kClipStackPathOffset + 5u * 2u * s3g_daisy::ThruStackPath::valueCount;
constexpr std::size_t kClipMidiExpressionOffset = kClipNotePressureOffset+4u*128u;
// Keep the archived prototype fields and all Layers automation indices stable.
using LayerPatch=s3g_thru_layers::Patch<kVersion31LockParameterCount>;
static_assert(LayerPatch::size==1017u,"Changing Layers fields requires a clip-format migration");
constexpr std::size_t kClipLayersOffset=kClipMidiExpressionOffset+16u;
constexpr std::size_t kClipSequenceOffset=kClipLayersOffset+LayerPatch::size;
constexpr std::size_t kClipRecipeOffset=kClipSequenceOffset+44;
constexpr std::size_t kClipRecipeShiftOffset=kClipRecipeOffset+4*20;
constexpr std::size_t kClipSequencePathOffset=kClipRecipeShiftOffset+4;
constexpr std::size_t kClipLfoOffset=kClipSequencePathOffset+4;
constexpr std::size_t kClipPooledLfoOffset=kClipLfoOffset+4*2*s3g_thru_lfo::fields;
constexpr std::size_t kClipTableOffset=kClipPooledLfoOffset+8*11;
constexpr std::size_t kClipScannedOffset=kClipTableOffset+16*s3g_thru_table::fields;
constexpr std::size_t kClipFmOffset=kClipScannedOffset+16*s3g_thru_scanned::fields;
constexpr std::size_t kClipNoiseOffset=kClipFmOffset+16*s3g_thru_fm::fields;
constexpr std::size_t kClipResonOffset=kClipNoiseOffset+16*s3g_thru_noise::fields;
constexpr std::size_t kClipPartialsOffset=kClipResonOffset+16*s3g_thru_reson::fields;
constexpr std::size_t kClipLowformOffset=kClipPartialsOffset+16*s3g_thru_partials::fields;
constexpr std::size_t kClipResonDensityOffset=kClipLowformOffset+16*s3g_thru_lowform::fields;
constexpr std::size_t kClipSourceOffset=kClipResonDensityOffset+4;
constexpr std::size_t kClipTimingOffset=kClipSourceOffset+4*s3g_thru_source::fields;
constexpr int kMidiExpressionFields=4;
enum WindField {windGain,windStack,windCharacter,windSmooth,windFieldCount};
using WindExpression=std::array<float,windFieldCount>;
constexpr WindExpression kNeutralWind{1,0,0,0};
constexpr std::size_t kClipWindOffset=kClipTimingOffset+1;
constexpr int kBoreExpressionStart=kMidiExpressionFields+windFieldCount;
constexpr int kAllMidiExpressionFields=kBoreExpressionStart+s3g_thru_bore::gestureFields;
constexpr std::size_t kClipBoreExpressionOffset=kClipWindOffset+4*windFieldCount;
constexpr std::size_t kClipBoreOffset=kClipBoreExpressionOffset+4*s3g_thru_bore::gestureFields;
constexpr int boreFieldsForClipVersion(std::uint32_t version) {
    return version>=79u?s3g_thru_bore::fields:version>=78u?s3g_thru_bore::memoryFields:
        version>=77u?s3g_thru_bore::spectralFields:version>=76u?s3g_thru_bore::jetFields:
        version>=75u?s3g_thru_bore::legacyFields:0;
}
constexpr std::size_t kClipCurveLaneCount=kClipBoreOffset+16*s3g_thru_bore::fields;
constexpr std::size_t midiExpressionLane(int part,int field){
    if(part<0||part>=4||field<0||field>=kAllMidiExpressionFields)return kClipCurveLaneCount;
    if(field>=kBoreExpressionStart)
        return kClipBoreExpressionOffset+part*s3g_thru_bore::gestureFields+field-kBoreExpressionStart;
    return field<kMidiExpressionFields?kClipMidiExpressionOffset+part*kMidiExpressionFields+field
        :kClipWindOffset+part*windFieldCount+field-kMidiExpressionFields;
}
constexpr float midiExpressionDefault(int field){return field>=kBoreExpressionStart&&field<kAllMidiExpressionFields?s3g_thru_bore::neutral[field-kBoreExpressionStart]:field==kMidiExpressionFields+windGain?1.f:0.f;}

struct WindInputSettings {
    enum Control {enabled,amp,curve,smooth,color,depth,count};
    static constexpr std::array<const char*,count> keys{
        "wind_enabled","wind_amp","wind_curve","wind_smooth","wind_color","wind_depth"};
    static constexpr std::array<float,count> maximum{1,100,2,100,2,100};
    std::array<float,count> value{0,100,0,10,0,50};
    void set(int field,float v){
        if(std::isfinite(v))value[field]=std::clamp(std::round(v),0.f,maximum[field]);
    }
};
static_assert(kClipSequenceOffset+s3g_thru_sequence::laneCurveOffset(0,11)==kClipSequencePathOffset,"PATH must follow existing curve identities");
constexpr std::size_t sequenceRecipeCurve(int part,int field){
    return part>=0&&part<4&&field>=1&&field<=21
        ?field==21?kClipRecipeShiftOffset+part:kClipRecipeOffset+part*20+field-1
        :kClipCurveLaneCount;
}
struct VoiceEngineSettings {
    bool enabled=false, configured=false;
    int order=0, edit=0, assignment=0;
    float pressureDepth=1;
    std::array<std::uint8_t,8> engines{};
    std::array<VoiceEntryVariation,8> variations {};
};
struct PartSettings {
    int root = 60, octave = 0, scale = 0, mode = 0, pressure = 1;
    int holdMs = 0, stackHold = 0, glitchHold = 0, muted = 0, variation = 0;
    VoiceEngineSettings engines {};
    int voiceMode = 0; // Poly / Mono retrigger / Legato
    s3g_thru_lfo::Part lfos{};
};
struct BankSlot {
    s3g_thru_names::Name name{};
    std::array<char,kPersistencePathSize> path {};
    float start=0,end=1,rate=1,level=1,attack=5,release=40,fade=8;
    float pan=0;
    int reverse=0,play=0,choke=0;
};
struct BankAudio {
    // -1 reserves an entry for the worker. A positive count pins immutable
    // samples for a slot, a prepared clip, or a sounding voice.
    std::atomic<int> pins {0};
    std::unique_ptr<float[]> audio;
    std::array<char,kPersistencePathSize> path {};
    std::size_t frames=0;
    float rate=44100;
    WaveBins minimum {},maximum {};
};
struct BankPool { std::array<BankAudio,64> assets; };
struct ClipTouchSpan {
    std::uint16_t lane=0; std::uint8_t take=0;
    std::uint32_t startMs=0,durationMs=1;
};

struct MaterialLaneProgram {
    std::array<float, kLockParameterCount> values{};
    int spread = 20;
    float pan = 0.0f;
    s3g_thru_material::Layout layout{};
    bool initialized = false;
};

struct ClipSlot {
    s3g_thru_warp::Config warps{};
    s3g_thru_warp::Map warpMap{}; // Derived, excluded from the persistent layout.
    std::array<s3g_thru_source::Config,5> sourcePrograms{};
    std::array<ClipTouchSpan,128> touchSpans{};
    std::uint16_t touchCount=0;
    std::bitset<kClipCurveLaneCount> touchLanes;
    s3g_thru_names::Name name{};
    std::array<s3g_thru_table::Program,5> tablePrograms{};
    std::array<s3g_thru_scanned::Program,5> scannedPrograms{};
    std::array<s3g_thru_fm::Program,5> fmPrograms{};
    std::array<s3g_thru_noise::Program,5> noisePrograms{};
    std::array<s3g_thru_partials::Program,5> partialsPrograms{};
    std::array<s3g_thru_reson::Program,5> resonPrograms{};
    std::array<s3g_thru_lowform::Program,5> lowformPrograms{};
    std::array<s3g_thru_bore::Program,5> borePrograms{};
    s3g_thru_sequence::Pattern sequence;
    LayerPatch layers;
    std::array<s3g_thru::SliceLaneSettings,kLaneCount> sliceLanes {};
    std::array<BankSlot,16> bankSlots {};
    bool bankMode=false;
    bool materialMode=false;
    s3g_thru_material::Settings materialSettings{};
    std::array<MaterialLaneProgram, kLaneCount> materialPrograms{};
    float bankMasterRate=1;
    int bankRecordSource=2; // Input / Main Mix / Part A / Part B
    std::array<s3g_daisy::ThruStackPath,5u> stackPaths {};
    std::array<float, kLockParameterCount> baseValues {};
    std::array<std::array<float, kLockParameterCount>, 4u> splitValues {};
    std::array<PartSettings, 4u> splitSettings {};
    PartSettings singleSettings {};
    s3g_thru_lfo::Pool lfos{};
    std::array<float,4> splitLanePreferences {-1,-1,-1,-1};
    std::array<std::uint32_t,4> pulsarSeeds {};
    bool splitEnabled = false, splitInitialized = false, sharedDual = false, quadMode = false, quadInitialized = false;
    int splitFocus = 0;
    std::array<std::array<char, kPersistencePathSize>, kLaneCount>
        laneSourcePaths {};
    std::array<std::array<char, 64u>, kLaneCount> laneSourceLabels {};
    std::array<LaneSourceKind, kLaneCount> laneSourceKinds {
        LaneSourceKind::empty, LaneSourceKind::empty,
        LaneSourceKind::empty, LaneSourceKind::empty
    };
    std::array<float, kCueCount> cues {
        -1.0f, -1.0f, -1.0f, -1.0f,
        -1.0f, -1.0f, -1.0f, -1.0f
    };
    std::array<float, kCueCount> cueStackPositions {
        -1.0f, -1.0f, -1.0f, -1.0f,
        -1.0f, -1.0f, -1.0f, -1.0f
    };
    std::array<ClipNote, kClipNoteCapacity> clipNotes {};
    std::array<ClipPoint, kClipPointCapacity> clipPoints {};
    // Derived lookup data. These arrays are rebuilt after record/import and
    // are deliberately excluded from the persistent file format.
    std::array<std::uint16_t, kClipCurveLaneCount> clipPointStarts {};
    std::array<std::uint16_t, kClipCurveLaneCount> clipPointCounts {};
    std::uint32_t clipDurationMs = 0u;
    std::uint16_t clipNoteCount = 0u;
    std::uint16_t clipPointCount = 0u;
    std::uint8_t takeCount = 0u;
    float clipRate = 1.0f;
    float recordedTempoBpm = 120.0f;
    float recordedBeats = 0.0f;
    ClipTimingMode timingMode = ClipTimingMode::free;
    bool noteCapacityReached = false;
    bool pointCapacityReached = false;
    bool clipRecorded = false;
    bool occupied = false;
};

struct ChainFadeSettings {
    float time = 0, low = 2000, high = 12000;
    std::uint8_t mode = 0, curve = 0; // Fixed / Random
};
struct ClipChainEntry {
    std::uint8_t clip = 0u;
    std::uint8_t repeats = 1u;
    bool enabled = false;
    std::uint8_t fadeMode = 0; // Default / Cut / Fixed / Random
    ChainFadeSettings fade;
};
struct SavedClipChain {
    s3g_thru_names::Name name{};
    std::array<ClipChainEntry, kClipChainLength> entries {};
    ChainFadeSettings fade;
    bool savedFade = false, loop = true, stop = false;
};
using SavedChainBanks = std::array<SavedClipChain, kSavedChainCount>;

enum class SampleLoadState : int {
    idle = 0,
    requested,
    loading,
    ready,
    removing,
    copying,
    complete,
    error,
    previewing,
};

enum class ClipPrepareState : int {
    idle = 0,
    requested,
    loading,
    ready,
    error,
};

const host_api_v1_t* g_host = nullptr;
void dispatchMidi(void*,const std::uint8_t*,int,int,bool);

constexpr const char* kMorphModeNames[]{"Morph","Imprint"};
constexpr const char* kPrismModeNames[]{"Scan","Freeze","Amplitude Hold","Frequency Hold","Accumulate"};
constexpr const char* kPulsarWindowNames[]{"Hann","Bell","Tapered","Percussive","Reverse"};
constexpr const char* kPulsarBurstNames[]{"Continuous","2:1","3:1","4:1","1:1","2:2","3:3","4:4","8:8"};
constexpr const char* kStochasticLawNames[]{"Smooth","Uniform","Wide","Listen"};
constexpr const char* kTextureModeNames[]{"Spray","Grouped","Motif","Ornament"};
constexpr const char* kAlgorithmNames[] {
    "Motion", "Lanes", "Grains", "Cutups", "Sample", "Slices", "Glitch",
    "Weave", "Wavesets", "Prism", "Morph", "Texture", "Formant", "Stochastic", "Pulsar", "Table", "Scanned", "FM", "Noise", "Reson", "Partials", "Lowform", "Bore"
};
constexpr const char* kSampleModeNames[] {
    "Forward", "Reverse", "Loop", "Ping Pong"
};
constexpr const char* kRegionModeNames[] { "Equal", "Transients", "File", "Edited", "Auto" };
constexpr const char* kSliceRegionModeNames[] { "Equal", "Transients", "File", "Edited", "Auto" };
constexpr const char* kPadModeNames[] { "Keys", "Slices", "Cues", "Rolls" };
constexpr const char* kScaleNames[] {
    "Chromatic", "Major", "Minor", "Dorian", "Mixolydian", "Lydian",
    "Phrygian", "Locrian", "Whole Tone", "Half-whole Dim.",
    "Whole-half Dim.", "Minor Blues", "Minor Pentatonic",
    "Major Pentatonic", "Harmonic Minor", "Harmonic Major", "Dorian #4",
    "Phrygian Dominant", "Melodic Minor", "Lydian Augmented",
    "Lydian Dominant", "Super Locrian", "8-Tone Spanish", "Bhairav",
    "Hungarian Minor"
};
static_assert(sizeof(kScaleDefinitions) / sizeof(kScaleDefinitions[0])
        == sizeof(kScaleNames) / sizeof(kScaleNames[0]),
    "scale names and interval maps must stay aligned");
constexpr const char* kLaneVariationNames[] {
    "Manual", "Cycle", "Random", "No Repeat", "Velocity"
};
constexpr const char* kClipRecordModeNames[] { "Replace", "Overdub" };
constexpr const char* kClipTimingModeNames[] { "Free", "Beat Sync" };
constexpr const char* kLaunchQuantizeNames[] { "Off", "Beat", "Bar" };
constexpr const char* kGrainQualityNames[] { "4 Voices", "8 Voices", "16 Voices" };
constexpr const char* kReverbAlgorithmNames[] { "Plate", "Room" };
constexpr const char* kTapeFormatNames[] {
    "2\"", "1\"", "1/2\"", "1/4\"", "1/8\""
};
constexpr const char* kMotionModeNames[] {
    "Forward", "Reverse", "Hover", "Round Trip", "Moving Loop", "Mirror", "Zigzag", "Drunk"
};
constexpr const char* kMotionSoundNames[] {
    "Continuous", "Packets", "Motor", "Bounce", "Freeze", "Iterate",
    "Pulser", "Doublets"
};
constexpr const char* kMotionRateBasisNames[] { "Normal", "Hertz" };
constexpr const char* kSegmentTriggerNames[] { "Clock", "Packet", "Turn" };
constexpr const char* kSegmentOverlapNames[] { "Cut", "Layer" };
constexpr const char* kLanesModeNames[] {
    "Forward", "Reverse", "Ping Pong"
};
constexpr const char* kGrainModeNames[] {
    "Scan", "Freeze", "Cloud", "Slice"
};
constexpr const char* kGrainWindowNames[] {
    "Parzen", "Sine", "Hann", "Triangle", "Gaussian", "Bell"
};
constexpr const char* kCutupsModeNames[] {
    "Forward", "Reverse", "Palindrome", "Random", "Walk", "Random Cycle"
};
constexpr const char* kLanePathNames[] {
    "Down", "Up", "Triangle", "Sine", "Steps Down", "Steps Up", "Manual", "Random", "Draw"
};
constexpr const char* kMotorShapeNames[] {
    "Triangle", "Rounded", "Pulse", "Exponential", "Plateau"
};
constexpr const char* kLaneBlendNames[] { "Crossfade", "Jump" };
constexpr const char* kLanePathShapeNames[] {
    "Linear", "Smooth", "Exponential", "Plateau"
};
constexpr const char* kGrainTimingNames[] { "Regular", "Scatter" };
constexpr const char* kGrainBiasNames[] { "Behind", "Around", "Ahead" };
constexpr const char* kGrainProcessNames[] {
    "Ordinary", "Stutter", "Shrink", "Doublets", "Sorter"
};
constexpr const char* kGrainAdvanceNames[] { "Scan", "Per Grain" };
constexpr const char* kLongGrainShapeNames[] {
    "Bell", "Hann", "Triangle", "Plateau"
};
constexpr const char* kLongGrainAdvanceNames[] { "Scan", "Per Layer" };
constexpr const char* kCutClockNames[] { "Free", "Tempo" };
constexpr const char* kCutDivisionNames[] {
    "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"
};
constexpr const char* kCutLaneOrderNames[] {
    "Down", "Up", "Palindrome", "Random", "Pairs", "Outside In", "Center Out"
};
constexpr const char* kCutPolyPathNames[] {
    "Together", "Stagger", "Rotate", "Random"
};
constexpr const char* kGlitchModeNames[] {
    "Repeat", "Stutter", "Scatter", "Divide", "Override"
};
constexpr const char* kWavesetGroupNames[] {
    "1 Cycle", "2 Cycles", "4 Cycles", "8 Cycles", "16 Cycles", "32 Cycles"
};
constexpr const char* kWavesetAdvanceNames[] { "Stretch", "Preserve", "Hold" };
constexpr const char* kWavesetDirectionNames[] {
    "Forward", "Reverse", "Pendulum", "Shuffle"
};
constexpr const char* kWavesetProcessNames[] {
    "Repeat", "Omit", "Replace", "Envelope", "Multiply",
    "Interpolate", "Fractal", "Harmonic", "Group Reverse",
    "Cycle Reverse"
};
static_assert(sizeof(kWavesetProcessNames) / sizeof(kWavesetProcessNames[0u])
    == Engine::kWavesetProcessCount, "Waveset process labels must match selections");
constexpr const char* kWavesetDetailNames[] {
    "Raw", "8 kHz", "4 kHz", "1 kHz", "250 Hz"
};
constexpr const char* kOnOffNames[] { "Off", "On" };
constexpr const char* kMidiControlModeNames[] {
    "Auto", "NRPN", "Generic CC", "MNLT", "E16 Remote", "E16 + MNLT", "Off"
};
constexpr const char* kMidiTakeoverNames[] { "Pickup", "Jump" };
constexpr const char* kPressureModeNames[] { "Off", "Offset", "Brake", "Character", "Both" };
constexpr const char* kCutLaneAdvanceNames[] { "Hold", "Every Cut", "2 Cuts", "3 Cuts", "4 Cuts", "8 Cuts", "16 Cuts" };
constexpr const char* kRecordSourceNames[] { "Input", "Main Mix", "Part A", "Part B", "Part C", "Part D" };
constexpr const char* kBankRecordSourceNames[] { "Input", "Main Mix", "Part A", "Part B" };

constexpr const char kChainParams[] = R"json([
{"key":"locus","name":"Position","short_name":"POS","type":"float","min":0,"max":1,"step":0.01,"default":0.5},
{"key":"field","name":"Field","short_name":"FIELD","type":"float","min":0.02,"max":1,"step":0.01,"default":1},
{"key":"speed","name":"Speed","short_name":"SPD","type":"float","min":0.05,"max":4,"step":0.01,"default":1},
{"key":"manual_lane","name":"Stack Start","short_name":"START","type":"float","min":1,"max":4,"step":0.01,"default":1},
{"key":"cut_lane_advance","name":"Cutups Lane Advance","short_name":"ADV","type":"enum","options":["Hold","Every Cut","2 Cuts","3 Cuts","4 Cuts","8 Cuts","16 Cuts"],"default":1},
{"key":"lane_cycles","name":"Stack Rate","short_name":"SCAN","type":"float","min":0.125,"max":16,"step":0.125,"default":1,"unit":"Hz"},
{"key":"voice_engine_assign","name":"Engine List Assignment","type":"int","min":0,"max":2},
{"key":"voice_engine_depth","name":"Pressure Depth","type":"float","min":0,"max":100},
{"key":"voice_engine_octave","name":"Entry Octave","type":"int","min":-2,"max":2},
{"key":"voice_engine_position","name":"Entry Source Offset","type":"float","min":-100,"max":100},
{"key":"voice_engine_stack","name":"Entry Stack Offset","type":"float","min":-100,"max":100},
{"key":"voice_engine_pan","name":"Entry Pan","type":"float","min":-100,"max":100},
{"key":"voice_engine_mode","name":"Engine Assignment","type":"int","min":0,"max":1},
{"key":"voice_engine_order","name":"Engine List Order","type":"int","min":0,"max":5},
{"key":"voice_engine_edit","name":"Engine List Edit Entry","type":"int","min":1,"max":8},
{"key":"voice_engine_1","name":"Engine List Entry 1","type":"int","min":0,"max":15},
{"key":"voice_engine_2","name":"Engine List Entry 2","type":"int","min":0,"max":15},
{"key":"voice_engine_3","name":"Engine List Entry 3","type":"int","min":0,"max":15},
{"key":"voice_engine_4","name":"Engine List Entry 4","type":"int","min":0,"max":15},
{"key":"voice_engine_5","name":"Engine List Entry 5","type":"int","min":0,"max":15},
{"key":"voice_engine_6","name":"Engine List Entry 6","type":"int","min":0,"max":15},
{"key":"voice_engine_7","name":"Engine List Entry 7","type":"int","min":0,"max":15},
{"key":"voice_engine_8","name":"Engine List Entry 8","type":"int","min":0,"max":15},
{"key":"voice_engine_active","name":"Assigned Engine Voices Active","type":"int","min":0,"max":1,"access":"read","live":true},
{"key":"voice_engine_state","name":"Engine List State","type":"string","access":"read","live":true},
{"key":"travel_enabled","name":"Travel Envelope","short_name":"MODE","type":"enum","default":0,"options":["Off","On"]},
{"key":"travel_attack","name":"Travel Attack Time","short_name":"ATIM","type":"float","default":100,"min":0,"max":10000,"step":1},
{"key":"travel_attack_rate","name":"Attack Travel Rate","short_name":"ARAT","type":"float","default":1,"min":-4,"max":4,"step":0.02},
{"key":"travel_decay","name":"Travel Decay Time","short_name":"DTIM","type":"float","default":500,"min":0,"max":10000,"step":1},
{"key":"travel_decay_rate","name":"Decay Travel Rate","short_name":"DRAT","type":"float","default":1,"min":-4,"max":4,"step":0.02},
{"key":"travel_sustain_rate","name":"Sustain Travel Rate","short_name":"SRAT","type":"float","default":0,"min":-4,"max":4,"step":0.02},
{"key":"travel_release_rate","name":"Release Travel Rate","short_name":"RRAT","type":"float","default":1,"min":-4,"max":4,"step":0.02},
{"key":"travel_smooth","name":"Travel Smoothing","short_name":"SMTH","type":"float","default":20,"min":0,"max":200,"step":1},
{"key":"live_source","name":"Live Memory Source","short_name":"SRC","type":"enum","default":0,"options":["File","Input","Part A","Part B","Part C","Part D"]},
{"key":"live_lookback","name":"Live Lookback","short_name":"BACK","type":"float","default":250,"min":10,"max":10000,"step":1},
{"key":"live_window","name":"Live Window","short_name":"WIND","type":"float","default":1000,"min":50,"max":12000,"step":1},
{"key":"live_freeze","name":"Live Freeze","short_name":"FRZE","type":"enum","default":0,"options":["Off","On"]},
{"key":"live_gain","name":"Live Level","short_name":"GAIN","type":"float","default":1,"min":0,"max":2,"step":0.02},
{"key":"algorithm","name":"Algorithm","short_name":"ALG","type":"enum","options":["Motion","Lanes","Grains","Cutups","Sample","Slices","Glitch","Weave","Wavesets","Prism","Morph","Texture","Formant","Stochastic","Pulsar","Table","Scanned","FM","Noise","Reson","Partials","Lowform","Bore"],"default":0},
{"key":"scanned_excitation","name":"Excitation","short_name":"EXC","type":"enum","default":0,"options":["PLUCK","STRIKE","NOISE","SAMPLE"]},
{"key":"scanned_pick","name":"Excitation Position","short_name":"PICK","type":"float","default":24,"min":1,"max":99,"step":0.1},
{"key":"scanned_hit","name":"Initial Energy","short_name":"HIT","type":"float","default":80,"min":0,"max":100,"step":1},
{"key":"scanned_tune","name":"Transpose","short_name":"TUNE","type":"float","default":0,"min":-48,"max":48,"step":0.1},
{"key":"scanned_motion","name":"Mechanical Motion","short_name":"MOTN","type":"float","default":1.2,"min":0.05,"max":6,"step":0.01},
{"key":"scanned_damping","name":"Mechanical Damping","short_name":"DAMP","type":"float","default":12,"min":0,"max":100,"step":1},
{"key":"scanned_brightness","name":"Readout Brightness","short_name":"BRGT","type":"float","default":75,"min":0,"max":100,"step":1},
{"key":"scanned_width","name":"Stereo Width","short_name":"WID","type":"float","default":30,"min":0,"max":100,"step":1},
{"key":"scanned_mass","name":"Mass Variation","short_name":"MASS","type":"float","default":30,"min":0,"max":100,"step":1},
{"key":"scanned_tension","name":"Spring Variation","short_name":"TENS","type":"float","default":25,"min":0,"max":100,"step":1},
{"key":"scanned_center","name":"Centering Springs","short_name":"CENT","type":"float","default":15,"min":0,"max":100,"step":1},
{"key":"scanned_profile","name":"Physical Profile","short_name":"PROF","type":"enum","default":1,"options":["EVEN","TAPER","WAVE","RANDOM"]},
{"key":"scanned_force","name":"Continuous Force","short_name":"FORC","type":"float","default":0,"min":0,"max":100,"step":1},
{"key":"scanned_pressure","name":"Pressure Force Depth","short_name":"PRES","type":"float","default":20,"min":0,"max":100,"step":1},
{"key":"scanned_freeze","name":"Freeze Motion","short_name":"FRZ","type":"enum","default":0,"options":["OFF","ON"]},
{"key":"scanned_seed","name":"Profile Seed","short_name":"SEED","type":"int","default":1,"min":0,"max":65535,"step":1},
{"key":"scanned_art","name":"Articulation","short_name":"ART","type":"enum","default":0,"options":["TONE","PERC"]},
{"key":"scanned_impact","name":"Impact Level","short_name":"IMPT","type":"float","default":35,"min":0,"max":100,"step":1},
{"key":"scanned_hardness","name":"Hammer Hardness","short_name":"HARD","type":"float","default":60,"min":0,"max":100,"step":1},
{"key":"scanned_decay","name":"Percussion Decay","short_name":"DEC","type":"float","default":350,"min":10,"max":4000,"step":1},
{"key":"scanned_bend","name":"Pitch Sweep","short_name":"BEND","type":"float","default":0,"min":-48,"max":48,"step":0.1},
{"key":"scanned_sweep_time","name":"Pitch Sweep Time","short_name":"TIME","type":"float","default":35,"min":5,"max":2000,"step":1},
{"key":"scanned_loss","name":"Harmonic Decay","short_name":"LOSS","type":"float","default":50,"min":0,"max":100,"step":1},
{"key":"scanned_amp_mode","name":"Amplifier","short_name":"AMP","type":"enum","default":0,"options":["OFF","TUBE","FUZZ"]},
{"key":"scanned_amp_gain","name":"Amp Gain","short_name":"GAIN","type":"float","default":35,"min":0,"max":100,"step":1},
{"key":"scanned_amp_bass","name":"Amp Bass","short_name":"BASS","type":"float","default":0,"min":-12,"max":12,"step":0.1},
{"key":"scanned_amp_mid","name":"Amp Midrange","short_name":"MID","type":"float","default":0,"min":-20,"max":10,"step":0.1},
{"key":"scanned_amp_freq","name":"Amp Mid Frequency","short_name":"FREQ","type":"enum","default":2,"options":["220","450","800","1.6k","3k"]},
{"key":"scanned_amp_treble","name":"Amp Treble","short_name":"TREB","type":"float","default":0,"min":-20,"max":15,"step":0.1},
{"key":"scanned_amp_cab","name":"Cabinet Amount","short_name":"CAB","type":"float","default":70,"min":0,"max":100,"step":1},
{"key":"scanned_amp_level","name":"Amp Output","short_name":"OUT","type":"float","default":0,"min":-18,"max":6,"step":0.1},
{"key":"reson_density","name":"Reson Density","short_name":"DENS","type":"float","default":0,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_mode","name":"Reson Articulation","short_name":"MODE","type":"enum","default":0,"options":["TONE","HIT"]},
{"key":"reson_tune","name":"Reson Transpose","short_name":"TUNE","type":"float","default":0,"min":-48,"max":48,"step":0.1,"unit":"st"},
{"key":"reson_width","name":"Reson Stereo Width","short_name":"WID","type":"float","default":30,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_level","name":"Reson Level","short_name":"LVL","type":"float","default":80,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_model","name":"Reson Body","short_name":"BODY","type":"enum","default":0,"options":["OPEN","KICK","SNAR","TOM","BELL","HAT","CRSH","CBAS"]},
{"key":"reson_decay","name":"Reson Ring Decay","short_name":"DEC","type":"float","default":1000,"min":10,"max":8000,"step":1,"unit":"ms"},
{"key":"reson_brightness","name":"Modal Brightness","short_name":"BRGT","type":"float","default":55,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_damping","name":"Upper Mode Damping","short_name":"DAMP","type":"float","default":35,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_stretch","name":"Modal Stretch","short_name":"STRC","type":"float","default":1,"min":0.5,"max":2,"step":0.01},
{"key":"reson_inharmonic","name":"Body Inharmonicity","short_name":"INHR","type":"float","default":100,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_mass","name":"Body Mass","short_name":"MASS","type":"float","default":50,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_bend","name":"Strike Pitch Sweep","short_name":"BEND","type":"float","default":0,"min":-48,"max":48,"step":0.1,"unit":"st"},
{"key":"reson_sweep","name":"Pitch Sweep Time","short_name":"TIME","type":"float","default":25,"min":1,"max":2000,"step":1,"unit":"ms"},
{"key":"reson_noise","name":"Body Noise","short_name":"NOIS","type":"float","default":0,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_noise_decay","name":"Body Noise Decay","short_name":"NDEC","type":"float","default":120,"min":1,"max":4000,"step":1,"unit":"ms"},
{"key":"reson_color","name":"Body Noise Color","short_name":"COLR","type":"float","default":50,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_hit","name":"Strike Level","short_name":"HIT","type":"float","default":10,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_hardness","name":"Beater Hardness","short_name":"HARD","type":"float","default":60,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_hit_decay","name":"Strike Decay","short_name":"HDEC","type":"float","default":4,"min":0.2,"max":100,"step":0.1,"unit":"ms"},
{"key":"reson_punch","name":"Attack Punch","short_name":"PNCH","type":"float","default":35,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_position","name":"Strike Position","short_name":"SPOT","type":"float","default":20,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_coupling","name":"Mode Coupling","short_name":"COUP","type":"float","default":10,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_detune","name":"Modal Stereo Detune","short_name":"DETN","type":"float","default":0,"min":0,"max":30,"step":0.1,"unit":"cent"},
{"key":"reson_seed","name":"Strike Seed","short_name":"SEED","type":"float","default":1,"min":0,"max":65535,"step":1},
{"key":"reson_drive","name":"Overload Drive","short_name":"DRIV","type":"float","default":0,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_clip","name":"Overload Shape","short_name":"CLIP","type":"float","default":20,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_bias","name":"Overload Asymmetry","short_name":"BIAS","type":"float","default":0,"min":-100,"max":100,"step":1,"unit":"%"},
{"key":"reson_sag","name":"Overload Sag","short_name":"SAG","type":"float","default":15,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_recovery","name":"Sag Recovery","short_name":"REC","type":"float","default":80,"min":5,"max":500,"step":1,"unit":"ms"},
{"key":"reson_tone","name":"Overload Low Pass","short_name":"TONE","type":"float","default":20000,"min":200,"max":20000,"step":1,"unit":"Hz"},
{"key":"reson_mix","name":"Overload Mix","short_name":"MIX","type":"float","default":100,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"reson_output","name":"Overload Output","short_name":"OUT","type":"float","default":0,"min":-18,"max":12,"step":0.5,"unit":"dB"},
{"key":"partials_type","name":"Partials Type","short_name":"TYPE","type":"enum","default":0,"options":["BANK","SUB","PACKET"]},
{"key":"partials_tune","name":"Partials Transpose","short_name":"TUNE","type":"float","default":0,"min":-48,"max":48,"step":0.1,"unit":"st"},
{"key":"partials_width","name":"Partials Stereo Width","short_name":"WID","type":"float","default":35,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"partials_level","name":"Partials Level","short_name":"LVL","type":"float","default":80,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"partials_count","name":"Partial Count","short_name":"PART","type":"float","default":16,"min":1,"max":32,"step":0.1},
{"key":"partials_tilt","name":"Spectral Tilt","short_name":"TILT","type":"float","default":0,"min":-24,"max":12,"step":0.5,"unit":"dB"},
{"key":"partials_stretch","name":"Partial Stretch","short_name":"STRC","type":"float","default":1,"min":0.25,"max":4,"step":0.01},
{"key":"partials_phase","name":"Initial Phase Spread","short_name":"PHAS","type":"float","default":0,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"partials_harmonics","name":"Harmonic Count","short_name":"HARM","type":"float","default":8,"min":1,"max":16,"step":0.1},
{"key":"partials_subs","name":"Subharmonic Count","short_name":"SUBS","type":"float","default":4,"min":0,"max":16,"step":0.1},
{"key":"partials_balance","name":"Subharmonic Balance","short_name":"BAL","type":"float","default":25,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"partials_detune","name":"Partial Detune","short_name":"DETN","type":"float","default":0,"min":0,"max":30,"step":0.1,"unit":"cent"},
{"key":"partials_drift","name":"Partial Pitch Drift","short_name":"DRFT","type":"float","default":0,"min":0,"max":30,"step":0.1,"unit":"cent"},
{"key":"partials_drift_rate","name":"Partial Drift Rate","short_name":"RATE","type":"float","default":0.5,"min":0.01,"max":20,"step":0.01,"unit":"Hz"},
{"key":"partials_damping","name":"Upper Partial Decay","short_name":"DAMP","type":"float","default":0,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"partials_time","name":"Spectral Decay Time","short_name":"TIME","type":"float","default":2000,"min":10,"max":12000,"step":1,"unit":"ms"},
{"key":"partials_gap","name":"Packet Interval","short_name":"GAP","type":"float","default":150,"min":10,"max":2000,"step":1,"unit":"ms"},
{"key":"partials_scatter","name":"Packet Timing Scatter","short_name":"SCAT","type":"float","default":20,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"partials_rise","name":"Packet Rise","short_name":"RISE","type":"float","default":10,"min":0.5,"max":200,"step":0.1,"unit":"ms"},
{"key":"partials_sustain","name":"Packet Sustain","short_name":"SUS","type":"float","default":20,"min":0,"max":1000,"step":1,"unit":"ms"},
{"key":"partials_decay","name":"Packet Decay","short_name":"DEC","type":"float","default":120,"min":1,"max":4000,"step":1,"unit":"ms"},
{"key":"partials_variation","name":"Packet Variation","short_name":"VAR","type":"float","default":20,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"partials_pitch_jitter","name":"Packet Pitch Variation","short_name":"PJIT","type":"float","default":0,"min":0,"max":12,"step":0.1,"unit":"st"},
{"key":"partials_shape","name":"Packet Envelope Shape","short_name":"SHAP","type":"float","default":1,"min":0.25,"max":4,"step":0.01},
{"key":"partials_ratio_1","name":"Partial 1 Ratio","short_name":"R1","type":"float","default":1,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_2","name":"Partial 2 Ratio","short_name":"R2","type":"float","default":2,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_3","name":"Partial 3 Ratio","short_name":"R3","type":"float","default":3,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_4","name":"Partial 4 Ratio","short_name":"R4","type":"float","default":4,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_5","name":"Partial 5 Ratio","short_name":"R5","type":"float","default":5,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_6","name":"Partial 6 Ratio","short_name":"R6","type":"float","default":6,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_7","name":"Partial 7 Ratio","short_name":"R7","type":"float","default":7,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_8","name":"Partial 8 Ratio","short_name":"R8","type":"float","default":8,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_9","name":"Partial 9 Ratio","short_name":"R9","type":"float","default":9,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_10","name":"Partial 10 Ratio","short_name":"R10","type":"float","default":10,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_11","name":"Partial 11 Ratio","short_name":"R11","type":"float","default":11,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_12","name":"Partial 12 Ratio","short_name":"R12","type":"float","default":12,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_13","name":"Partial 13 Ratio","short_name":"R13","type":"float","default":13,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_14","name":"Partial 14 Ratio","short_name":"R14","type":"float","default":14,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_15","name":"Partial 15 Ratio","short_name":"R15","type":"float","default":15,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_16","name":"Partial 16 Ratio","short_name":"R16","type":"float","default":16,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_17","name":"Partial 17 Ratio","short_name":"R17","type":"float","default":17,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_18","name":"Partial 18 Ratio","short_name":"R18","type":"float","default":18,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_19","name":"Partial 19 Ratio","short_name":"R19","type":"float","default":19,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_20","name":"Partial 20 Ratio","short_name":"R20","type":"float","default":20,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_21","name":"Partial 21 Ratio","short_name":"R21","type":"float","default":21,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_22","name":"Partial 22 Ratio","short_name":"R22","type":"float","default":22,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_23","name":"Partial 23 Ratio","short_name":"R23","type":"float","default":23,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_24","name":"Partial 24 Ratio","short_name":"R24","type":"float","default":24,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_25","name":"Partial 25 Ratio","short_name":"R25","type":"float","default":25,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_26","name":"Partial 26 Ratio","short_name":"R26","type":"float","default":26,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_27","name":"Partial 27 Ratio","short_name":"R27","type":"float","default":27,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_28","name":"Partial 28 Ratio","short_name":"R28","type":"float","default":28,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_29","name":"Partial 29 Ratio","short_name":"R29","type":"float","default":29,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_30","name":"Partial 30 Ratio","short_name":"R30","type":"float","default":30,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_31","name":"Partial 31 Ratio","short_name":"R31","type":"float","default":31,"min":1,"max":64,"step":0.01},
{"key":"partials_ratio_32","name":"Partial 32 Ratio","short_name":"R32","type":"float","default":32,"min":1,"max":64,"step":0.01},
{"key":"partials_band_1","name":"Partial 1 Level","short_name":"L1","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_2","name":"Partial 2 Level","short_name":"L2","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_3","name":"Partial 3 Level","short_name":"L3","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_4","name":"Partial 4 Level","short_name":"L4","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_5","name":"Partial 5 Level","short_name":"L5","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_6","name":"Partial 6 Level","short_name":"L6","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_7","name":"Partial 7 Level","short_name":"L7","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_8","name":"Partial 8 Level","short_name":"L8","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_9","name":"Partial 9 Level","short_name":"L9","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_10","name":"Partial 10 Level","short_name":"L10","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_11","name":"Partial 11 Level","short_name":"L11","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_12","name":"Partial 12 Level","short_name":"L12","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_13","name":"Partial 13 Level","short_name":"L13","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_14","name":"Partial 14 Level","short_name":"L14","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_15","name":"Partial 15 Level","short_name":"L15","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_16","name":"Partial 16 Level","short_name":"L16","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_17","name":"Partial 17 Level","short_name":"L17","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_18","name":"Partial 18 Level","short_name":"L18","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_19","name":"Partial 19 Level","short_name":"L19","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_20","name":"Partial 20 Level","short_name":"L20","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_21","name":"Partial 21 Level","short_name":"L21","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_22","name":"Partial 22 Level","short_name":"L22","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_23","name":"Partial 23 Level","short_name":"L23","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_24","name":"Partial 24 Level","short_name":"L24","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_25","name":"Partial 25 Level","short_name":"L25","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_26","name":"Partial 26 Level","short_name":"L26","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_27","name":"Partial 27 Level","short_name":"L27","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_28","name":"Partial 28 Level","short_name":"L28","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_29","name":"Partial 29 Level","short_name":"L29","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_30","name":"Partial 30 Level","short_name":"L30","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_31","name":"Partial 31 Level","short_name":"L31","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_band_32","name":"Partial 32 Level","short_name":"L32","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"partials_divisor_1","name":"Subharmonic 1 Divider","short_name":"D1","type":"float","default":1,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_2","name":"Subharmonic 2 Divider","short_name":"D2","type":"float","default":2,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_3","name":"Subharmonic 3 Divider","short_name":"D3","type":"float","default":3,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_4","name":"Subharmonic 4 Divider","short_name":"D4","type":"float","default":4,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_5","name":"Subharmonic 5 Divider","short_name":"D5","type":"float","default":5,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_6","name":"Subharmonic 6 Divider","short_name":"D6","type":"float","default":6,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_7","name":"Subharmonic 7 Divider","short_name":"D7","type":"float","default":7,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_8","name":"Subharmonic 8 Divider","short_name":"D8","type":"float","default":8,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_9","name":"Subharmonic 9 Divider","short_name":"D9","type":"float","default":9,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_10","name":"Subharmonic 10 Divider","short_name":"D10","type":"float","default":10,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_11","name":"Subharmonic 11 Divider","short_name":"D11","type":"float","default":11,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_12","name":"Subharmonic 12 Divider","short_name":"D12","type":"float","default":12,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_13","name":"Subharmonic 13 Divider","short_name":"D13","type":"float","default":13,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_14","name":"Subharmonic 14 Divider","short_name":"D14","type":"float","default":14,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_15","name":"Subharmonic 15 Divider","short_name":"D15","type":"float","default":15,"min":1,"max":64,"step":0.01},
{"key":"partials_divisor_16","name":"Subharmonic 16 Divider","short_name":"D16","type":"float","default":16,"min":1,"max":64,"step":0.01},
{"key":"bore_reed","name":"Reed Stiffness","short_name":"REED","type":"float","default":48,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_tube","name":"Tube Brightness","short_name":"TUBE","type":"float","default":48,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_loss","name":"Bore Damping","short_name":"LOSS","type":"float","default":26,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_air","name":"Air Noise","short_name":"AIR","type":"float","default":18,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_bell","name":"Bell Closure","short_name":"BELL","type":"float","default":0,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_drive","name":"Breath Drive","short_name":"DRV","type":"float","default":45,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_glide","name":"Pitch Glide","short_name":"GLID","type":"float","default":12,"min":0,"max":240,"step":1,"unit":"ms"},
{"key":"bore_width","name":"Radiation Width","short_name":"WID","type":"float","default":25,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_jet_mix","name":"Jet Mix","short_name":"JET","type":"float","default":0,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_spectral_mix","name":"Spectral Mix","short_name":"SPEC","type":"float","default":92,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_spectral_freeze","name":"Spectral Freeze","short_name":"FRZ","type":"float","default":100,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_spectral_blur","name":"Spectral Blur","short_name":"BLUR","type":"float","default":62,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_breath_bend","name":"Breath Bend","short_name":"BEND","type":"float","default":12,"min":-24,"max":24,"step":1,"unit":"st"},
{"key":"bore_roll_depth","name":"Roll Depth","short_name":"ROLL","type":"float","default":75,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_elevation_depth","name":"Elevation Depth","short_name":"ELEV","type":"float","default":85,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_yaw_depth","name":"Yaw Depth","short_name":"YAW","type":"float","default":80,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_spectral_tilt","name":"Spectral Tilt","short_name":"TILT","type":"float","default":0,"min":-100,"max":100,"step":1,"unit":"%"},
{"key":"bore_pitch_track","name":"Frozen Pitch Tracking","short_name":"TRAK","type":"float","default":25,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_partial_drift","name":"Partial Drift","short_name":"DRFT","type":"float","default":55,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_frozen_air","name":"Frozen Air","short_name":"HAZE","type":"float","default":40,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_memory_morph","name":"Yaw Memory Morph","short_name":"MORF","type":"float","default":85,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"bore_octave","name":"Bore Octave","short_name":"OCT","type":"int","default":0,"min":-2,"max":2,"step":1,"unit":"oct"},
{"key":"lowform_body","name":"Lowform Body","short_name":"BODY","type":"enum","default":0,"options":["PRESS","SWARM","ACID","RAVE","THROAT","SYNC"]},
{"key":"lowform_tune","name":"Lowform Transpose","short_name":"TUNE","type":"float","default":0,"min":-48,"max":48,"step":0.1,"unit":"st"},
{"key":"lowform_width","name":"Lowform Stereo Width","short_name":"WID","type":"float","default":45,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_level","name":"Lowform Level","short_name":"LVL","type":"float","default":80,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_foundation_wave","name":"Foundation Wave","short_name":"FWAV","type":"enum","default":0,"options":["SINE","TRI","ROUND"]},
{"key":"lowform_foundation_octave","name":"Foundation Octave","short_name":"FOCT","type":"float","default":0,"min":-1,"max":0,"step":1},
{"key":"lowform_foundation_level","name":"Foundation Level","short_name":"FND","type":"float","default":80,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_body_level","name":"Body Level","short_name":"BODL","type":"float","default":65,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_a","name":"Body Control A","short_name":"WAVE","type":"float","default":42,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_b","name":"Body Control B","short_name":"PRES","type":"float","default":48,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_c","name":"Body Control C","short_name":"PW","type":"float","default":40,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_d","name":"Body Control D","short_name":"CROSS","type":"float","default":24,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_e","name":"Body Control E","short_name":"DRIVE","type":"float","default":45,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_body_decay","name":"Body Decay","short_name":"BDEC","type":"float","default":12000,"min":20,"max":12000,"step":1,"unit":"ms"},
{"key":"lowform_texture_type","name":"Texture Type","short_name":"TYPE","type":"enum","default":0,"options":["OFF","NOISE","CORR","RING","WIRE"]},
{"key":"lowform_texture_level","name":"Texture Level","short_name":"LVL","type":"float","default":0,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_texture_color","name":"Texture Colour","short_name":"COLR","type":"float","default":52,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_texture_track","name":"Texture Pitch Track","short_name":"TRK","type":"float","default":72,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_texture_width","name":"Texture Width","short_name":"TWID","type":"float","default":45,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_filter_type","name":"Filter Type","short_name":"FILT","type":"enum","default":2,"options":["OFF","LP12","LP24","BP","HP","NOTCH"]},
{"key":"lowform_cutoff","name":"Filter Cutoff","short_name":"CUT","type":"float","default":1200,"min":20,"max":18000,"step":1,"unit":"Hz"},
{"key":"lowform_resonance","name":"Filter Resonance","short_name":"RES","type":"float","default":18,"min":0,"max":95,"step":1,"unit":"%"},
{"key":"lowform_filter_drive","name":"Filter Drive","short_name":"FDRV","type":"float","default":25,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_keytrack","name":"Filter Key Track","short_name":"KEY","type":"float","default":34,"min":-100,"max":100,"step":1,"unit":"%"},
{"key":"lowform_filter_env","name":"Filter Envelope","short_name":"FENV","type":"float","default":1.4,"min":-8,"max":8,"step":0.05,"unit":"oct"},
{"key":"lowform_filter_decay","name":"Filter Envelope Decay","short_name":"FDEC","type":"float","default":180,"min":5,"max":4000,"step":1,"unit":"ms"},
{"key":"lowform_punch","name":"Pitch Punch","short_name":"PUNC","type":"float","default":3,"min":-24,"max":48,"step":0.1,"unit":"st"},
{"key":"lowform_punch_time","name":"Pitch Punch Time","short_name":"PTIM","type":"float","default":48,"min":1,"max":1000,"step":1,"unit":"ms"},
{"key":"lowform_drive","name":"Lowform Overload","short_name":"DRIV","type":"float","default":0,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_low_return","name":"Foundation Low Return","short_name":"LOW","type":"float","default":72,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"lowform_texture_decay","name":"Texture Decay","short_name":"TDEC","type":"float","default":12000,"min":20,"max":12000,"step":1,"unit":"ms"},
{"key":"lowform_texture_attack","name":"Texture Attack","short_name":"TATK","type":"float","default":0,"min":0,"max":2000,"step":1,"unit":"ms"},
{"key":"noise_type","name":"Noise Type","short_name":"TYPE","type":"enum","default":0,"options":["BANK","DUST","CRKL","STAT","CLIK","CUTS","DATA"]},
{"key":"noise_tune","name":"Noise Transpose","short_name":"TUNE","type":"float","default":0,"min":-48,"max":48,"step":0.1,"unit":"st"},
{"key":"noise_width","name":"Noise Stereo Width","short_name":"WID","type":"float","default":50,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"noise_level","name":"Noise Level","short_name":"LVL","type":"float","default":75,"min":0,"max":100,"step":1,"unit":"%"},
{"key":"noise_color","name":"Noise Color","short_name":"COLR","type":"enum","default":0,"options":["WHT","PINK","BRWN","BLUE"]},
{"key":"noise_tone","name":"Noise Low Pass","short_name":"TONE","type":"float","default":16000,"min":20,"max":20000,"step":1,"unit":"Hz"},
{"key":"noise_bits","name":"Noise Resolution","short_name":"BITS","type":"float","default":24,"min":2,"max":24,"step":0.1},
{"key":"noise_seed","name":"Noise Seed","short_name":"SEED","type":"float","default":1,"min":0,"max":65535,"step":1},
{"key":"noise_count","name":"Band Count","short_name":"BAND","type":"float","default":8,"min":1,"max":32,"step":0.1},
{"key":"noise_bandwidth","name":"Band Width","short_name":"BW","type":"float","default":2,"min":0.1,"max":48,"step":0.1},
{"key":"noise_tilt","name":"Band Tilt","short_name":"TILT","type":"float","default":0,"min":-24,"max":12,"step":0.5},
{"key":"noise_stretch","name":"Band Stretch","short_name":"STR","type":"float","default":1,"min":0.25,"max":4,"step":0.01},
{"key":"noise_motion","name":"Band Motion","short_name":"MOVE","type":"float","default":0,"min":0,"max":24,"step":0.1},
{"key":"noise_motion_rate","name":"Band Motion Rate","short_name":"RATE","type":"float","default":0.2,"min":0.01,"max":20,"step":0.01},
{"key":"noise_leak","name":"Unfiltered Noise","short_name":"LEAK","type":"float","default":0,"min":0,"max":100,"step":1},
{"key":"noise_style","name":"Band Grid","short_name":"GRID","type":"enum","default":0,"options":["HARM","ODD","METL","CUST"]},
{"key":"noise_rate","name":"Event Rate","short_name":"RATE","type":"float","default":20,"min":0.1,"max":2000,"step":0.1},
{"key":"noise_size","name":"Event Size","short_name":"SIZE","type":"float","default":1.2,"min":0.02,"max":500,"step":0.01},
{"key":"noise_clump","name":"Event Clustering","short_name":"CLMP","type":"float","default":20,"min":0,"max":100,"step":1},
{"key":"noise_edge","name":"Event Edge","short_name":"EDGE","type":"float","default":25,"min":0,"max":100,"step":1},
{"key":"noise_variation","name":"Event Variation","short_name":"VAR","type":"float","default":75,"min":0,"max":100,"step":1},
{"key":"noise_bed","name":"Noise Bed","short_name":"BED","type":"float","default":0,"min":0,"max":100,"step":1},
{"key":"noise_repeat","name":"Event Repeats","short_name":"REPT","type":"float","default":1,"min":1,"max":16,"step":1},
{"key":"noise_fault","name":"Data Variation","short_name":"FAIL","type":"float","default":25,"min":0,"max":100,"step":1},
{"key":"noise_ratio_1","name":"Band 1 Ratio","short_name":"R1","type":"float","default":1,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_2","name":"Band 2 Ratio","short_name":"R2","type":"float","default":2,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_3","name":"Band 3 Ratio","short_name":"R3","type":"float","default":3,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_4","name":"Band 4 Ratio","short_name":"R4","type":"float","default":4,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_5","name":"Band 5 Ratio","short_name":"R5","type":"float","default":5,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_6","name":"Band 6 Ratio","short_name":"R6","type":"float","default":6,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_7","name":"Band 7 Ratio","short_name":"R7","type":"float","default":7,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_8","name":"Band 8 Ratio","short_name":"R8","type":"float","default":8,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_9","name":"Band 9 Ratio","short_name":"R9","type":"float","default":9,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_10","name":"Band 10 Ratio","short_name":"R10","type":"float","default":10,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_11","name":"Band 11 Ratio","short_name":"R11","type":"float","default":11,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_12","name":"Band 12 Ratio","short_name":"R12","type":"float","default":12,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_13","name":"Band 13 Ratio","short_name":"R13","type":"float","default":13,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_14","name":"Band 14 Ratio","short_name":"R14","type":"float","default":14,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_15","name":"Band 15 Ratio","short_name":"R15","type":"float","default":15,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_16","name":"Band 16 Ratio","short_name":"R16","type":"float","default":16,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_17","name":"Band 17 Ratio","short_name":"R17","type":"float","default":17,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_18","name":"Band 18 Ratio","short_name":"R18","type":"float","default":18,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_19","name":"Band 19 Ratio","short_name":"R19","type":"float","default":19,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_20","name":"Band 20 Ratio","short_name":"R20","type":"float","default":20,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_21","name":"Band 21 Ratio","short_name":"R21","type":"float","default":21,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_22","name":"Band 22 Ratio","short_name":"R22","type":"float","default":22,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_23","name":"Band 23 Ratio","short_name":"R23","type":"float","default":23,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_24","name":"Band 24 Ratio","short_name":"R24","type":"float","default":24,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_25","name":"Band 25 Ratio","short_name":"R25","type":"float","default":25,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_26","name":"Band 26 Ratio","short_name":"R26","type":"float","default":26,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_27","name":"Band 27 Ratio","short_name":"R27","type":"float","default":27,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_28","name":"Band 28 Ratio","short_name":"R28","type":"float","default":28,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_29","name":"Band 29 Ratio","short_name":"R29","type":"float","default":29,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_30","name":"Band 30 Ratio","short_name":"R30","type":"float","default":30,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_31","name":"Band 31 Ratio","short_name":"R31","type":"float","default":31,"min":1,"max":64,"step":0.05},
{"key":"noise_ratio_32","name":"Band 32 Ratio","short_name":"R32","type":"float","default":32,"min":1,"max":64,"step":0.05},
{"key":"noise_band_1","name":"Band 1 Level","short_name":"L1","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_2","name":"Band 2 Level","short_name":"L2","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_3","name":"Band 3 Level","short_name":"L3","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_4","name":"Band 4 Level","short_name":"L4","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_5","name":"Band 5 Level","short_name":"L5","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_6","name":"Band 6 Level","short_name":"L6","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_7","name":"Band 7 Level","short_name":"L7","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_8","name":"Band 8 Level","short_name":"L8","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_9","name":"Band 9 Level","short_name":"L9","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_10","name":"Band 10 Level","short_name":"L10","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_11","name":"Band 11 Level","short_name":"L11","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_12","name":"Band 12 Level","short_name":"L12","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_13","name":"Band 13 Level","short_name":"L13","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_14","name":"Band 14 Level","short_name":"L14","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_15","name":"Band 15 Level","short_name":"L15","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_16","name":"Band 16 Level","short_name":"L16","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_17","name":"Band 17 Level","short_name":"L17","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_18","name":"Band 18 Level","short_name":"L18","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_19","name":"Band 19 Level","short_name":"L19","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_20","name":"Band 20 Level","short_name":"L20","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_21","name":"Band 21 Level","short_name":"L21","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_22","name":"Band 22 Level","short_name":"L22","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_23","name":"Band 23 Level","short_name":"L23","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_24","name":"Band 24 Level","short_name":"L24","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_25","name":"Band 25 Level","short_name":"L25","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_26","name":"Band 26 Level","short_name":"L26","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_27","name":"Band 27 Level","short_name":"L27","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_28","name":"Band 28 Level","short_name":"L28","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_29","name":"Band 29 Level","short_name":"L29","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_30","name":"Band 30 Level","short_name":"L30","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_31","name":"Band 31 Level","short_name":"L31","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"noise_band_32","name":"Band 32 Level","short_name":"L32","type":"float","default":1,"min":-1,"max":1,"step":0.01},
{"key":"fm_mode","name":"FM Articulation","short_name":"MODE","type":"enum","default":0,"options":["TONE","DRUM"]},
{"key":"fm_tune","name":"FM Transpose","short_name":"TUNE","type":"float","default":0,"min":-48,"max":48,"step":0.1},
{"key":"fm_width","name":"FM Stereo Width","short_name":"WID","type":"float","default":35,"min":0,"max":100,"step":1},
{"key":"fm_level","name":"FM Level","short_name":"LVL","type":"float","default":75,"min":0,"max":100,"step":1},
{"key":"fm_algorithm","name":"FM Routing","short_name":"ALG","type":"enum","default":0,"options":["2OP","SER","PAR","RING"]},
{"key":"fm_ratio1","name":"Modulator 1 Ratio","short_name":"RAT1","type":"float","default":1,"min":0.125,"max":32,"step":0.125},
{"key":"fm_index1","name":"Modulator 1 Index","short_name":"IDX1","type":"float","default":1,"min":0,"max":12,"step":0.05},
{"key":"fm_feedback","name":"FM Feedback","short_name":"FDBK","type":"float","default":0,"min":0,"max":90,"step":1},
{"key":"fm_ratio2","name":"Modulator 2 Ratio","short_name":"RAT2","type":"float","default":2,"min":0.125,"max":32,"step":0.125},
{"key":"fm_index2","name":"Modulator 2 Index","short_name":"IDX2","type":"float","default":2,"min":0,"max":12,"step":0.05},
{"key":"fm_detune","name":"FM Stereo Detune","short_name":"DETN","type":"float","default":0,"min":0,"max":30,"step":0.1},
{"key":"fm_mix","name":"FM Wet Mix","short_name":"MIX","type":"float","default":100,"min":0,"max":100,"step":1},
{"key":"fm_cutoff","name":"FM Filter Cutoff","short_name":"CUTO","type":"float","default":18000,"min":20,"max":20000,"step":1},
{"key":"fm_resonance","name":"FM Filter Resonance","short_name":"RES","type":"float","default":0,"min":0,"max":85,"step":1},
{"key":"fm_drive","name":"FM Drive","short_name":"DRIV","type":"float","default":0,"min":0,"max":100,"step":1},
{"key":"fm_decay","name":"FM Drum Decay","short_name":"DEC","type":"float","default":600,"min":10,"max":8000,"step":1},
{"key":"fm_fm_decay","name":"FM Index Decay","short_name":"FDEC","type":"float","default":120,"min":2,"max":4000,"step":1},
{"key":"fm_bend","name":"FM Pitch Sweep","short_name":"BEND","type":"float","default":24,"min":-48,"max":48,"step":0.1},
{"key":"fm_sweep_time","name":"FM Pitch Sweep Time","short_name":"TIME","type":"float","default":25,"min":1,"max":2000,"step":1},
{"key":"fm_impact","name":"FM Impact","short_name":"HIT","type":"float","default":20,"min":0,"max":100,"step":1},
{"key":"fm_noise","name":"FM Noise Body","short_name":"NOIS","type":"float","default":0,"min":0,"max":100,"step":1},
{"key":"fm_noise_decay","name":"FM Noise Decay","short_name":"NDEC","type":"float","default":70,"min":1,"max":4000,"step":1},
{"key":"fm_hardness","name":"FM Impact Hardness","short_name":"HARD","type":"float","default":60,"min":0,"max":100,"step":1},
{"key":"fm_harm","name":"Operator Harmonics","short_name":"HARM","type":"float","default":0,"min":-100,"max":100,"step":1},
{"key":"fm_attack1","name":"Modulator 1 Attack","short_name":"ATK1","type":"float","default":0,"min":0,"max":4000,"step":1},
{"key":"fm_decay1","name":"Modulator 1 Decay","short_name":"DEC1","type":"float","default":750,"min":0,"max":8000,"step":1},
{"key":"fm_end1","name":"Modulator 1 End Level","short_name":"END1","type":"float","default":35,"min":-1,"max":100,"step":1},
{"key":"fm_curve1","name":"Modulator 1 Curve","short_name":"CRV1","type":"enum","default":1,"options":["LIN","EXP","LOG"]},
{"key":"fm_attack2","name":"Modulator 2 Attack","short_name":"ATK2","type":"float","default":0,"min":0,"max":4000,"step":1},
{"key":"fm_decay2","name":"Modulator 2 Decay","short_name":"DEC2","type":"float","default":1200,"min":0,"max":8000,"step":1},
{"key":"fm_end2","name":"Modulator 2 End Level","short_name":"END2","type":"float","default":20,"min":-1,"max":100,"step":1},
{"key":"fm_curve2","name":"Modulator 2 Curve","short_name":"CRV2","type":"enum","default":1,"options":["LIN","EXP","LOG"]},
{"key":"table_type","name":"Table Variant","short_name":"TYPE","type":"enum","default":0,"options":["WAVE","SPLINE","WT DRUM"]},
{"key":"table_tune","name":"Transpose","short_name":"TUNE","type":"float","default":0,"min":-48,"max":48,"step":0.1},
{"key":"table_width","name":"Stereo Width","short_name":"WID","type":"float","default":40,"min":0,"max":100,"step":1},
{"key":"table_level","name":"Generator Level","short_name":"LVL","type":"float","default":75,"min":0,"max":100,"step":1},
{"key":"table_art","name":"Articulation","short_name":"ART","type":"enum","default":0,"options":["TONE","HIT"]},
{"key":"table_decay","name":"Hit Decay","short_name":"DEC","type":"float","default":650,"min":10,"max":12000,"step":1},
{"key":"table_noise","name":"Noise Level","short_name":"NOIS","type":"float","default":0,"min":0,"max":100,"step":1},
{"key":"table_drive","name":"Drive","short_name":"DRIV","type":"float","default":0,"min":0,"max":100,"step":1},
{"key":"table_shape","name":"Wave Shape","short_name":"SHAP","type":"enum","default":0,"options":["SINE","TRI","SAW","SQR"]},
{"key":"table_pulse","name":"Pulse Width","short_name":"PW","type":"float","default":50,"min":5,"max":95,"step":0.1},
{"key":"table_detune","name":"Wave Detune","short_name":"DET","type":"float","default":0,"min":0,"max":50,"step":0.1},
{"key":"table_sub","name":"Wave Sub Level","short_name":"SUB","type":"float","default":0,"min":0,"max":100,"step":1},
{"key":"table_cutoff","name":"Filter Cutoff","short_name":"CUT","type":"float","default":18000,"min":20,"max":20000,"step":1},
{"key":"table_resonance","name":"Filter Resonance","short_name":"RES","type":"float","default":0,"min":0,"max":95,"step":1},
{"key":"table_points","name":"Spline Points","short_name":"PTS","type":"float","default":4,"min":1,"max":32,"step":0.1},
{"key":"table_evolution","name":"Spline Evolution","short_name":"EVOL","type":"float","default":16,"min":1,"max":4096,"step":0.1},
{"key":"table_curve","name":"Spline Curvature","short_name":"CURV","type":"float","default":100,"min":0,"max":100,"step":1},
{"key":"table_drift","name":"Spline Pitch Drift","short_name":"DRFT","type":"float","default":0.15,"min":0,"max":12,"step":0.01},
{"key":"table_drift_rate","name":"Spline Drift Time","short_name":"RATE","type":"float","default":100,"min":1,"max":1000,"step":1},
{"key":"table_dynamics","name":"Spline Dynamics","short_name":"DYN","type":"float","default":20,"min":0,"max":100,"step":1},
{"key":"table_seed","name":"Spline Seed","short_name":"SEED","type":"int","default":1,"min":0,"max":65535,"step":1},
{"key":"table_model","name":"Drum Start","short_name":"MODL","type":"enum","default":0,"options":["KICK","SNARE","TOM","HAT","CLAP","METAL"]},
{"key":"table_bank_a","name":"Oscillator A Bank","short_name":"BNKA","type":"enum","default":0,"options":["SINE","ROUND","SAW","ODD","METAL","FORM","HOLLOW","GLASS"]},
{"key":"table_pos_a","name":"Oscillator A Position","short_name":"POSA","type":"float","default":0,"min":0,"max":100,"step":1},
{"key":"table_bank_b","name":"Oscillator B Bank","short_name":"BNKB","type":"enum","default":1,"options":["SINE","ROUND","SAW","ODD","METAL","FORM","HOLLOW","GLASS"]},
{"key":"table_pos_b","name":"Oscillator B Position","short_name":"POSB","type":"float","default":25,"min":0,"max":100,"step":1},
{"key":"table_blend","name":"Oscillator Blend","short_name":"BLND","type":"float","default":15,"min":0,"max":100,"step":1},
{"key":"table_ratio","name":"Oscillator Ratio","short_name":"RATI","type":"float","default":1,"min":0.125,"max":16,"step":0.01},
{"key":"table_fm","name":"Phase Modulation","short_name":"FM","type":"float","default":0,"min":0,"max":100,"step":1},
{"key":"table_wt_detune","name":"Drum Detune","short_name":"DET","type":"float","default":0,"min":0,"max":50,"step":0.1},
{"key":"table_bend","name":"Pitch Sweep","short_name":"BEND","type":"float","default":24,"min":-48,"max":48,"step":0.1},
{"key":"table_pitch_decay","name":"Pitch Sweep Time","short_name":"PDEC","type":"float","default":30,"min":1,"max":2000,"step":0.1},
{"key":"table_scan","name":"Table Sweep","short_name":"SCAN","type":"float","default":30,"min":-100,"max":100,"step":1},
{"key":"table_scan_decay","name":"Table Sweep Time","short_name":"SDEC","type":"float","default":60,"min":1,"max":4000,"step":0.1},
{"key":"table_wt_sub","name":"Drum Sub Level","short_name":"SUB","type":"float","default":35,"min":0,"max":100,"step":1},
{"key":"table_impact","name":"Impact Level","short_name":"IMPT","type":"float","default":25,"min":0,"max":100,"step":1},
{"key":"table_noise_decay","name":"Noise Decay","short_name":"NDEC","type":"float","default":40,"min":1,"max":4000,"step":0.1},
{"key":"table_color","name":"Noise Color","short_name":"COLR","type":"enum","default":0,"options":["WHITE","PINK","HP","METAL"]},
{"key":"table_tone","name":"Drum Brightness","short_name":"TONE","type":"float","default":65,"min":0,"max":100,"step":1},
{"key":"table_compression","name":"Drum Compression","short_name":"COMP","type":"float","default":10,"min":0,"max":100,"step":1},
{"key":"join","name":"Join","short_name":"JOIN","type":"float","min":0,"max":1,"step":0.01,"default":1},
{"key":"output_gain","name":"Level","short_name":"LEVEL","type":"float","min":0,"max":2,"step":0.01,"default":1},
{"key":"bank_slot","name":"Bank Selected Pad","short_name":"PAD","type":"int","min":1,"max":16,"default":1},
{"key":"bank_start","name":"Bank Start","short_name":"START","type":"float","min":0,"max":1,"default":0},
{"key":"bank_end","name":"Bank End","short_name":"END","type":"float","min":0,"max":1,"default":1},
{"key":"bank_rate","name":"Bank Pad Ratio","short_name":"RTO","type":"float","min":0.125,"max":8,"default":1},
{"key":"bank_reverse","name":"Bank Reverse","short_name":"REV","type":"int","min":0,"max":1,"default":0},
{"key":"bank_level","name":"Bank Level","short_name":"LVL","type":"float","min":0,"max":2,"default":1},
{"key":"bank_attack","name":"Bank Attack","short_name":"ATK","type":"float","min":1,"max":10000,"default":5},
{"key":"bank_release","name":"Bank Release","short_name":"REL","type":"float","min":5,"max":10000,"default":40},
{"key":"bank_fade","name":"Bank Loop Fade","short_name":"FADE","type":"float","min":2,"max":100,"default":8},
{"key":"bank_master_rate","name":"Bank Global Rate","short_name":"RATE","type":"float","min":0.125,"max":8,"default":1},
{"key":"bank_pan","name":"Bank Pad Pan","short_name":"PAN","type":"float","min":-100,"max":100,"default":0},
{"key":"bank_play","name":"Bank Pad Playback","short_name":"PLAY","type":"enum","options":["Held loop","One shot"],"default":0},
{"key":"bank_choke","name":"Bank Pad Choke Group","short_name":"CHOK","type":"int","min":0,"max":4,"default":0},
{"key":"bank_record_source","name":"Bank Record Source","short_name":"SRC","type":"enum","options":["Input","Main Mix","Part A","Part B"],"default":2},
{"key":"voice_mode","name":"Key Voice Mode","short_name":"VOICE","type":"enum","options":["Poly","Mono","Legato"],"default":0},
{"key":"polyphony_comp","name":"Polyphony Compensation","short_name":"POLY COMP","type":"enum","options":["Off","On"],"default":1},
{"key":"midi_note_route","name":"MIDI Note Route","short_name":"ROUT","min":0,"max":1,"default":0,"options":["Parts","Focus"],"type":"enum"},
{"key":"midi_note_channel","name":"MIDI Focus Channel","short_name":"CHAN","min":1,"max":4,"default":1,"type":"int"},
{"key":"midi_bend_range","name":"MIDI Bend Range","short_name":"BEND","min":0,"max":24,"default":2,"unit":"st","type":"int"},
{"key":"midi_mod_target","name":"MIDI Mod Wheel","short_name":"WHEL","min":0,"max":2,"default":0,"options":["Off","Stack","Character"],"type":"enum"},
{"key":"midi_velocity_depth","name":"MIDI Velocity Depth","short_name":"VELO","min":0,"max":100,"default":0,"unit":"%","type":"int"},
{"key":"midi_sync_source","name":"MIDI Sync Source","short_name":"SYNC","min":0,"max":1,"default":0,"options":["Internal","Move"],"type":"enum"},
{"key":"midi_sync_transport","name":"MIDI Transport Follow","short_name":"RUN","min":0,"max":1,"default":0,"options":["Tempo Only","Follow Clips"],"type":"enum"},
{"key":"midi_control_mode","name":"MIDI Control Mode","short_name":"MODE","type":"enum","options":["Auto","NRPN","Generic CC","MNLT","E16 Remote","E16 + MNLT","Off"],"default":0},
{"key":"midi_cc_channel","name":"Generic CC Channel","short_name":"CC CH","type":"int","min":1,"max":16,"step":1,"default":9},
{"key":"midi_cc_base","name":"Generic CC Base","short_name":"CC BASE","type":"int","min":0,"max":120,"step":1,"default":20},
{"key":"midi_takeover","name":"MIDI Takeover","short_name":"TAKEOVER","type":"enum","options":["Pickup","Jump"],"default":0},
{"key":"midi_control_part","name":"Controller Part","short_name":"PART","type":"enum","options":["A","B","C","D"],"default":0},
{"key":"amp_attack","name":"Amp Attack","short_name":"ATK","type":"float","min":0,"max":10000,"step":1,"default":3,"unit":"ms"},
{"key":"amp_decay","name":"Amp Decay","short_name":"DEC","type":"float","min":0,"max":10000,"step":1,"default":0,"unit":"ms"},
{"key":"amp_sustain","name":"Amp Sustain","short_name":"SUS","type":"float","min":0,"max":100,"step":1,"default":100,"unit":"%"},
{"key":"amp_release","name":"Amp Release","short_name":"REL","type":"float","min":0,"max":20000,"step":1,"default":25,"unit":"ms"},
{"key":"pressure_mode","name":"Pressure","short_name":"PRESS","type":"enum","options":["Off","Offset","Brake","Character","Both"],"default":1},
{"key":"hold_release_ms","name":"Pad Hold Auto Release","short_name":"HOLD OFF","type":"int","min":0,"max":60000,"default":0,"unit":"ms"},
{"key":"shift_held","name":"Shift Held","type":"int","min":0,"max":1,"access":"write"},
{"key":"delete_held","name":"Delete Held","type":"int","min":0,"max":1,"access":"write"},
{"key":"root_note","name":"Root Note","short_name":"ROOT","type":"note","mode":"multi","min_note":24,"max_note":96,"default":60},
{"key":"scale","name":"Scale","short_name":"SCALE","type":"enum","options":["Chromatic","Major","Minor","Dorian","Mixolydian","Lydian","Phrygian","Locrian","Whole Tone","Half-whole Dim.","Whole-half Dim.","Minor Blues","Minor Pentatonic","Major Pentatonic","Harmonic Minor","Harmonic Major","Dorian #4","Phrygian Dominant","Melodic Minor","Lydian Augmented","Lydian Dominant","Super Locrian","8-Tone Spanish","Bhairav","Hungarian Minor"],"default":0},
{"key":"record_lane","name":"Record Lane","short_name":"LANE","type":"int","min":1,"max":4,"default":1},
{"key":"record_source","name":"Record Source","short_name":"SOURCE","type":"enum","options":["Input","Main Mix","Part A","Part B","Part C","Part D"],"default":0},
{"key":"record_gain","name":"Record Gain","short_name":"REC LVL","type":"float","min":0,"max":4,"step":0.01,"default":1},
{"key":"monitor_level","name":"Monitor","short_name":"MON","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"clear_lane","name":"Clear Lane","short_name":"CLEAR","type":"enum","options":["Keep","Clear"],"default":0},
{"key":"sample_trim_start","name":"Trim Start","short_name":"START","type":"float","min":0,"max":0.99,"step":0.01,"default":0},
{"key":"sample_trim_end","name":"Trim End","short_name":"END","type":"float","min":0.01,"max":1,"step":0.01,"default":1},
{"key":"sample_reverse","name":"Reverse Sample","short_name":"REV","type":"enum","options":["Keep","Apply"],"default":0},
{"key":"sample_normalize","name":"Normalize Sample","short_name":"NORM","type":"enum","options":["Keep","Apply"],"default":0},
{"key":"sample_fade","name":"Edge Fade","short_name":"FADE","type":"enum","options":["Keep","Apply"],"default":0},
{"key":"sample_trim_apply","name":"Apply Trim","short_name":"TRIM","type":"enum","options":["Keep","Apply"],"default":0},
{"key":"motion_mode","name":"Motion Mode","short_name":"MODE","type":"enum","options":["Forward","Reverse","Hover","Round Trip","Moving Loop","Mirror","Zigzag","Drunk"],"default":0},
{"key":"motion_sound","name":"Motion Sound","short_name":"SOUND","type":"enum","options":["Continuous","Packets","Motor","Bounce","Freeze","Iterate","Pulser","Doublets"],"default":0},
{"key":"motion_rate","name":"Packet Rate","short_name":"PKT RATE","type":"float","min":0.25,"max":20,"step":0.25,"default":4,"unit":"Hz"},
{"key":"motion_rate_basis","name":"Path Rate Basis","short_name":"BASIS","type":"enum","options":["Normal","Hertz"],"default":0},
{"key":"motion_path_rate","name":"Path Rate","short_name":"PATH RATE","type":"float","min":0.01,"max":80,"step":0.01,"default":1},
{"key":"motion_step","name":"Moving Loop Step","short_name":"STEP","type":"float","min":0,"max":1,"step":0.01,"default":0.05},
{"key":"motion_seed","name":"Motion Seed","short_name":"SEED","type":"int","min":1,"max":9999,"default":1},
{"key":"motion_travel","name":"Path Travel","short_name":"TRAVEL","type":"float","min":0,"max":1,"step":0.01,"default":1},
{"key":"motion_jitter","name":"Path Jitter","short_name":"JITTER","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"packet_duty","name":"Packet Duty","short_name":"DUTY","type":"float","min":2,"max":98,"step":1,"default":65,"unit":"%"},
{"key":"motor_rate","name":"Motor Rate","short_name":"M RATE","type":"float","min":0.05,"max":20,"step":0.05,"default":1,"unit":"Hz"},
{"key":"motor_symmetry","name":"Motor Symmetry","short_name":"SYM","type":"float","min":5,"max":95,"step":1,"default":50,"unit":"%"},
{"key":"motor_shape","name":"Motor Shape","short_name":"SHAPE","type":"enum","options":["Triangle","Rounded","Pulse","Exponential","Plateau"],"default":1},
{"key":"segment_trigger","name":"Event Trigger","short_name":"TRIGGER","type":"enum","options":["Clock","Packet","Turn"],"default":0},
{"key":"segment_overlap","name":"Event Overlap","short_name":"OVERLAP","type":"enum","options":["Cut","Layer"],"default":0},
{"key":"segment_layers","name":"Event Layers","short_name":"LAYERS","type":"int","min":1,"max":4,"default":2},
{"key":"segment_rate","name":"Event Rate","short_name":"EV RATE","type":"float","min":0.25,"max":80,"step":0.25,"default":4,"unit":"Hz"},
{"key":"segment_repeats","name":"Event Repeats","short_name":"REPEATS","type":"int","min":1,"max":16,"default":2},
{"key":"segment_step","name":"Event Step","short_name":"EV STEP","type":"float","min":0,"max":1,"step":0.01,"default":0.05},
{"key":"segment_pitch","name":"Pitch Scatter","short_name":"PITCH","type":"float","min":0,"max":12,"step":0.1,"default":0,"unit":"st"},
{"key":"segment_level","name":"Level Variation","short_name":"LEVEL","type":"float","min":0,"max":1,"step":0.01,"default":0.15},
{"key":"segment_curve","name":"Interval Curve","short_name":"CURVE","type":"float","min":-1,"max":1,"step":0.01,"default":0},
{"key":"lanes_mode","name":"Lanes Mode","short_name":"MODE","type":"enum","options":["Forward","Reverse","Ping Pong"],"default":0},
{"key":"lane_path","name":"Stack Path","short_name":"PATH","type":"enum","options":["Down","Up","Triangle","Sine","Steps Down","Steps Up","Manual","Random","Draw"],"default":2},
{"key":"stack_scan_paused","name":"Stack Scan","short_name":"SCAN","type":"enum","options":["Run","Hold"],"default":0,"live":true},
{"key":"clip_stack_hold","name":"Recorded Stack Hold","type":"int","min":0,"max":1,"access":"read","live":true},
{"key":"lane_blend","name":"Lane Transition","short_name":"BLEND","type":"enum","options":["Crossfade","Jump"],"default":0},
{"key":"lane_path_shape","name":"Path Shape","short_name":"SHAPE","type":"enum","options":["Linear","Smooth","Exponential","Plateau"],"default":0},
{"key":"lane_path_offset","name":"Path Offset","short_name":"OFFSET","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"lane_path_skew","name":"Path Skew","short_name":"SKEW","type":"float","min":0.02,"max":0.98,"step":0.01,"default":0.5},
{"key":"lane_path_curve","name":"Path Curve","short_name":"CURVE","type":"float","min":-1,"max":1,"step":0.01,"default":0},
{"key":"lane_slew","name":"Jump Slew","short_name":"SLEW","type":"float","min":0,"max":500,"step":1,"default":20,"unit":"ms"},
{"key":"lanes_stretch","name":"Stretch","short_name":"STRCH","type":"enum","options":["Off","On"],"default":1},
{"key":"stretch_ratio","name":"Stretch Ratio","short_name":"RATIO","type":"float","min":0.25,"max":4,"step":0.01,"default":1},
{"key":"lane_1_gain","name":"Lane 1","short_name":"L1","type":"float","min":0,"max":2,"step":0.01,"default":1},
{"key":"lane_2_gain","name":"Lane 2","short_name":"L2","type":"float","min":0,"max":2,"step":0.01,"default":1},
{"key":"lane_3_gain","name":"Lane 3","short_name":"L3","type":"float","min":0,"max":2,"step":0.01,"default":1},
{"key":"lane_4_gain","name":"Lane 4","short_name":"L4","type":"float","min":0,"max":2,"step":0.01,"default":1},
{"key":"grain_mode","name":"Grain Mode","short_name":"MODE","type":"enum","options":["Scan","Freeze","Cloud","Slice"],"default":0},
{"key":"grain_size","name":"Grain Size","short_name":"SIZE","type":"float","min":8,"max":1000,"step":1,"default":90,"unit":"ms"},
{"key":"grain_density","name":"Density","short_name":"DENS","type":"float","min":1,"max":96,"step":1,"default":24,"unit":"Hz"},
{"key":"grain_quality","name":"Grain Quality","short_name":"QUALITY","type":"enum","options":["4 Voices","8 Voices","16 Voices"],"default":1},
{"key":"grain_pitch","name":"Grain Pitch","short_name":"PITCH","type":"float","min":0.25,"max":4,"step":0.01,"default":1},
{"key":"grain_window","name":"Window","short_name":"WIN","type":"enum","options":["Parzen","Sine","Hann","Triangle","Gaussian","Bell"],"default":5},
{"key":"grain_spread","name":"Stereo Spread","short_name":"SPREAD","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"grain_spray","name":"Position Spray","short_name":"SPRAY","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"grain_bias","name":"Spray Bias","short_name":"BIAS","type":"enum","options":["Behind","Around","Ahead"],"default":1},
{"key":"grain_pitch_spray","name":"Pitch Spray","short_name":"P SPRAY","type":"float","min":0,"max":24,"step":0.1,"default":0,"unit":"st"},
{"key":"grain_reverse","name":"Reverse Chance","short_name":"REVERSE","type":"float","min":0,"max":100,"step":1,"default":0,"unit":"%"},
{"key":"grain_size_variation","name":"Size Variation","short_name":"SIZE VAR","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"grain_level_variation","name":"Level Variation","short_name":"LVL VAR","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"grain_timing","name":"Grain Timing","short_name":"TIMING","type":"enum","options":["Regular","Scatter"],"default":0},
{"key":"grain_timing_scatter","name":"Timing Scatter","short_name":"T SCAT","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"grain_envelope_skew","name":"Envelope Skew","short_name":"ENV SKEW","type":"float","min":-1,"max":1,"step":0.01,"default":0},
{"key":"grain_process","name":"Grain Process","short_name":"PROCESS","type":"enum","options":["Ordinary","Stutter","Shrink","Doublets","Sorter"],"default":0},
{"key":"grain_process_amount","name":"Process Amount","short_name":"AMOUNT","type":"float","min":0,"max":1,"step":0.01,"default":0.5},
{"key":"grain_regions","name":"Slice Regions","short_name":"REGIONS","type":"int","min":1,"max":64,"default":16},
{"key":"grain_advance","name":"Source Advance","short_name":"ADVANCE","type":"enum","options":["Scan","Per Grain"],"default":0},
{"key":"long_grain_mode","name":"Weave Mode","short_name":"MODE","type":"enum","options":["Scan","Freeze","Cloud","Slice"],"default":0},
{"key":"long_grain_length","name":"Layer Length","short_name":"LENGTH","type":"float","min":250,"max":12000,"step":10,"default":2000,"unit":"ms"},
{"key":"long_grain_layers","name":"Layer Count","short_name":"LAYERS","type":"int","min":1,"max":4,"default":2},
{"key":"long_grain_pitch","name":"Layer Pitch","short_name":"PITCH","type":"float","min":0.25,"max":4,"step":0.01,"default":1},
{"key":"long_grain_shape","name":"Layer Shape","short_name":"SHAPE","type":"enum","options":["Bell","Hann","Triangle","Plateau"],"default":3},
{"key":"long_grain_edge","name":"Plateau Edge","short_name":"EDGE","type":"float","min":5,"max":2000,"step":5,"default":120,"unit":"ms"},
{"key":"long_grain_spread","name":"Stereo Spread","short_name":"SPREAD","type":"float","min":0,"max":1,"step":0.01,"default":0.5},
{"key":"long_grain_reverse","name":"Reverse Chance","short_name":"REVERSE","type":"float","min":0,"max":100,"step":1,"default":0,"unit":"%"},
{"key":"long_grain_spray","name":"Position Spray","short_name":"SPRAY","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"long_grain_bias","name":"Spray Bias","short_name":"BIAS","type":"enum","options":["Behind","Around","Ahead"],"default":1},
{"key":"long_grain_duration_variation","name":"Duration Variation","short_name":"DUR VAR","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"long_grain_pitch_spray","name":"Pitch Spray","short_name":"P SPRAY","type":"float","min":0,"max":24,"step":0.1,"default":0,"unit":"st"},
{"key":"long_grain_level_variation","name":"Level Variation","short_name":"LVL VAR","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"long_grain_phase","name":"Layer Phase Spread","short_name":"PHASE","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"long_grain_advance","name":"Source Advance","short_name":"ADVANCE","type":"enum","options":["Scan","Per Layer"],"default":0},
{"key":"cutups_mode","name":"Cutups Mode","short_name":"MODE","type":"enum","options":["Forward","Reverse","Palindrome","Random","Walk","Random Cycle"],"default":0},
{"key":"cut_clock","name":"Cut Clock","short_name":"CLOCK","type":"enum","options":["Free","Tempo"],"default":1},
{"key":"cut_division","name":"Cut Division","short_name":"DIV","type":"enum","options":["1/4","1/8","1/8T","1/16","1/16T","1/32"],"default":3},
{"key":"cut_rate","name":"Free Cut Rate","short_name":"RATE","type":"float","min":0.25,"max":64,"step":0.25,"default":8,"unit":"Hz"},
{"key":"cut_time_variation","name":"Time Variation","short_name":"TIME VAR","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"cut_gate","name":"Cut Gate","short_name":"GATE","type":"float","min":5,"max":100,"step":1,"default":100,"unit":"%"},
{"key":"cut_join","name":"Cut Join","short_name":"JOIN","type":"float","min":0,"max":100,"step":1,"default":10,"unit":"ms"},
{"key":"cut_regions","name":"Cut Regions","short_name":"REGIONS","type":"int","min":1,"max":64,"default":16},
{"key":"cut_repeats","name":"Cut Repeats","short_name":"REPEATS","type":"int","min":1,"max":16,"default":1},
{"key":"cut_reverse","name":"Reverse Chance","short_name":"REVERSE","type":"float","min":0,"max":100,"step":1,"default":0,"unit":"%"},
{"key":"cut_pitch_variation","name":"Pitch Variation","short_name":"PITCH VAR","type":"float","min":0,"max":24,"step":0.1,"default":0,"unit":"st"},
{"key":"cut_level_variation","name":"Level Variation","short_name":"LEVEL VAR","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"cut_lane_order","name":"Lane Order","short_name":"LANE ORD","type":"enum","options":["Down","Up","Palindrome","Random","Pairs","Outside In","Center Out"],"default":0},
{"key":"cut_poly_path","name":"Poly Path","short_name":"POLY","type":"enum","options":["Together","Stagger","Rotate","Random"],"default":0},
{"key":"cut_region_mode","name":"Cut Region Source","short_name":"REGION SRC","type":"enum","options":["Equal","Transients","File","Edited","Auto"],"default":0},
{"key":"sample_mode","name":"Sample Playback","short_name":"PLAY MODE","type":"enum","options":["Forward","Reverse","Loop","Ping Pong"],"default":0},
{"key":"slice_region_mode","name":"Slice Region Source","short_name":"SLICE SRC","type":"enum","options":["Equal","Transients","File","Edited","Auto"],"default":1},
{"key":"slice_regions","name":"Equal Slice Count","short_name":"SLICES","type":"int","min":1,"max":128,"default":16},
{"key":"glitch_mode","name":"Glitch Mode","short_name":"MODE","type":"enum","options":["Repeat","Stutter","Scatter","Divide","Override"],"default":4},
{"key":"glitch_clock","name":"Glitch Clock","short_name":"CLOCK","type":"enum","options":["Free","Tempo"],"default":1},
{"key":"glitch_division","name":"Glitch Division","short_name":"DIV","type":"enum","options":["1/4","1/8","1/8T","1/16","1/16T","1/32"],"default":3},
{"key":"glitch_rate","name":"Free Glitch Rate","short_name":"RATE","type":"float","min":0.25,"max":64,"step":0.25,"default":8,"unit":"Hz"},
{"key":"glitch_slice","name":"Repeat Buffer","short_name":"BUFFER","type":"float","min":2,"max":160,"step":1,"default":32,"unit":"ms"},
{"key":"glitch_repeats","name":"Repeat Count","short_name":"REPEATS","type":"int","min":1,"max":16,"default":4},
{"key":"glitch_chance","name":"Hit Chance","short_name":"CHANCE","type":"float","min":0,"max":100,"step":1,"default":100,"unit":"%"},
{"key":"glitch_mix","name":"Buffer Override","short_name":"OVERRIDE","type":"float","min":0,"max":100,"step":1,"default":100,"unit":"%"},
{"key":"glitch_steps","name":"Pattern Length","short_name":"STEPS","type":"int","min":1,"max":16,"default":11},
{"key":"glitch_pulses","name":"Pattern Pulses","short_name":"PULSES","type":"int","min":0,"max":16,"default":5},
{"key":"glitch_rotate","name":"Pattern Rotate","short_name":"ROTATE","type":"int","min":0,"max":15,"default":0},
{"key":"glitch_jump","name":"History Jump","short_name":"JUMP","type":"float","min":0,"max":160,"step":1,"default":120,"unit":"ms"},
{"key":"glitch_pitch","name":"Pitch Range","short_name":"PITCH","type":"float","min":0,"max":24,"step":0.1,"default":7,"unit":"st"},
{"key":"glitch_reverse","name":"Reverse Chance","short_name":"REVERSE","type":"float","min":0,"max":100,"step":1,"default":25,"unit":"%"},
{"key":"glitch_decay","name":"Repeat Decay","short_name":"DECAY","type":"float","min":0,"max":100,"step":1,"default":90,"unit":"%"},
{"key":"glitch_seed","name":"Pattern Seed","short_name":"SEED","type":"int","min":1,"max":9999,"default":1},
{"key":"glitch_buffer_lock","name":"Glitch Buffer Lock","short_name":"LOCK","type":"enum","options":["Live","Locked"],"default":0,"live":true},
{"key":"waveset_group","name":"Waveset Group","short_name":"GROUP","type":"enum","options":["1 Cycle","2 Cycles","4 Cycles","8 Cycles","16 Cycles","32 Cycles"],"default":3},
{"key":"waveset_repeats","name":"Group Repeats","short_name":"REPEATS","type":"int","min":1,"max":16,"default":2},
{"key":"waveset_stride","name":"Group Stride","short_name":"STRIDE","type":"int","min":1,"max":16,"default":1},
{"key":"waveset_advance","name":"Source Advance","short_name":"ADVANCE","type":"enum","options":["Stretch","Preserve","Hold"],"default":0},
{"key":"waveset_direction","name":"Cycle Order","short_name":"ORDER","type":"enum","options":["Forward","Reverse","Pendulum","Shuffle"],"default":0},
{"key":"waveset_process","name":"Waveset Process","short_name":"PROCESS","type":"enum","options":["Repeat","Omit","Replace","Envelope","Multiply","Interpolate","Fractal","Harmonic","Group Reverse","Cycle Reverse"],"default":0},
{"key":"waveset_amount","name":"Process Depth","short_name":"DEPTH","type":"float","min":0,"max":100,"step":1,"default":0,"unit":"%"},
{"key":"waveset_detail","name":"Crossing Detail","short_name":"DETAIL","type":"enum","options":["Raw","8 kHz","4 kHz","1 kHz","250 Hz"],"default":0},
{"key":"effect_reverb_algo","name":"Reverb Algorithm","short_name":"ALGO","type":"enum","options":["Plate","Room"],"default":0},
{"key":"effect_reverb_decay","name":"Effect Reverb Decay","short_name":"DECAY","type":"float","min":0.2,"max":20,"default":2.5},
{"key":"effect_reverb_pre","name":"Effect Reverb Pre","short_name":"PRE","type":"float","min":0,"max":200,"default":0},
{"key":"effect_reverb_damp","name":"Effect Reverb Damp","short_name":"DAMP","type":"float","min":500,"max":18000,"default":8000},
{"key":"effect_reverb_diff","name":"Effect Reverb Diff","short_name":"DIFF","type":"float","min":0,"max":100,"default":70},
{"key":"effect_reverb_mod","name":"Effect Reverb Mod","short_name":"MOD","type":"float","min":0,"max":100,"default":10},
{"key":"effect_reverb_width","name":"Effect Reverb Width","short_name":"WDTH","type":"float","min":0,"max":100,"default":100},
{"key":"effect_reverb_mix","name":"Effect Reverb Mix","short_name":"MIX","type":"float","min":0,"max":100,"default":0},
{"key":"effect_order","name":"Effect Order","short_name":"ORDER","type":"float","min":0,"max":719,"default":0},
{"key":"effect_tone","name":"Effect Tone","short_name":"TONE","type":"float","min":-1,"max":1,"step":0.01,"default":0},
{"key":"effect_drive","name":"Effect Drive","short_name":"DRIVE","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"effect_bits","name":"Bit Reduction","short_name":"BITS","type":"float","min":0,"max":1,"step":0.01,"default":0},
{"key":"effect_rate","name":"Rate Reduction","short_name":"RATE","type":"int","min":1,"max":16,"default":1},
{"key":"effect_delay","name":"Delay Time","short_name":"DELAY","type":"float","min":1,"max":750,"step":1,"default":250,"unit":"ms"},
{"key":"effect_feedback","name":"Delay Feedback","short_name":"FDBK","type":"float","min":0,"max":90,"step":1,"default":35,"unit":"%"},
{"key":"effect_width","name":"Delay Width","short_name":"WIDTH","type":"float","min":0,"max":100,"step":1,"default":100,"unit":"%"},
{"key":"effect_mix","name":"Delay Mix","short_name":"DLY MIX","type":"float","min":0,"max":100,"step":1,"default":0,"unit":"%"},
{"key":"effect_cross_pan","name":"Stereo Cross Pan","short_name":"X-PAN","type":"float","min":-100,"max":100,"step":1,"default":-100,"unit":"%"},
{"key":"effect_rotary_rate","name":"Rotary Rate","short_name":"ROT RATE","type":"float","min":0,"max":8,"step":0.1,"default":0.8,"unit":"Hz"},
{"key":"effect_rotary_depth","name":"Rotary Depth","short_name":"ROT DPTH","type":"float","min":0,"max":100,"step":1,"default":70,"unit":"%"},
{"key":"effect_rotary_mix","name":"Rotary Mix","short_name":"ROT MIX","type":"float","min":0,"max":100,"step":1,"default":0,"unit":"%"},
{"key":"effect_rotary_ramp","name":"Rotary Ramp","short_name":"ROT RAMP","type":"float","min":50,"max":8000,"step":10,"default":350,"unit":"ms"},
{"key":"effect_rotary_balance","name":"Rotor Balance","short_name":"ROT BAL","type":"float","min":-100,"max":100,"step":1,"default":0,"unit":"%"},
{"key":"effect_rotary_crossover","name":"Rotary Crossover","short_name":"ROT XOVR","type":"float","min":250,"max":2000,"step":10,"default":800,"unit":"Hz"},
{"key":"effect_rotary_spread","name":"Rotary Spread","short_name":"ROT SPRD","type":"float","min":0,"max":100,"step":1,"default":100,"unit":"%"},
{"key":"effect_tape_format","name":"Tape Format","short_name":"FMT","type":"enum","options":["2\"","1\"","1/2\"","1/4\"","1/8\""],"default":0},
{"key":"effect_tape_drive","name":"Tape Record Level","short_name":"REC","type":"float","min":0,"max":100,"step":1,"default":10,"unit":"%"},
{"key":"effect_tape_wow_rate","name":"Wow Rate","short_name":"W.RT","type":"float","min":0.05,"max":3,"step":0.01,"default":0.18,"unit":"Hz"},
{"key":"effect_tape_wow_depth","name":"Wow Depth","short_name":"WOW","type":"float","min":0,"max":100,"step":1,"default":4,"unit":"%"},
{"key":"effect_tape_flutter_rate","name":"Flutter Rate","short_name":"F.RT","type":"float","min":3,"max":18,"step":0.1,"default":7,"unit":"Hz"},
{"key":"effect_tape_flutter_depth","name":"Flutter Depth","short_name":"FLUT","type":"float","min":0,"max":100,"step":1,"default":3,"unit":"%"},
{"key":"effect_tape_hiss","name":"Tape Hiss","short_name":"HISS","type":"float","min":-84,"max":-54,"step":1,"default":-72,"unit":"dBFS"},
{"key":"effect_tape_mix","name":"Tape Mix","short_name":"MIX","type":"float","min":0,"max":100,"step":1,"default":0,"unit":"%"},
{"key":"effect_tape_age","name":"Tape Age","short_name":"AGE","type":"float","min":0,"max":100,"step":1,"default":0,"unit":"%"},
{"key":"effect_tape_crinkle","name":"Tape Crinkle","short_name":"CRNK","type":"float","min":0,"max":100,"step":1,"default":0,"unit":"%"},
{"key":"effect_tape_mechanics","name":"Tape Mechanics","short_name":"MECH","type":"float","min":0,"max":100,"step":1,"default":5,"unit":"%"},
{"key":"effect_tape_inertia","name":"Tape Transport Inertia","short_name":"INRT","type":"float","min":0,"max":100,"step":1,"default":0,"unit":"%"},
{"key":"pad_mode","name":"Pad Mode","short_name":"PADS","type":"enum","options":["Keys","Slices","Cues","Rolls"],"default":0},
{"key":"lane_variation","name":"Lane Variation","short_name":"VARIATION","type":"enum","options":["Manual","Cycle","Random","No Repeat","Velocity"],"default":0},
{"key":"preview_level","name":"Browser Preview","short_name":"PREVIEW","type":"float","min":0,"max":1,"step":0.01,"default":0.7},
{"key":"pattern_fade_lookahead","name":"Fade Lookahead","short_name":"LOOK","type":"enum","options":["Off","12ms"],"default":1},
{"key":"pattern_fade_ms","name":"Pattern Fade Time","type":"float","min":0,"max":30000,"default":0},
{"key":"pattern_fade_mode","name":"Pattern Timing Mode","short_name":"MODE","type":"enum","options":["Fixed","Random"],"default":0},
{"key":"pattern_fade_low_ms","name":"Minimum Pattern Fade","short_name":"LOW","type":"float","min":0,"max":30000,"default":2000,"unit":"ms"},
{"key":"pattern_fade_high_ms","name":"Maximum Pattern Fade","short_name":"HIGH","type":"float","min":0,"max":30000,"default":12000,"unit":"ms"},
{"key":"pattern_fade_duration","name":"Chosen Pattern Fade","short_name":"NOW","type":"float","min":0,"max":30000,"access":"read","unit":"ms"},
{"key":"pattern_fade_curve","name":"Pattern Fade Curve","type":"enum","options":["Linear","Ease In","Ease Out","Smooth","Equal Power"],"default":0},
{"key":"pattern_fade_position","name":"Pattern Fade Position","type":"float","min":0,"max":100,"default":0},
{"key":"pattern_fade_hold","name":"Hold Pattern Fade","type":"int","min":0,"max":1,"default":0},
{"key":"pattern_fade_finish","name":"Finish Pattern Fade","short_name":"DONE","type":"int","min":0,"max":1,"access":"write"},
{"key":"clip_rate","name":"Performance Rate","short_name":"LOOP RATE","type":"float","min":0.25,"max":4,"step":0.01,"default":1},
{"key":"clip_record_mode","name":"Performance Record","short_name":"REC MODE","type":"enum","options":["Replace","Overdub"],"default":0},
{"key":"clip_timing","name":"Clip Timing","short_name":"TIMING","type":"enum","options":["Free","Beat Sync"],"default":0},
{"key":"launch_quantize","name":"Launch Quantize","short_name":"LAUNCH","type":"enum","options":["Off","Beat","Bar"],"default":0},
{"key":"clip_record","name":"Record Performance","type":"int","min":0,"max":1,"access":"write"},
{"key":"clip_clear","name":"Clear Performance","type":"int","min":0,"max":1,"access":"write"},
{"key":"clip_clear_recording","name":"Clear Recording","short_name":"CLR REC","type":"int","min":0,"max":1,"access":"write"},
{"key":"clip_take_undo","name":"Undo Last Overdub Take","type":"int","min":0,"max":1,"access":"write"},
{"key":"chain_clip_copy","name":"Copy Chain Clip","type":"int","min":0,"max":1,"access":"write"},
{"key":"chain_clip_paste","name":"Duplicate Clip into Chain","type":"int","min":0,"max":1,"access":"write"},
{"key":"clip_clipboard_copy","name":"Copy Clip to Clipboard","type":"int","min":0,"max":63,"access":"write"},
{"key":"clip_clipboard_paste","name":"Paste Clip from Clipboard","type":"int","min":0,"max":63,"access":"write"},
{"key":"clip_clipboard_state","name":"Clip Clipboard Source","type":"int","min":-1,"max":63,"access":"read"},
{"key":"clip_reset","name":"Reset Clip","type":"int","min":0,"max":63,"access":"write"},
{"key":"clip_automation","name":"Record Gesture Point","type":"string","access":"write"},
{"key":"clip_state","name":"Performance Loop State","type":"string","access":"read","live":true},
{"key":"clip_take_state","name":"Performance Take State","type":"string","access":"read","live":true},
{"key":"clip_capacity_state","name":"Clip Capture Capacity","type":"string","access":"read","live":true},
{"key":"clip_playing","name":"Performance Playback","type":"int","min":0,"max":1,"access":"write"},
{"key":"tempo_bpm","name":"Tempo","short_name":"BPM","type":"float","min":1,"max":999,"step":1,"default":120,"unit":"BPM"},
{"key":"tempo_swing","name":"Tempo Swing","short_name":"SWING","type":"float","min":50,"max":75,"step":1,"default":50,"unit":"%"},
{"key":"chain_bank","name":"Saved Chain","short_name":"BANK","type":"int","min":1,"max":16,"default":1},
{"key":"chain_end","name":"Chain End","short_name":"END","type":"enum","options":["Loop","Stay","Stop"],"default":0},
{"key":"chain_advance","name":"Next Chain Entry","short_name":"NEXT","type":"int","min":0,"max":1,"access":"write"},
{"key":"chain_fade_mode","name":"Chain Fade Source","short_name":"MODE","type":"enum","options":["Global", "Fixed", "Random"],"default":0},
{"key":"chain_fade_ms","name":"Chain Fade Time","type":"float","min":0,"max":30000,"default":0,"unit":"ms"},
{"key":"chain_fade_low_ms","name":"Chain Fade Low","type":"float","min":0,"max":30000,"default":2000,"unit":"ms"},
{"key":"chain_fade_high_ms","name":"Chain Fade High","type":"float","min":0,"max":30000,"default":12000,"unit":"ms"},
{"key":"chain_fade_curve","name":"Chain Fade Curve","type":"enum","options":["Linear","Ease In","Ease Out","Smooth","Equal Power"],"default":0},
{"key":"entry_fade_mode","name":"Entry Fade Source","short_name":"MODE","type":"enum","options":["Default", "Cut", "Fixed", "Random"],"default":0},
{"key":"entry_fade_ms","name":"Entry Fade Time","type":"float","min":0,"max":30000,"default":0,"unit":"ms"},
{"key":"entry_fade_low_ms","name":"Entry Fade Low","type":"float","min":0,"max":30000,"default":2000,"unit":"ms"},
{"key":"entry_fade_high_ms","name":"Entry Fade High","type":"float","min":0,"max":30000,"default":12000,"unit":"ms"},
{"key":"entry_fade_curve","name":"Entry Fade Curve","type":"enum","options":["Linear","Ease In","Ease Out","Smooth","Equal Power"],"default":0},
{"key":"chain_fades_state","name":"Chain Fade Editor","type":"string","access":"read","live":true},
{"key":"chain_enabled","name":"Clip Chain","short_name":"CHAIN","type":"enum","options":["Off","On"],"default":0},
{"key":"chain_slot","name":"Chain Slot","short_name":"SLOT","type":"int","min":1,"max":64,"default":1},
{"key":"chain_clip","name":"Chain Clip","short_name":"CLIP","type":"int","min":1,"max":64,"default":1},
{"key":"chain_repeats","name":"Chain Repeats","short_name":"REPT","type":"int","min":0,"max":16,"default":1},
{"key":"chain_clear","name":"Clear Chain Slot","type":"int","min":0,"max":1,"access":"write"},
{"key":"chain_insert","name":"Insert Chain Entry","type":"string","access":"write"},
{"key":"chain_delete","name":"Delete Chain Entry","type":"int","min":0,"max":63,"access":"write"},
{"key":"chain_move","name":"Move Chain Entry","type":"string","access":"write"},
{"key":"chain_state","name":"Clip Chain State","type":"string","access":"read","live":true},
{"key":"chain_entries","name":"Clip Chain Entries","type":"string","access":"read","live":true},
{"key":"chain_launch","name":"Launch Selected Chain Entry","type":"int","min":0,"max":1,"access":"write"},
{"key":"chain_launch_cancel","name":"Cancel Queued Chain","type":"int","min":0,"max":1,"access":"write"},
{"key":"chain_copy","name":"Copy Chain","type":"int","min":0,"max":1,"access":"write"},
{"key":"chain_paste","name":"Paste Chain","type":"int","min":0,"max":1,"access":"write"},
{"key":"entry_copy","name":"Copy Entry","type":"int","min":0,"max":1,"access":"write"},
{"key":"entry_paste","name":"Paste Entry","type":"int","min":0,"max":1,"access":"write"},
{"key":"pattern_fade_return","name":"Return to Fade Source","type":"int","min":0,"max":1,"access":"write"},
{"key":"undo_available","name":"Undo Available","type":"int","min":0,"max":1,"access":"read","live":true},
{"key":"clip_bank_state","name":"Clip Bank State","type":"string","access":"read","live":true},
{"key":"sample_load_state","name":"Sample Load State","type":"string","access":"read","live":true},
{"key":"region_state","name":"Transient Regions","type":"string","access":"read","live":true},
{"key":"lfo_scope_select","name":"LFO Scope Selection","type":"int","min":1,"max":8,"access":"write"},
{"key":"lfo_scope_enable","name":"LFO Scope Capture","type":"int","min":0,"max":1,"access":"write"},
{"key":"lfo_scope_state","name":"LFO Scope","type":"string","access":"read","live":true},
{"key":"slice_source_state","name":"Active Slice Map","type":"string","access":"read","live":true},
{"key":"cue_state","name":"Clip Cues","type":"string","access":"read","live":true},
{"key":"preview_route","name":"Preview Route","type":"enum","options":["Part","Direct"],"default":0},
{"key":"panic","name":"Panic","type":"int","min":0,"max":1,"access":"write"},
{"key":"save_status","name":"Save Status","type":"int","access":"read","live":true},
{"key":"mix_status","name":"Part Activity","type":"string","access":"read","live":true},
{"key":"preview_file","name":"Preview Sample","type":"string","access":"write"},
{"key":"preview_stop","name":"Stop Preview","type":"int","min":0,"max":1,"access":"write"},
{"key":"cue_store","name":"Store Cue","type":"string","access":"write"},
{"key":"cue_trigger","name":"Trigger Cue","type":"int","min":0,"max":7,"access":"write"},
{"key":"cue_clear","name":"Clear Cue","type":"int","min":0,"max":7,"access":"write"},
{"key":"clip_prepare_state","name":"Clip Prepare State","type":"string","access":"read","live":true},
{"key":"lane_source","name":"Lane Source","type":"string","access":"read","live":true},
{"key":"lane_source_state","name":"Lane Source State","type":"string","access":"read","live":true},
{"key":"lane_source_path","name":"Lane Source Path","type":"string","access":"read","live":true},
{"key":"layers_fx_x","name":"FX X","short_name":"FX X","type":"float","min":0,"max":1,"default":0},
{"key":"layers_fx_y","name":"FX Y","short_name":"FX Y","type":"float","min":0,"max":1,"default":0},
{"key":"layers_glide","name":"XY Glide","short_name":"GLID","type":"float","min":5,"max":1500,"default":120},
{"key":"layers_depth","name":"FX Depth","short_name":"MIX","type":"float","min":0,"max":1,"default":1},
{"key":"layers_z_mode","name":"FX Pressure","short_name":"Z","type":"enum","min":0,"max":1,"default":0,"options":["Depth","Character"]},
{"key":"layers_z","name":"FX Pressure Value","short_name":"Z VAL","type":"float","min":0,"max":1,"default":1},
{"key":"layers_return","name":"After Release","short_name":"RLS","type":"enum","min":0,"max":1,"default":0,"options":["Stay","Dry"]},
{"key":"layers_corner","name":"Edit Corner","short_name":"CORN","type":"enum","min":0,"max":3,"default":0,"options":["1 TL","2 TR","3 BL","4 BR"]},
{"key":"layers_fx0","name":"FX Algorithm","short_name":"FX","type":"enum","min":0,"max":16,"default":0,"options":["Dry","Filter","Blur","Delay","Delay Field","Spectral Spray","Fracture","Shred","Buffer","Reverb","Tape","Pitch / Detune","Rotary","Rerun","Shutter","Tumble","Spool"]},
{"key":"layers_fx1","name":"FX Control 1","short_name":"P1","type":"float","min":0,"max":1,"default":0},
{"key":"layers_fx2","name":"FX Control 2","short_name":"P2","type":"float","min":0,"max":1,"default":0},
{"key":"layers_fx3","name":"FX Control 3","short_name":"P3","type":"float","min":0,"max":1,"default":0},
{"key":"layers_fx4","name":"FX Control 4","short_name":"P4","type":"float","min":0,"max":1,"default":0},
{"key":"layers_fx5","name":"Z Destination","short_name":"Z TO","type":"enum","min":0,"max":9,"default":0,"options":["Off","P1","P2","P3","P4","P5","P6","P7","P8","Macro"]},
{"key":"layers_fx6","name":"Z Amount","short_name":"Z AMT","type":"float","min":-1,"max":1,"default":0},
{"key":"layers_fx7","name":"FX Output Trim","short_name":"LVL","type":"float","min":0,"max":2,"default":1},
{"key":"layers_fx8","name":"FX Detail 1","short_name":"D1","type":"float","min":0,"max":1,"default":0},
{"key":"layers_fx9","name":"FX Detail 2","short_name":"D2","type":"float","min":0,"max":1,"default":0},
{"key":"layers_fx10","name":"FX Detail 3","short_name":"D3","type":"float","min":0,"max":1,"default":0},
{"key":"layers_fx11","name":"FX Detail 4","short_name":"D4","type":"float","min":0,"max":1,"default":0},
{"key":"layers_view","name":"Layers Display","type":"string","access":"read"},
{"key":"layers_cursor_state","name":"Layers Cursor","type":"string","access":"read"},
{"key":"captures_directory","name":"Recordings Directory","type":"string","access":"read"},
{"key":"last_error","name":"Last Error","type":"string","access":"read","live":true},
{"key":"recording","name":"Recording","type":"int","min":0,"max":1,"access":"read","live":true},
{"key":"ui_state","name":"UI State","type":"string","access":"read","live":true},
{"key":"performance_state","name":"Realtime Performance","type":"string","access":"read","live":true},
{"key":"render_timing_state","name":"Render CPU and Wait Report","type":"string","access":"read","live":true},
{"key":"callback_performance_state","name":"Callback Work Report","type":"string","access":"read","live":true},
{"key":"effect_order_state","name":"Effects Routing State","type":"string","access":"read","live":true},
{"key":"background_state","name":"Background Save State","type":"string","access":"read","live":true},
{"key":"limiter_state","name":"Output Limiter","type":"string","access":"read","live":true},
{"key":"memory_state","name":"Sampler Memory","type":"string","access":"read"},
{"key":"cutups_state","name":"Cutups Readers","type":"string","access":"read","live":true},
{"key":"playheads","name":"Voice Playheads","type":"string","access":"read","live":true},
{"key":"prism_mode","name":"Prism Mode","short_name":"MODE","type":"enum","default":0,"options":["Scan","Freeze","Amplitude Hold","Frequency Hold","Accumulate"]},
{"key":"prism_blur","name":"Spectral Blur","short_name":"BLUR","type":"float","default":80,"min":0,"max":2000,"step":10},
{"key":"prism_decay","name":"Accumulation Decay","short_name":"DCAY","type":"float","default":2000,"min":50,"max":20000,"step":100},
{"key":"prism_pitch","name":"Prism Transpose","short_name":"PIT","type":"float","default":0,"min":-24,"max":24,"step":1},
{"key":"prism_tilt","name":"Spectral Tilt","short_name":"TILT","type":"float","default":0,"min":-100,"max":100,"step":2},
{"key":"prism_smear","name":"Frequency Smear","short_name":"SMER","type":"float","default":0,"min":0,"max":100,"step":2},
{"key":"pulsar_emit_mod_rate","name":"Pulsar Emit Mod Rate","short_name":"ERAT","type":"float","min":0.01,"max":20,"default":0.13,"unit":"Hz"},
{"key":"pulsar_emit_mod_depth","name":"Pulsar Emit Mod Depth","short_name":"EDEP","type":"float","min":0,"max":24,"default":0,"unit":"st"},
{"key":"pulsar_form_mod_rate","name":"Pulsar Form Mod Rate","short_name":"FRAT","type":"float","min":0.01,"max":20,"default":1.7,"unit":"Hz"},
{"key":"pulsar_form_mod_depth","name":"Pulsar Form Mod Depth","short_name":"FDEP","type":"float","min":0,"max":24,"default":0,"unit":"st"},
{"key":"pulsar_spray","name":"Pulsar Spray","short_name":"SPRY","type":"float","min":0,"max":100,"default":0,"unit":"%"},
{"key":"pulsar_form_variation","name":"Pulsar Form Variation","short_name":"FVAR","type":"float","min":0,"max":24,"default":0,"unit":"st"},
{"key":"pulsar_reverse","name":"Pulsar Reverse","short_name":"REV%","type":"float","min":0,"max":100,"default":0,"unit":"%"},
{"key":"pulsar_keytrack","name":"Pulsar Keytrack","short_name":"KEYT","type":"float","min":0,"max":100,"default":0,"unit":"%"},
{"key":"pulsar_rate","name":"Pulsar Rate","short_name":"RATE","type":"float","min":0.1,"max":2000,"default":261.625565,"unit":"Hz"},
{"key":"pulsar_form","name":"Pulsar Form","short_name":"FORM","type":"float","min":1,"max":2000,"default":500,"unit":"Hz"},
{"key":"pulsar_size","name":"Pulsar Size","short_name":"SIZE","type":"float","min":0.5,"max":1000,"default":4,"unit":"ms"},
{"key":"pulsar_window","name":"Pulsar Win","short_name":"WIN","type":"enum","default":0,"options":["Hann","Bell","Tapered","Percussive","Reverse"]},
{"key":"pulsar_skew","name":"Pulsar Skew","short_name":"SKEW","type":"float","min":0,"max":100,"default":50,"unit":"%"},
{"key":"pulsar_omit","name":"Pulsar Omit","short_name":"OMIT","type":"float","min":0,"max":100,"default":0,"unit":"%"},
{"key":"pulsar_burst","name":"Pulsar Brst","short_name":"BRST","type":"enum","default":0,"options":["Continuous","2:1","3:1","4:1","1:1","2:2","3:3","4:4","8:8"]},
{"key":"pulsar_jitter","name":"Pulsar Jitt","short_name":"JITT","type":"float","min":0,"max":100,"default":0,"unit":"%"},
{"key":"pulsar_source_hold","name":"Pulsar Source Hold","short_name":"SOURCE HOLD","type":"enum","default":0,"options":["Off","On"]},
{"key":"pulsar_hold_position","name":"Pulsar Held Position","short_name":"HELD POSITION","type":"float","min":0,"max":1,"default":0.5},
{"key":"pulsar_state","name":"Pulsar readers","type":"string","access":"read","live":true},
{"key":"stochastic_size","name":"Stochastic Size","short_name":"SIZE","type":"int","min":1,"max":64,"step":1,"default":2,"unit":"cycles"},
{"key":"stochastic_amplitude","name":"Stochastic Amplitude mutation","short_name":"AMUT","type":"float","min":0,"max":100,"step":2,"default":65,"unit":"%"},
{"key":"stochastic_timing","name":"Stochastic Timing mutation","short_name":"TMUT","type":"float","min":0,"max":100,"step":2,"default":70,"unit":"%"},
{"key":"stochastic_evolution","name":"Stochastic Evolution rate","short_name":"EVOL","type":"float","min":0,"max":1024,"step":0.25,"default":100,"unit":"Hz"},
{"key":"stochastic_memory","name":"Stochastic Walk memory","short_name":"MEM","type":"float","min":0,"max":100,"step":2,"default":80,"unit":"%"},
{"key":"stochastic_pull","name":"Stochastic Source attraction","short_name":"PULL","type":"float","min":0,"max":100,"step":2,"default":10,"unit":"%"},
{"key":"stochastic_law","name":"Stochastic Walk law","short_name":"LAW","type":"enum","options":["Smooth","Uniform","Wide","Listen"],"default":2},
{"key":"stochastic_capture","name":"Stochastic Listener Capture","short_name":"CAPT","type":"float","min":0,"max":100,"step":2,"default":65,"unit":"%"},
{"key":"stochastic_source_hold","name":"Stochastic Source Hold","type":"enum","options":["Off","On"],"default":0},
{"key":"stochastic_hold_position","name":"Stochastic Held Source Position","type":"float","min":0,"max":1,"default":0.5},
{"key":"stochastic_drift","name":"Stochastic Period drift","short_name":"DRFT","type":"float","min":0,"max":100,"step":2,"default":0,"unit":"%"},
{"key":"formant_pitch","name":"Formant Transpose","short_name":"PIT","type":"float","min":-24,"max":24,"step":1,"default":0,"unit":"st"},
{"key":"formant_shift","name":"Formant Shift","short_name":"FORM","type":"float","min":-24,"max":24,"step":1,"default":0,"unit":"st"},
{"key":"formant_smoothing","name":"Formant Smoothing","short_name":"SMTH","type":"float","min":5,"max":200,"step":5,"default":30,"unit":"ms"},
{"key":"formant_tune","name":"Formant Pitch Lock","short_name":"TUNE","type":"float","min":0,"max":100,"step":2,"default":0,"unit":"%"},
{"key":"formant_freeze","name":"Formant Freeze","short_name":"FRZE","type":"enum","options":["Off","On"],"default":0},
{"key":"formant_keytrack","name":"Formant Key Tracking","short_name":"KEYT","type":"float","min":-100,"max":100,"step":2,"default":0,"unit":"%"},
{"key":"formant_rough","name":"Formant Roughness","short_name":"ROUG","type":"float","min":0,"max":100,"step":2,"default":0,"unit":"%"},
{"key":"formant_sub","name":"Formant Subharmonic","short_name":"SUB","type":"float","min":0,"max":100,"step":2,"default":0,"unit":"%"},
{"key":"formant_freeze_position","name":"Formant Frozen Source Position","type":"float","min":0,"max":1,"default":0.5},
{"key":"morph_mode","name":"Morph Mode","short_name":"MODE","type":"enum","options":["Morph","Imprint"],"default":0},
{"key":"morph_amplitude","name":"Amplitude Morph","short_name":"AMP","type":"float","default":50,"min":0,"max":100,"step":2},
{"key":"morph_frequency","name":"Frequency Morph","short_name":"FREQ","type":"float","default":50,"min":0,"max":100,"step":2},
{"key":"morph_offset","name":"Partner Time Offset","short_name":"OFST","type":"float","default":0,"min":-100,"max":100,"step":2},
{"key":"morph_blur","name":"Morph Smoothing","short_name":"BLUR","type":"float","default":40,"min":0,"max":2000,"step":10},
{"key":"morph_pitch","name":"Morph Transpose","short_name":"PIT","type":"float","default":0,"min":-24,"max":24,"step":1},
{"key":"texture_mode","name":"Texture Mode","short_name":"MODE","type":"enum","default":0,"options":["Spray","Grouped","Motif","Ornament"]},
{"key":"texture_rate","name":"Texture Event Rate","short_name":"RATE","type":"float","default":4,"min":0.25,"max":24,"step":0.25},
{"key":"texture_length","name":"Texture Event Length","short_name":"LEN","type":"float","default":250,"min":20,"max":2000,"step":10},
{"key":"texture_scatter","name":"Texture Timing Scatter","short_name":"SCAT","type":"float","default":20,"min":0,"max":100,"step":2},
{"key":"texture_range","name":"Texture Pitch Range","short_name":"RNGE","type":"int","default":7,"min":0,"max":24,"step":1},
{"key":"texture_group","name":"Texture Group Size","short_name":"GRUP","type":"int","default":4,"min":2,"max":8,"step":1},
{"key":"texture_spread","name":"Texture Stereo Spread","short_name":"SPRD","type":"float","default":50,"min":0,"max":100,"step":2},
{"key":"texture_seed","name":"Texture Seed","short_name":"SEED","type":"int","default":1,"min":1,"max":9999,"step":1},
{"key":"texture_region_mode","name":"Texture Region Source","short_name":"RSRC","type":"enum","options":["Equal","Transients","File","Edited","Auto"],"default":1},
{"key":"texture_regions","name":"Texture Regions","short_name":"REGN","type":"int","min":1,"max":64,"default":16},
{"key":"waveset_state","name":"Waveset Display State","type":"string","access":"read","live":true},
{"key":"waveset_analysis_state","name":"Waveset Analysis State","type":"string","access":"read","live":true},
{"key":"voice_lanes","name":"Voice Stack Positions","type":"string","access":"read","live":true},
{"key":"voice_pads","name":"Voice Source Pads","type":"string","access":"read","live":true},
{"key":"voice_notes","name":"Voice Notes","type":"string","access":"read","live":true},
{"key":"roll_pads","name":"Active Roll Pads","type":"string","access":"read","live":true},
{"key":"roll_notes","name":"Active Roll Notes","type":"string","access":"read","live":true},
{"key":"roll_state","name":"Grouped Roll State","type":"string","access":"read","live":true},
{"key":"waveforms","name":"Waveforms","type":"string","access":"read"},
{"key":"split_mode","name":"Performance Mode","type":"enum","options":["Single","Split","Shared Dual","Quad","Bank","Layers","Sequence","Material"],"default":0},
{"key":"seq_length","name":"Sequence Length","short_name":"LEN","type":"int","min":1,"max":32,"default":16},
{"key":"seq_rate","name":"Sequence Rate","short_name":"RATE","type":"enum","min":0,"max":8,"default":4,"options":["1/1","1/2","1/4","1/8","1/16","1/16T","1/32","1/32T","1/64"]},
{"key":"seq_rotation","name":"Sequence Rotation","short_name":"ROT","type":"int","min":0,"max":31,"default":0},
{"key":"seq_active","name":"Sequence Active","short_name":"ON","type":"enum","min":0,"max":1,"default":1,"options":["Off","On"]},
{"key":"seq_mute","name":"Sequence Mute","short_name":"MUTE","type":"enum","min":0,"max":1,"default":0,"options":["Off","On"]},
{"key":"seq_velocity","name":"Sequence Velocity","short_name":"VEL","type":"int","min":1,"max":127,"default":100},
{"key":"seq_gate","name":"Sequence Default Duration","short_name":"DUR","type":"float","min":0.01,"max":32,"default":0.8},
{"key":"seq_scale","name":"Sequence Scale","short_name":"ENTRY","type":"enum","min":0,"max":1,"default":0,"options":["Chromatic","Scale"]},
{"key":"seq_step","name":"Sequence Step","short_name":"STEP","type":"int","min":1,"max":32,"default":1},
{"key":"seq_child","name":"Sequence Child","short_name":"EVENT","type":"int","min":0,"max":8,"default":0},
{"key":"seq_algorithm","name":"Sequence Engine","short_name":"ALG","type":"enum","options":["Motion","Lanes","Grains","Cutups","Sample","Slices","Glitch","Weave","Wavesets","Prism","Morph","Texture","Formant","Stochastic","Pulsar","Table","SCANNED","FM","Noise","Reson","Partials","Lowform","Bore","MIDI OUT"],"default":0},
{"key":"seq_clock_out","name":"Schwung Clock Out","short_name":"CLK","type":"enum","options":["Off","On"],"default":1},
{"key":"seq_midi_channel","name":"Schwung MIDI Channel","short_name":"CHAN","type":"int","min":0,"max":16,"default":0},
{"key":"seq_slice","name":"Sequence Slice","short_name":"SLIC","type":"int","min":1,"max":128,"default":1},
{"key":"seq_pos","name":"Sequence Pos","short_name":"POS","type":"float","min":0,"max":1,"default":0},
{"key":"seq_note","name":"Sequence Note","short_name":"NOTE","type":"int","min":-48,"max":48,"default":0},
{"key":"seq_vel","name":"Sequence Vel","short_name":"VEL","type":"int","min":1,"max":127,"default":100},
{"key":"seq_trig_gate","name":"Sequence Trig Duration","short_name":"DUR","type":"float","min":0.01,"max":32,"default":0.8},
{"key":"seq_micro","name":"Sequence Micro","short_name":"MICRO","type":"float","min":-0.5,"max":0.5,"default":0},
{"key":"seq_prob","name":"Sequence Prob","short_name":"PROB","type":"float","min":0,"max":1,"default":1},
{"key":"seq_cycle_hit","name":"Sequence Cycle Hit","short_name":"HIT","type":"int","min":1,"max":8,"default":1},
{"key":"seq_cycle_every","name":"Sequence Cycle Every","short_name":"EVERY","type":"int","min":1,"max":8,"default":1},
{"key":"seq_type","name":"Sequencer Type","short_name":"TYPE","type":"enum","min":0,"max":2,"default":0,"options":["Normal","Euclidean","Onset"]},
{"key":"seq_to_normal","name":"Convert to Normal","short_name":"PRINT","type":"int","min":0,"max":1,"default":0},
{"key":"seq_regenerate","name":"Regenerate Rhythm","short_name":"REGEN","type":"int","min":0,"max":1,"default":0},
{"key":"seq_recipe_hits","name":"Sequence Hits","short_name":"HITS","type":"int","min":0,"max":32,"default":8},
{"key":"seq_recipe_map","name":"Sequence Map","short_name":"MAP","type":"enum","min":0,"max":5,"default":0,"options":["Keep","Auto","Transients","File","Edited","Equal"]},
{"key":"seq_recipe_order","name":"Sequence Order","short_name":"ORDER","type":"enum","min":0,"max":6,"default":0,"options":["Forward","Reverse","Palindrome","Random","Walk","Cycle","Spread"]},
{"key":"seq_recipe_repeat","name":"Sequence Repeat","short_name":"REPT","type":"int","min":1,"max":16,"default":1},
{"key":"seq_recipe_write","name":"Generated Value Locks","short_name":"LOCKS","type":"enum","min":0,"max":1,"default":0,"options":["Keep","Replace"]},
{"key":"seq_recipe_amount","name":"Sequence Amount","short_name":"AMT","type":"float","min":0,"max":1,"default":1},
{"key":"seq_recipe_seed","name":"Sequence Seed","short_name":"VAR","type":"int","min":0,"max":65535,"default":1},
{"key":"seq_recipe_regions","name":"Sequence Regions","short_name":"COUNT","type":"int","min":1,"max":64,"default":16},
{"key":"seq_recipe_preroll","name":"Sequence Preroll","short_name":"PRER","type":"int","min":-1,"max":30,"default":-1},
{"key":"seq_recipe_from","name":"Sequence From","short_name":"FROM","type":"float","min":0,"max":1,"default":0},
{"key":"seq_recipe_to","name":"Sequence To","short_name":"TO","type":"float","min":0,"max":1,"default":1},
{"key":"seq_recipe_pitch","name":"Sequence Pitch","short_name":"PITCH","type":"enum","min":0,"max":5,"default":0,"options":["Keep","Up","Down","Palindrome","Random","Walk"]},
{"key":"seq_recipe_span","name":"Sequence Span","short_name":"SPAN","type":"int","min":0,"max":24,"default":12},
{"key":"seq_recipe_accents","name":"Sequence Accents","short_name":"ACCNT","type":"int","min":0,"max":32,"default":0},
{"key":"seq_recipe_depth","name":"Sequence Depth","short_name":"DEPTH","type":"float","min":0,"max":1,"default":0.5},
{"key":"seq_recipe_duration","name":"Sequence Duration","short_name":"DUR","type":"enum","min":0,"max":3,"default":0,"options":["Keep","Short","Gap","Random"]},
{"key":"seq_recipe_min","name":"Sequence Min","short_name":"MIN","type":"float","min":0.01,"max":30000,"default":50},
{"key":"seq_recipe_max","name":"Sequence Max","short_name":"MAX","type":"float","min":0.01,"max":30000,"default":1000},
{"key":"seq_recipe_human","name":"Sequence Human","short_name":"HUMAN","type":"float","min":0,"max":0.25,"default":0},
{"key":"seq_recipe_probability","name":"Sequence Probability","short_name":"PROB","type":"float","min":-1,"max":1,"default":-1},
{"key":"seq_recipe_shift","name":"Euclidean Hit Shift","short_name":"SHIFT","type":"int","min":0,"max":31,"default":0},
{"key":"seq_path","name":"Sequence Grid Path","short_name":"PATH","type":"enum","min":0,"max":2,"default":0,"options":["Horizontal","Vertical","Diagonal"]},
{"key":"seq_direction","name":"Sequence Direction","short_name":"DIR","type":"int","min":0,"max":4,"default":0},
{"key":"mix_mute","name":"Mixer Mute","short_name":"MUTE","type":"enum","min":0,"max":1,"default":0,"options":["Off","On"]},
{"key":"mixer_state","name":"Output Mixer State","type":"string","access":"read","live":true},
{"key":"seq_burst","name":"Sequence Burst","short_name":"BURST","type":"int","min":1,"max":8,"default":1},
{"key":"seq_when","name":"Sequence When","short_name":"WHEN","type":"float","min":0,"max":0.999,"default":0},
{"key":"seq_clip_beats","name":"Sequence Clip Beats","short_name":"CLIP","type":"int","min":1,"max":64,"default":4},
{"key":"seq_duration_mode","name":"Sequence Duration Unit","short_name":"UNIT","type":"enum","min":0,"max":1,"default":1,"options":["Step","Time"]},
{"key":"seq_time_ms","name":"Sequence Default Time","short_name":"DUR","type":"float","min":10,"max":30000,"default":1000},
{"key":"seq_trig_time_ms","name":"Sequence Trig Time","short_name":"DUR","type":"float","min":10,"max":30000,"default":1000},
{"key":"seq_pan_1","name":"Output 1 Pan","short_name":"PAN1","type":"float","min":-1,"max":1,"default":0},
{"key":"seq_pan_2","name":"Output 2 Pan","short_name":"PAN2","type":"float","min":-1,"max":1,"default":0},
{"key":"seq_pan_3","name":"Output 3 Pan","short_name":"PAN3","type":"float","min":-1,"max":1,"default":0},
{"key":"seq_pan_4","name":"Output 4 Pan","short_name":"PAN4","type":"float","min":-1,"max":1,"default":0},
{"key":"seq_eq_low","name":"Output Strip Low EQ","short_name":"LOW","type":"float","min":-12,"max":12,"default":0},
{"key":"seq_eq_mid","name":"Output Strip Mid EQ","short_name":"MID","type":"float","min":-12,"max":12,"default":0},
{"key":"seq_eq_high","name":"Output Strip High EQ","short_name":"HIGH","type":"float","min":-12,"max":12,"default":0},
{"key":"seq_eq_freq","name":"Output Strip Mid Frequency","short_name":"FREQ","type":"float","min":120,"max":8000,"default":900},
{"key":"seq_eq_solo","name":"Output Strip Solo","short_name":"SOLO","type":"enum","min":0,"max":1,"default":0,"options":["Off","On"]},
{"key":"seq_duck_key","name":"Priority Instrument","short_name":"KEY","type":"enum","min":0,"max":4,"default":0,"options":["Off","L1","L2","L3","L4"]},
{"key":"seq_duck_depth","name":"Priority Duck Depth","short_name":"DEPTH","type":"float","min":0,"max":24,"default":0},
{"key":"seq_duck_threshold","name":"Priority Duck Threshold","short_name":"THR","type":"float","min":-60,"max":0,"default":-24},
{"key":"seq_duck_attack","name":"Priority Duck Attack","short_name":"ATK","type":"float","min":1,"max":250,"default":12},
{"key":"seq_duck_hold","name":"Priority Duck Hold","short_name":"HOLD","type":"float","min":0,"max":1000,"default":40},
{"key":"seq_duck_release","name":"Priority Duck Release","short_name":"REL","type":"float","min":10,"max":3000,"default":220},
{"key":"seq_duck_hpf","name":"Priority Duck Detector HPF","short_name":"HPF","type":"float","min":20,"max":2000,"default":100},
{"key":"seq_duck_knee","name":"Priority Duck Knee","short_name":"KNEE","type":"float","min":0,"max":24,"default":6},
{"key":"seq_clear","name":"Sequence Clear","short_name":"CLEAR","type":"action","min":0,"max":4,"default":4},
{"key":"seq_delete","name":"Sequence Delete","short_name":"DEL","type":"action","min":0,"max":1,"default":1},
{"key":"seq_toggle","name":"Sequence Toggle","short_name":"TRIG","type":"action","min":0,"max":1,"default":1},
{"key":"seq_copy","name":"Sequence Copy","short_name":"COPY","type":"action","min":0,"max":1,"default":1},
{"key":"seq_paste","name":"Sequence Paste","short_name":"PASTE","type":"action","min":0,"max":1,"default":1},
{"key":"split_return_mode","name":"Copy Return Mode","type":"int","min":1,"max":6,"access":"read"},
{"key":"split_focus","name":"Edit Part","type":"enum","options":["A","B","C","D"],"default":0},
{"key":"split_copy","name":"Copy to Other Part","type":"trigger"},
{"key":"part_mute","name":"Part Mute","type":"enum","options":["Off","On"],"default":0},
{"key":"voice_algorithms","name":"Voice Algorithms","type":"string","access":"read","live":true},
{"key":"split_state","name":"Split State","type":"string","access":"read","live":true},
{"key":"split_blend","name":"A B Blend","type":"float","min":0,"max":1,"default":0.5},
{"key":"split_level_a","name":"A Level","type":"float","min":0,"max":2,"default":1},
{"key":"split_level_b","name":"B Level","type":"float","min":0,"max":2,"default":1},
{"key":"split_delay_a","name":"A Delay Send","type":"float","min":0,"max":1,"default":0},
{"key":"split_delay_b","name":"B Delay Send","type":"float","min":0,"max":1,"default":0},
{"key":"split_reverb_a","name":"A Reverb Send","type":"float","min":0,"max":1,"default":0},
{"key":"split_reverb_b","name":"B Reverb Send","type":"float","min":0,"max":1,"default":0},
{"key":"split_curve","name":"Blend Curve","type":"enum","options":["Linear","Equal Power"],"default":1},
{"key":"split_level_c","name":"C Level","type":"float","min":0,"max":2,"default":1},
{"key":"split_level_d","name":"D Level","type":"float","min":0,"max":2,"default":1},
{"key":"split_delay_c","name":"C Delay Send","type":"float","min":0,"max":1,"default":0},
{"key":"split_delay_d","name":"D Delay Send","type":"float","min":0,"max":1,"default":0},
{"key":"split_reverb_c","name":"C Reverb Send","type":"float","min":0,"max":1,"default":0},
{"key":"split_reverb_d","name":"D Reverb Send","type":"float","min":0,"max":1,"default":0},
{"key":"split_priority","name":"A B Priority Duck","short_name":"PRIO","type":"float","min":-24,"max":24,"default":0,"unit":"dB"},
{"key":"split_duck_threshold","name":"Priority Threshold","short_name":"THR","type":"float","min":-60,"max":0,"default":-24,"unit":"dBFS"},
{"key":"split_duck_attack","name":"Priority Attack","short_name":"ATK","type":"float","min":1,"max":250,"default":12,"unit":"ms"},
{"key":"split_duck_hold","name":"Priority Hold","short_name":"HOLD","type":"float","min":0,"max":1000,"default":40,"unit":"ms"},
{"key":"split_duck_release","name":"Priority Release","short_name":"REL","type":"float","min":10,"max":3000,"default":220,"unit":"ms"},
{"key":"split_duck_hpf","name":"Priority Detector HPF","short_name":"HPF","type":"float","min":20,"max":2000,"default":100,"unit":"Hz"},
{"key":"split_duck_knee","name":"Priority Knee","short_name":"KNEE","type":"float","min":0,"max":24,"default":6,"unit":"dB"},
{"key":"split_duck_route","name":"Priority Route","short_name":"ROUT","type":"enum","options":["Dry","Dry + Sends"],"default":1}
])json";

constexpr const char kUiHierarchy[] = R"json({
"pad_layout":"chromatic",
"levels":{
"root":{"name":"s3g Thru","knobs":["algorithm","locus","field","speed","manual_lane","lane_cycles","join","output_gain"],"params":[{"level":"record","label":"Record"},{"level":"pads","label":"Pads & Scale"},{"level":"amp_envelope","label":"Amp Envelope"},{"level":"motion","label":"Motion"},{"level":"lanes","label":"Lanes"},{"level":"grains","label":"Grains"},{"level":"long_grains","label":"Weave"},{"level":"wavesets","label":"Wavesets"},{"level":"prism","label":"Prism"},{"level":"morph","label":"Morph"},{"level":"texture","label":"Texture"},{"level":"formant","label":"Formant"},{"level":"stochastic","label":"Stochastic"},{"level":"pulsar","label":"Pulsar"},{"level":"pulsar_mod","label":"Pulsar Mod"},{"level":"cutups","label":"Cutups"},{"level":"sample","label":"Sample"},{"level":"slices","label":"Slices"},{"level":"glitch","label":"Glitch"},{"level":"effects","label":"Effects"},{"level":"reverb","label":"Reverb"},{"level":"lane_mix","label":"Lane Mix"},{"level":"performance_loop","label":"Performance Loop"}]},
"record":{"name":"Record","knobs":["record_lane","record_source","record_gain","monitor_level","pressure_mode","output_gain","clear_lane"],"params":[{"key":"record_lane"},{"key":"record_source"},{"key":"record_gain"},{"key":"monitor_level"},{"key":"pressure_mode"},{"key":"output_gain"},{"key":"clear_lane"}]},
"pads":{"name":"Pads & Scale","knobs":["pad_mode","root_note","scale","hold_release_ms","voice_mode"],"params":[{"key":"pad_mode"},{"key":"root_note"},{"key":"scale"},{"key":"hold_release_ms"},{"key":"voice_mode"}]},
"amp_envelope":{"name":"Amp Envelope","knobs":["amp_attack","amp_decay","amp_sustain","amp_release"],"params":[{"key":"amp_attack"},{"key":"amp_decay"},{"key":"amp_sustain"},{"key":"amp_release"}]},
"motion":{"name":"Motion","knobs":["locus","field","speed","join","motion_mode","motion_sound","motion_path_rate","output_gain"],"params":[{"key":"locus"},{"key":"field"},{"key":"speed"},{"key":"join"},{"key":"motion_mode"},{"key":"motion_sound"},{"key":"motion_rate_basis"},{"key":"motion_path_rate"},{"key":"motion_step"},{"key":"motion_seed"},{"key":"motion_rate"},{"key":"packet_duty"},{"key":"motor_rate"},{"key":"motor_symmetry"},{"key":"motor_shape"},{"key":"segment_trigger"},{"key":"segment_overlap"},{"key":"segment_layers"},{"key":"segment_rate"},{"key":"segment_repeats"},{"key":"segment_step"},{"key":"segment_pitch"},{"key":"segment_level"},{"key":"segment_curve"},{"key":"output_gain"}]},
"lanes":{"name":"Lanes","knobs":["locus","field","speed","join","lanes_mode","lane_path","lane_cycles","manual_lane"],"params":[{"key":"locus"},{"key":"field"},{"key":"speed"},{"key":"join"},{"key":"lanes_mode"},{"key":"lane_path"},{"key":"lane_cycles"},{"key":"manual_lane"},{"key":"lanes_stretch"},{"key":"stretch_ratio"}]},
"grains":{"name":"Grains","knobs":["locus","field","speed","join","grain_mode","grain_size","grain_density","grain_pitch"],"params":[{"key":"locus"},{"key":"field"},{"key":"speed"},{"key":"join"},{"key":"grain_mode"},{"key":"grain_size"},{"key":"grain_density"},{"key":"grain_pitch"},{"key":"grain_window"},{"key":"grain_spread"},{"key":"lane_path"},{"key":"lane_cycles"},{"key":"manual_lane"}]},
"long_grains":{"name":"Weave","knobs":["long_grain_mode","long_grain_length","long_grain_layers","long_grain_pitch","long_grain_shape","long_grain_edge","long_grain_spread","long_grain_reverse"],"params":[{"key":"long_grain_mode"},{"key":"long_grain_length"},{"key":"long_grain_layers"},{"key":"long_grain_pitch"},{"key":"long_grain_shape"},{"key":"long_grain_edge"},{"key":"long_grain_spread"},{"key":"long_grain_reverse"},{"key":"long_grain_spray"},{"key":"long_grain_bias"},{"key":"long_grain_duration_variation"},{"key":"long_grain_pitch_spray"},{"key":"long_grain_level_variation"},{"key":"long_grain_phase"},{"key":"long_grain_advance"},{"key":"lane_path"},{"key":"lane_cycles"},{"key":"manual_lane"}]},
"prism":{"name":"Prism","knobs":["prism_mode","prism_blur","prism_decay","prism_pitch","prism_tilt","prism_smear"],"params":[{"key":"prism_mode"},{"key":"prism_blur"},{"key":"prism_decay"},{"key":"prism_pitch"},{"key":"prism_tilt"},{"key":"prism_smear"}]},
"morph":{"name":"Morph","knobs":["morph_amplitude","morph_frequency","morph_offset","morph_blur","morph_pitch","morph_mode"],"params":[{"key":"morph_amplitude"},{"key":"morph_frequency"},{"key":"morph_offset"},{"key":"morph_blur"},{"key":"morph_pitch"},{"key":"morph_mode"}]},
"pulsar_mod":{"name":"Pulsar Mod","knobs":["pulsar_emit_mod_rate","pulsar_emit_mod_depth","pulsar_form_mod_rate","pulsar_form_mod_depth","pulsar_spray","pulsar_form_variation","pulsar_reverse","pulsar_keytrack"],"params":[{"key":"pulsar_emit_mod_rate"},{"key":"pulsar_emit_mod_depth"},{"key":"pulsar_form_mod_rate"},{"key":"pulsar_form_mod_depth"},{"key":"pulsar_spray"},{"key":"pulsar_form_variation"},{"key":"pulsar_reverse"},{"key":"pulsar_keytrack"}]},
"pulsar":{"name":"Pulsar","knobs":["pulsar_rate","pulsar_form","pulsar_size","pulsar_window","pulsar_skew","pulsar_omit","pulsar_burst","pulsar_jitter"],"params":[{"key":"pulsar_rate"},{"key":"pulsar_form"},{"key":"pulsar_size"},{"key":"pulsar_window"},{"key":"pulsar_skew"},{"key":"pulsar_omit"},{"key":"pulsar_burst"},{"key":"pulsar_jitter"}]},
"stochastic":{"name":"Stochastic","knobs":["stochastic_size","stochastic_amplitude","stochastic_timing","stochastic_evolution","stochastic_memory","stochastic_pull","stochastic_law","stochastic_drift"],"params":[{"key":"stochastic_size"},{"key":"stochastic_amplitude"},{"key":"stochastic_timing"},{"key":"stochastic_evolution"},{"key":"stochastic_memory"},{"key":"stochastic_pull"},{"key":"stochastic_law"},{"key":"stochastic_drift"}]},
"formant":{"name":"Formant","knobs":["formant_pitch","formant_shift","formant_smoothing","formant_tune","formant_freeze","formant_keytrack","formant_rough","formant_sub"],"params":[{"key":"formant_pitch"},{"key":"formant_shift"},{"key":"formant_smoothing"},{"key":"formant_tune"},{"key":"formant_freeze"},{"key":"formant_keytrack"},{"key":"formant_rough"},{"key":"formant_sub"}]},
"texture":{"name":"Texture","knobs":["texture_mode","texture_rate","texture_length","texture_scatter","texture_range","texture_group","texture_spread","texture_seed"],"params":[{"key":"texture_mode"},{"key":"texture_rate"},{"key":"texture_length"},{"key":"texture_scatter"},{"key":"texture_range"},{"key":"texture_group"},{"key":"texture_spread"},{"key":"texture_seed"}]},
"texture_source":{"name":"Texture Source","knobs":["texture_region_mode","texture_regions"],"params":[{"key":"texture_region_mode"},{"key":"texture_regions"}]},
"wavesets":{"name":"Wavesets","knobs":["waveset_group","waveset_repeats","waveset_stride","waveset_advance","waveset_direction","waveset_process","waveset_amount","waveset_detail"],"params":[{"key":"waveset_group"},{"key":"waveset_repeats"},{"key":"waveset_stride"},{"key":"waveset_advance"},{"key":"waveset_direction"},{"key":"waveset_process"},{"key":"waveset_amount"},{"key":"waveset_detail"},{"key":"lane_path"},{"key":"lane_cycles"},{"key":"manual_lane"}]},
"cutups":{"name":"Cutups","knobs":["locus","field","speed","join","cutups_mode","cut_lane_order","cut_lane_advance","manual_lane"],"params":[{"key":"locus"},{"key":"field"},{"key":"speed"},{"key":"join"},{"key":"cutups_mode"},{"key":"cut_lane_order"},{"key":"cut_lane_advance"},{"key":"manual_lane"}]},
"sample":{"name":"Sample","knobs":["sample_mode","locus","field","speed","manual_lane","lane_variation","output_gain"],"params":[{"key":"sample_mode"},{"key":"locus"},{"key":"field"},{"key":"speed"},{"key":"manual_lane"},{"key":"lane_variation"},{"key":"lanes_stretch"},{"key":"stretch_ratio"},{"key":"output_gain"}]},
"slices":{"name":"Slices","knobs":["sample_mode","slice_region_mode","slice_regions","speed","manual_lane","lane_variation","output_gain"],"params":[{"key":"sample_mode"},{"key":"slice_region_mode"},{"key":"slice_regions"},{"key":"speed"},{"key":"manual_lane"},{"key":"lane_variation"},{"key":"output_gain"}]},
"glitch":{"name":"Glitch","knobs":["glitch_mode","glitch_clock","glitch_division","glitch_slice","glitch_steps","glitch_pulses","glitch_jump","glitch_mix"],"params":[{"key":"glitch_mode"},{"key":"glitch_clock"},{"key":"glitch_division"},{"key":"glitch_rate"},{"key":"glitch_slice"},{"key":"glitch_repeats"},{"key":"glitch_chance"},{"key":"glitch_mix"},{"key":"glitch_steps"},{"key":"glitch_pulses"},{"key":"glitch_rotate"},{"key":"glitch_jump"},{"key":"glitch_pitch"},{"key":"glitch_reverse"},{"key":"glitch_decay"},{"key":"glitch_seed"}]},
"reverb":{"name":"Reverb","knobs":["effect_reverb_algo","effect_reverb_decay","effect_reverb_pre","effect_reverb_damp","effect_reverb_diff","effect_reverb_mod","effect_reverb_width","effect_reverb_mix"],"params":[{"key":"effect_reverb_algo"},{"key":"effect_reverb_decay"},{"key":"effect_reverb_pre"},{"key":"effect_reverb_damp"},{"key":"effect_reverb_diff"},{"key":"effect_reverb_mod"},{"key":"effect_reverb_width"},{"key":"effect_reverb_mix"}]},
"effects":{"name":"Effects","knobs":["effect_tone","effect_drive","effect_bits","effect_rate","effect_delay","effect_feedback","effect_width","effect_mix"],"params":[{"key":"effect_tone"},{"key":"effect_drive"},{"key":"effect_bits"},{"key":"effect_rate"},{"key":"effect_delay"},{"key":"effect_feedback"},{"key":"effect_width"},{"key":"effect_mix"},{"key":"effect_cross_pan"},{"key":"effect_rotary_rate"},{"key":"effect_rotary_depth"},{"key":"effect_rotary_mix"},{"key":"effect_rotary_ramp"},{"key":"effect_rotary_balance"},{"key":"effect_rotary_crossover"},{"key":"effect_rotary_spread"},{"key":"effect_tape_format"},{"key":"effect_tape_drive"},{"key":"effect_tape_age"},{"key":"effect_tape_crinkle"},{"key":"effect_tape_mechanics"},{"key":"effect_tape_inertia"},{"key":"effect_tape_hiss"},{"key":"effect_tape_mix"}]},
"lane_mix":{"name":"Lane Mix","knobs":["lane_1_gain","lane_2_gain","lane_3_gain","lane_4_gain","lanes_stretch","stretch_ratio","pressure_mode","output_gain"],"params":[{"key":"lane_1_gain"},{"key":"lane_2_gain"},{"key":"lane_3_gain"},{"key":"lane_4_gain"},{"key":"lanes_stretch"},{"key":"stretch_ratio"},{"key":"pressure_mode"},{"key":"output_gain"}]},
"pattern_fade":{"name":"Pattern Fade","knobs":["pattern_fade_ms","pattern_fade_curve","pattern_fade_position","pattern_fade_hold","pattern_fade_low_ms","pattern_fade_high_ms","pattern_fade_mode","pattern_fade_finish"],"params":[{"key":"pattern_fade_ms"},{"key":"pattern_fade_curve"},{"key":"pattern_fade_position"},{"key":"pattern_fade_hold"},{"key":"pattern_fade_low_ms"},{"key":"pattern_fade_high_ms"},{"key":"pattern_fade_mode"}]},
"performance_loop":{"name":"Performance Loop","knobs":["clip_rate","clip_timing","launch_quantize","tempo_bpm","clip_record_mode","tempo_swing","pattern_fade_lookahead","clip_clear_recording"],"params":[{"key":"clip_rate"},{"key":"clip_timing"},{"key":"launch_quantize"},{"key":"tempo_bpm"},{"key":"clip_record_mode"},{"key":"tempo_swing"},{"key":"pattern_fade_lookahead"},{"key":"clip_clear_recording"}]}
}
})json";

template <typename T>
T clampValue(T value, T low, T high)
{
    return std::max(low, std::min(high, value));
}

bool isTruthy(const char* value)
{
    return value && (std::strcmp(value, "1") == 0
        || std::strcmp(value, "true") == 0
        || std::strcmp(value, "On") == 0
        || std::strcmp(value, "Clear") == 0);
}

float parseFloat(const char* value, float fallback)
{
    if (!value) return fallback;
    char* end = nullptr;
    const float parsed = std::strtof(value, &end);
    return end != value && std::isfinite(parsed) ? parsed : fallback;
}

// Strict input for edits that can remove recorded automation. Keep legacy
// permissive parsers for unrelated APIs and saved formats.
float parseNumber(const char* text){
    if(!text)return NAN;
    char* end=nullptr;const float value=std::strtof(text,&end);
    if(end==text||!std::isfinite(value))return NAN;
    while(*end&&std::isspace(static_cast<unsigned char>(*end)))++end;
    return *end?NAN:value;
}

int parseInteger(const char* value, int fallback)
{
    if (!value) return fallback;
    char* end = nullptr;
    const long parsed = std::strtol(value, &end, 10);
    return end != value ? static_cast<int>(parsed) : fallback;
}

float midiUnit(int value)
{
    return static_cast<float>(clampValue(value, 0, 127)) / 127.0f;
}

float midiRange(int value, float low, float high)
{
    return low + (high - low) * midiUnit(value);
}

int midiChoice(int value, int count)
{
    if (count <= 1) return 0;
    return clampValue(static_cast<int>(std::lround(
        midiUnit(value) * static_cast<float>(count - 1))), 0, count - 1);
}

template <std::size_t Count>
int parseEnum(const char* value, const char* const (&names)[Count], int fallback)
{
    if (!value) return fallback;
    for (std::size_t index = 0u; index < Count; ++index) {
        if (std::strcmp(value, names[index]) == 0) {
            return static_cast<int>(index);
        }
    }
    return clampValue(parseInteger(value, fallback), 0, static_cast<int>(Count) - 1);
}

constexpr const char* kLockParameterKeys[kLockParameterCount] {
    "locus", "field", "speed", "manual_lane", "lane_cycles",
    "algorithm", "join", "output_gain", "motion_mode", "motion_sound",
    "motion_rate", "lanes_mode", "lane_path", "lanes_stretch",
    "stretch_ratio", "lane_1_gain", "lane_2_gain", "lane_3_gain",
    "lane_4_gain", "grain_mode", "grain_size", "grain_density",
    "grain_pitch", "grain_window", "grain_spread", "cutups_mode",
    "motion_travel", "motion_jitter", "packet_duty", "motor_rate",
    "motor_symmetry", "motor_shape", "lane_blend", "lane_path_shape",
    "lane_path_offset", "lane_path_skew", "lane_path_curve", "lane_slew",
    "grain_spray", "grain_bias", "grain_pitch_spray", "grain_reverse",
    "grain_size_variation", "grain_level_variation", "grain_timing",
    "grain_timing_scatter", "grain_envelope_skew", "grain_process",
    "grain_process_amount", "grain_regions", "grain_advance", "cut_clock",
    "cut_division", "cut_rate", "cut_time_variation", "cut_gate",
    "cut_join", "cut_regions", "cut_repeats", "cut_reverse",
    "cut_pitch_variation", "cut_level_variation", "cut_lane_order",
    "cut_poly_path", "cut_region_mode", "sample_mode",
    "slice_region_mode", "slice_regions", "motion_rate_basis",
    "motion_path_rate", "motion_step", "motion_seed",
    "segment_trigger", "segment_overlap", "segment_layers",
    "segment_rate", "segment_repeats", "segment_step",
    "segment_pitch", "segment_level", "segment_curve",
    "glitch_mode", "glitch_clock", "glitch_division", "glitch_rate",
    "glitch_slice", "glitch_repeats", "glitch_chance", "glitch_mix",
    "glitch_steps", "glitch_pulses", "glitch_rotate", "glitch_jump",
    "glitch_pitch", "glitch_reverse", "glitch_decay", "glitch_seed",
    "effect_tone", "effect_drive", "effect_bits", "effect_rate",
    "effect_delay", "effect_feedback", "effect_width", "effect_mix",
    "long_grain_mode", "long_grain_length", "long_grain_layers",
    "long_grain_pitch", "long_grain_shape", "long_grain_edge",
    "long_grain_spread", "long_grain_reverse", "long_grain_spray",
    "long_grain_bias", "long_grain_duration_variation",
    "long_grain_pitch_spray", "long_grain_level_variation",
    "long_grain_phase", "long_grain_advance", "amp_attack",
    "amp_decay", "amp_sustain", "amp_release", "effect_cross_pan",
    "effect_rotary_rate", "effect_rotary_depth", "effect_rotary_mix",
    "effect_rotary_ramp", "effect_rotary_balance",
    "effect_rotary_crossover", "effect_rotary_spread",
    "effect_tape_format", "effect_tape_drive",
    "effect_tape_wow_rate", "effect_tape_wow_depth",
    "effect_tape_flutter_rate", "effect_tape_flutter_depth",
    "effect_tape_hiss", "effect_tape_mix", "effect_tape_age",
    "effect_tape_crinkle", "effect_tape_mechanics",
    "effect_tape_inertia", "waveset_group", "waveset_repeats",
    "waveset_stride", "waveset_advance", "waveset_direction",
    "waveset_process", "waveset_amount", "waveset_detail",
    "effect_reverb_algo", "effect_reverb_decay", "effect_reverb_pre", "effect_reverb_damp", "effect_reverb_diff", "effect_reverb_mod", "effect_reverb_width", "effect_reverb_mix", "effect_order", "cut_lane_advance", "split_blend", "split_level_a", "split_level_b",
    "split_delay_a", "split_delay_b", "split_reverb_a", "split_reverb_b", "split_curve",
    "split_level_c", "split_level_d", "split_delay_c", "split_delay_d", "split_reverb_c", "split_reverb_d",
"prism_mode", "prism_blur", "prism_decay", "prism_pitch", "prism_tilt", "prism_smear", "morph_amplitude", "morph_frequency", "morph_offset", "morph_blur", "morph_pitch", "texture_mode", "texture_rate", "texture_length", "texture_scatter", "texture_range", "texture_group", "texture_spread", "texture_seed", "morph_mode", "formant_pitch", "formant_shift", "formant_smoothing", "formant_tune", "formant_freeze", "formant_keytrack", "formant_rough", "formant_sub", "formant_freeze_position", "stochastic_size", "stochastic_amplitude", "stochastic_timing", "stochastic_evolution", "stochastic_memory", "stochastic_pull", "stochastic_law", "stochastic_drift", "stochastic_source_hold", "stochastic_hold_position", "stochastic_capture", "pulsar_rate", "pulsar_form", "pulsar_size", "pulsar_window", "pulsar_skew", "pulsar_omit", "pulsar_burst", "pulsar_jitter", "pulsar_source_hold", "pulsar_hold_position", "pulsar_emit_mod_rate", "pulsar_emit_mod_depth", "pulsar_form_mod_rate", "pulsar_form_mod_depth", "pulsar_spray", "pulsar_form_variation", "pulsar_reverse", "pulsar_keytrack",
    "split_priority", "split_duck_threshold", "split_duck_attack",
    "split_duck_hold", "split_duck_release", "split_duck_hpf",
    "split_duck_knee", "split_duck_route", "texture_region_mode", "texture_regions"
};

int lockParameterIndex(const char* key)
{
    if (!key) return -1;
    for (std::size_t index = 0u; index < kLockParameterCount; ++index) {
        if (std::strcmp(key, kLockParameterKeys[index]) == 0) return static_cast<int>(index);
    }
    return -1;
}

bool validLockParameterText(const char* key,const char* text){
    if(std::isfinite(parseNumber(text)))return true;
    struct ChoiceText {const char* key;const char* const* names;std::size_t count;};
    static const ChoiceText choices[]{
        {"algorithm",kAlgorithmNames,sizeof(kAlgorithmNames)/sizeof(*kAlgorithmNames)},
        {"cut_clock",kCutClockNames,sizeof(kCutClockNames)/sizeof(*kCutClockNames)},
        {"cut_division",kCutDivisionNames,sizeof(kCutDivisionNames)/sizeof(*kCutDivisionNames)},
        {"cut_lane_advance",kCutLaneAdvanceNames,sizeof(kCutLaneAdvanceNames)/sizeof(*kCutLaneAdvanceNames)},
        {"cut_lane_order",kCutLaneOrderNames,sizeof(kCutLaneOrderNames)/sizeof(*kCutLaneOrderNames)},
        {"cut_poly_path",kCutPolyPathNames,sizeof(kCutPolyPathNames)/sizeof(*kCutPolyPathNames)},
        {"texture_region_mode",kRegionModeNames,sizeof(kRegionModeNames)/sizeof(*kRegionModeNames)},
        {"cut_region_mode",kRegionModeNames,sizeof(kRegionModeNames)/sizeof(*kRegionModeNames)},
        {"cutups_mode",kCutupsModeNames,sizeof(kCutupsModeNames)/sizeof(*kCutupsModeNames)},
        {"effect_reverb_algo",kReverbAlgorithmNames,sizeof(kReverbAlgorithmNames)/sizeof(*kReverbAlgorithmNames)},
        {"effect_tape_format",kTapeFormatNames,sizeof(kTapeFormatNames)/sizeof(*kTapeFormatNames)},
        {"formant_freeze",kOnOffNames,sizeof(kOnOffNames)/sizeof(*kOnOffNames)},
        {"glitch_clock",kCutClockNames,sizeof(kCutClockNames)/sizeof(*kCutClockNames)},
        {"glitch_division",kCutDivisionNames,sizeof(kCutDivisionNames)/sizeof(*kCutDivisionNames)},
        {"glitch_mode",kGlitchModeNames,sizeof(kGlitchModeNames)/sizeof(*kGlitchModeNames)},
        {"grain_advance",kGrainAdvanceNames,sizeof(kGrainAdvanceNames)/sizeof(*kGrainAdvanceNames)},
        {"grain_bias",kGrainBiasNames,sizeof(kGrainBiasNames)/sizeof(*kGrainBiasNames)},
        {"grain_mode",kGrainModeNames,sizeof(kGrainModeNames)/sizeof(*kGrainModeNames)},
        {"grain_process",kGrainProcessNames,sizeof(kGrainProcessNames)/sizeof(*kGrainProcessNames)},
        {"grain_timing",kGrainTimingNames,sizeof(kGrainTimingNames)/sizeof(*kGrainTimingNames)},
        {"grain_window",kGrainWindowNames,sizeof(kGrainWindowNames)/sizeof(*kGrainWindowNames)},
        {"lane_blend",kLaneBlendNames,sizeof(kLaneBlendNames)/sizeof(*kLaneBlendNames)},
        {"lane_path",kLanePathNames,sizeof(kLanePathNames)/sizeof(*kLanePathNames)},
        {"lane_path_shape",kLanePathShapeNames,sizeof(kLanePathShapeNames)/sizeof(*kLanePathShapeNames)},
        {"lanes_mode",kLanesModeNames,sizeof(kLanesModeNames)/sizeof(*kLanesModeNames)},
        {"lanes_stretch",kOnOffNames,sizeof(kOnOffNames)/sizeof(*kOnOffNames)},
        {"long_grain_advance",kLongGrainAdvanceNames,sizeof(kLongGrainAdvanceNames)/sizeof(*kLongGrainAdvanceNames)},
        {"long_grain_bias",kGrainBiasNames,sizeof(kGrainBiasNames)/sizeof(*kGrainBiasNames)},
        {"long_grain_mode",kGrainModeNames,sizeof(kGrainModeNames)/sizeof(*kGrainModeNames)},
        {"long_grain_shape",kLongGrainShapeNames,sizeof(kLongGrainShapeNames)/sizeof(*kLongGrainShapeNames)},
        {"morph_mode",kMorphModeNames,sizeof(kMorphModeNames)/sizeof(*kMorphModeNames)},
        {"motion_mode",kMotionModeNames,sizeof(kMotionModeNames)/sizeof(*kMotionModeNames)},
        {"motion_rate_basis",kMotionRateBasisNames,sizeof(kMotionRateBasisNames)/sizeof(*kMotionRateBasisNames)},
        {"motion_sound",kMotionSoundNames,sizeof(kMotionSoundNames)/sizeof(*kMotionSoundNames)},
        {"motor_shape",kMotorShapeNames,sizeof(kMotorShapeNames)/sizeof(*kMotorShapeNames)},
        {"prism_mode",kPrismModeNames,sizeof(kPrismModeNames)/sizeof(*kPrismModeNames)},
        {"pulsar_burst",kPulsarBurstNames,sizeof(kPulsarBurstNames)/sizeof(*kPulsarBurstNames)},
        {"pulsar_source_hold",kOnOffNames,sizeof(kOnOffNames)/sizeof(*kOnOffNames)},
        {"pulsar_window",kPulsarWindowNames,sizeof(kPulsarWindowNames)/sizeof(*kPulsarWindowNames)},
        {"sample_mode",kSampleModeNames,sizeof(kSampleModeNames)/sizeof(*kSampleModeNames)},
        {"segment_overlap",kSegmentOverlapNames,sizeof(kSegmentOverlapNames)/sizeof(*kSegmentOverlapNames)},
        {"segment_trigger",kSegmentTriggerNames,sizeof(kSegmentTriggerNames)/sizeof(*kSegmentTriggerNames)},
        {"slice_region_mode",kSliceRegionModeNames,sizeof(kSliceRegionModeNames)/sizeof(*kSliceRegionModeNames)},
        {"stochastic_law",kStochasticLawNames,sizeof(kStochasticLawNames)/sizeof(*kStochasticLawNames)},
        {"stochastic_source_hold",kOnOffNames,sizeof(kOnOffNames)/sizeof(*kOnOffNames)},
        {"texture_mode",kTextureModeNames,sizeof(kTextureModeNames)/sizeof(*kTextureModeNames)},
        {"waveset_advance",kWavesetAdvanceNames,sizeof(kWavesetAdvanceNames)/sizeof(*kWavesetAdvanceNames)},
        {"waveset_detail",kWavesetDetailNames,sizeof(kWavesetDetailNames)/sizeof(*kWavesetDetailNames)},
        {"waveset_direction",kWavesetDirectionNames,sizeof(kWavesetDirectionNames)/sizeof(*kWavesetDirectionNames)},
        {"waveset_group",kWavesetGroupNames,sizeof(kWavesetGroupNames)/sizeof(*kWavesetGroupNames)},
        {"waveset_process",kWavesetProcessNames,sizeof(kWavesetProcessNames)/sizeof(*kWavesetProcessNames)},
    };
    for(const auto& choice:choices)if(!std::strcmp(key,choice.key)){
        for(std::size_t i=0;i<choice.count;++i)if(!std::strcmp(text,choice.names[i]))return true;
        return false;
    }
    return false;
}

void applyLockedValue(Engine::Controls& controls, float& outputGain,
                      std::size_t index, float value)
{
    if(index>=s3g_thru_fm::controlOffset&&index<s3g_thru_fm::controlOffset+s3g_thru_fm::fields){for(auto& p:controls.fm.patches)s3g_thru_fm::set(p,int(index)-s3g_thru_fm::controlOffset,value);return;}
    if(index>=s3g_thru_noise::controlOffset&&index<s3g_thru_noise::controlOffset+s3g_thru_noise::fields){for(auto& p:controls.noise.patches)s3g_thru_noise::set(p,int(index)-s3g_thru_noise::controlOffset,value);return;}
    if(index>=s3g_thru_partials::controlOffset&&index<s3g_thru_partials::controlOffset+s3g_thru_partials::fields){for(auto& p:controls.partials.patches)s3g_thru_partials::set(p,int(index)-s3g_thru_partials::controlOffset,value);return;}
    if(index>=s3g_thru_reson::controlOffset&&index<s3g_thru_reson::controlOffset+s3g_thru_reson::fields){for(auto& p:controls.reson.patches)s3g_thru_reson::set(p,int(index)-s3g_thru_reson::controlOffset,value);return;}
    if(index>=s3g_thru_bore::controlOffset&&index<s3g_thru_bore::controlOffset+s3g_thru_bore::fields){for(auto& p:controls.bore.patches)s3g_thru_bore::set(p,int(index)-s3g_thru_bore::controlOffset,value);return;}
    if(index>=s3g_thru_lowform::controlOffset&&index<s3g_thru_lowform::controlOffset+s3g_thru_lowform::fields){for(auto& p:controls.lowform.patches)s3g_thru_lowform::set(p,int(index)-s3g_thru_lowform::controlOffset,value);return;}
    if(index>=s3g_thru_scanned::controlOffset&&index<s3g_thru_scanned::controlOffset+s3g_thru_scanned::fields){for(auto& p:controls.scanned.patches)s3g_thru_scanned::set(p,int(index)-s3g_thru_scanned::controlOffset,value);return;}
    if(index>=s3g_thru_table::controlOffset&&index<s3g_thru_table::controlOffset+s3g_thru_table::fields) {
        const int field=int(index)-s3g_thru_table::controlOffset;
        for(auto& patch:controls.table.patches)if(s3g_thru_table::applicable(patch,field))s3g_thru_table::set(patch,field,value);
        return;
    }
    switch (static_cast<LockParameter>(index)) {
        case LockParameter::locus: controls.locus = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::field: controls.field = clampValue(value, 0.02f, 1.0f); break;
        case LockParameter::speed: controls.speed = clampValue(value, 0.05f, 4.0f); break;
        case LockParameter::manualLane: controls.manualLane = clampValue(value - 1.0f, 0.0f, 3.0f); break;
        case LockParameter::laneCycles: controls.laneCycles = clampValue(value, 0.125f, 16.0f); break;
        case LockParameter::algorithm: controls.algorithm = static_cast<Engine::PlaybackAlgorithm>(clampValue(static_cast<int>(std::lround(value)), 0, static_cast<int>(Engine::kPlaybackAlgorithmCount) - 1)); break;
        case LockParameter::join: controls.join = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::outputGain: outputGain = clampValue(value, 0.0f, 2.0f); break;
        case LockParameter::motionMode: controls.motion = static_cast<Engine::MotionMode>(clampValue(static_cast<int>(std::lround(value)), 0, 7)); break;
        case LockParameter::motionSound: controls.motionSound = static_cast<Engine::MotionSound>(clampValue(static_cast<int>(std::lround(value)), 0, static_cast<int>(Engine::kMotionSoundCount) - 1)); break;
        case LockParameter::motionRate: controls.motionSoundRateHz = clampValue(value, 0.25f, 20.0f); break;
        case LockParameter::lanesMode: controls.lanes = static_cast<Engine::LanesMode>(clampValue(static_cast<int>(std::lround(value)), 0, 2)); break;
        case LockParameter::lanePath: controls.lanePath = static_cast<Engine::LanePath>(clampValue(static_cast<int>(std::lround(value)), 0, 8)); break;
        case LockParameter::lanesStretch: controls.lanesStretch = value >= 0.5f; break;
        case LockParameter::stretchRatio: controls.lanesStretchRatio = clampValue(value, 0.25f, 4.0f); break;
        case LockParameter::lane1Gain: controls.laneGains[0u] = clampValue(value, 0.0f, 2.0f); break;
        case LockParameter::lane2Gain: controls.laneGains[1u] = clampValue(value, 0.0f, 2.0f); break;
        case LockParameter::lane3Gain: controls.laneGains[2u] = clampValue(value, 0.0f, 2.0f); break;
        case LockParameter::lane4Gain: controls.laneGains[3u] = clampValue(value, 0.0f, 2.0f); break;
        case LockParameter::grainMode: controls.grains = static_cast<Engine::GrainMode>(clampValue(static_cast<int>(std::lround(value)), 0, 3)); break;
        case LockParameter::grainSize: controls.grainSizeMs = clampValue(value, 8.0f, 1000.0f); break;
        case LockParameter::grainDensity: controls.grainDensityHz = clampValue(value, 1.0f, 96.0f); break;
        case LockParameter::grainPitch: controls.grainPitch = clampValue(value, 0.25f, 4.0f); break;
        case LockParameter::grainWindow: controls.grainWindow = static_cast<Engine::GrainWindow>(clampValue(static_cast<int>(std::lround(value)), 0, 5)); break;
        case LockParameter::grainSpread: controls.grainStereoSpread = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::cutupsMode: controls.cutups = static_cast<Engine::CutupsMode>(clampValue(static_cast<int>(std::lround(value)), 0, static_cast<int>(Engine::kCutupsModeCount) - 1)); break;
        case LockParameter::motionTravel: controls.motionTravel = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::motionJitter: controls.motionJitter = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::packetDuty: controls.packetDuty = clampValue(value / 100.0f, 0.02f, 0.98f); break;
        case LockParameter::motorRate: controls.motorRateHz = clampValue(value, 0.05f, 20.0f); break;
        case LockParameter::motorSymmetry: controls.motorSymmetry = clampValue(value / 100.0f, 0.05f, 0.95f); break;
        case LockParameter::motorShape: controls.motorShape = static_cast<Engine::MotorShape>(clampValue(static_cast<int>(std::lround(value)), 0, static_cast<int>(Engine::kMotorShapeCount) - 1)); break;
        case LockParameter::laneBlend: controls.laneBlend = static_cast<Engine::LaneBlendMode>(clampValue(static_cast<int>(std::lround(value)), 0, 1)); break;
        case LockParameter::lanePathShape: controls.lanePathShape = static_cast<Engine::LanePathShape>(clampValue(static_cast<int>(std::lround(value)), 0, 3)); break;
        case LockParameter::lanePathOffset: controls.lanePathOffset = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::lanePathSkew: controls.lanePathSkew = clampValue(value, 0.02f, 0.98f); break;
        case LockParameter::lanePathCurve: controls.lanePathCurve = clampValue(value, -1.0f, 1.0f); break;
        case LockParameter::laneSlew: controls.laneSlewMs = clampValue(value, 0.0f, 500.0f); break;
        case LockParameter::grainSpray: controls.grainSpray = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::grainBias: controls.grainBias = static_cast<Engine::GrainBias>(clampValue(static_cast<int>(std::lround(value)), 0, 2)); break;
        case LockParameter::grainPitchSpray: controls.grainPitchSpray = clampValue(value, 0.0f, 24.0f); break;
        case LockParameter::grainReverse: controls.grainReverseChance = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::grainSizeVariation: controls.grainSizeVariation = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::grainLevelVariation: controls.grainLevelVariation = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::grainTiming: controls.grainTiming = static_cast<Engine::GrainTiming>(clampValue(static_cast<int>(std::lround(value)), 0, 1)); break;
        case LockParameter::grainTimingScatter: controls.grainTimingScatter = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::grainEnvelopeSkew: controls.grainEnvelopeSkew = clampValue(value, -1.0f, 1.0f); break;
        case LockParameter::grainProcess: controls.grainProcess = static_cast<Engine::GrainProcess>(clampValue(static_cast<int>(std::lround(value)), 0, static_cast<int>(Engine::kGrainProcessCount) - 1)); break;
        case LockParameter::grainProcessAmount: controls.grainProcessAmount = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::grainRegionCount: controls.grainRegionCount = clampValue(value, 1.0f, 64.0f); break;
        case LockParameter::grainAdvance: controls.grainAdvance = static_cast<Engine::GrainAdvance>(clampValue(static_cast<int>(std::lround(value)), 0, 1)); break;
        case LockParameter::cutClock: controls.cutClock = static_cast<Engine::CutClock>(clampValue(static_cast<int>(std::lround(value)), 0, 1)); break;
        case LockParameter::cutDivision: controls.cutDivision = static_cast<Engine::CutDivision>(clampValue(static_cast<int>(std::lround(value)), 0, 5)); break;
        case LockParameter::cutRate: controls.cutRateHz = clampValue(value, 0.25f, 64.0f); break;
        case LockParameter::cutTimeVariation: controls.cutTimeVariation = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::cutGate: controls.cutGate = clampValue(value / 100.0f, 0.05f, 1.0f); break;
        case LockParameter::cutJoin: controls.cutJoinMs = clampValue(value, 0.0f, 100.0f); break;
        case LockParameter::cutRegionCount: controls.cutRegionCount = clampValue(value, 1.0f, 64.0f); break;
        case LockParameter::cutRepeats: controls.cutRepeats = clampValue(value, 1.0f, 16.0f); break;
        case LockParameter::cutReverse: controls.cutReverseChance = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::cutPitchVariation: controls.cutPitchVariation = clampValue(value, 0.0f, 24.0f); break;
        case LockParameter::cutLevelVariation: controls.cutLevelVariation = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::cutLaneOrder: controls.cutLaneOrder = static_cast<Engine::CutLaneOrder>(clampValue(static_cast<int>(std::lround(value)), 0, 6)); break;
        case LockParameter::cutPolyPath: controls.cutPolyPath = static_cast<Engine::CutPolyPath>(clampValue(static_cast<int>(std::lround(value)), 0, 3)); break;
        case LockParameter::cutRegionMode: controls.cutRegionMode = static_cast<Engine::RegionMode>(clampValue(static_cast<int>(std::lround(value)), 0, 4)); break;
        case LockParameter::sampleMode: controls.sampleMode = static_cast<Engine::SampleMode>(clampValue(static_cast<int>(std::lround(value)), 0, 3)); break;
        case LockParameter::sampleRegionMode: controls.sampleRegionMode = static_cast<Engine::RegionMode>(clampValue(static_cast<int>(std::lround(value)), 0, 4)); break;
        case LockParameter::sampleRegionCount: controls.sampleRegionCount = clampValue(value, 1.0f, 128.0f); break;
        case LockParameter::motionRateBasis: controls.motionRateBasis = static_cast<Engine::MotionRateBasis>(clampValue(static_cast<int>(std::lround(value)), 0, 1)); break;
        case LockParameter::motionPathRate: controls.motionPathRate = clampValue(value, 0.01f, 80.0f); break;
        case LockParameter::motionStep: controls.motionStep = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::motionSeed: controls.motionSeed = clampValue(value, 1.0f, 9999.0f); break;
        case LockParameter::segmentTrigger: controls.segmentTrigger = static_cast<Engine::SegmentTrigger>(clampValue(static_cast<int>(std::lround(value)), 0, 2)); break;
        case LockParameter::segmentOverlap: controls.segmentOverlap = static_cast<Engine::SegmentOverlap>(clampValue(static_cast<int>(std::lround(value)), 0, 1)); break;
        case LockParameter::segmentLayers: controls.segmentLayerLimit = clampValue(value, 1.0f, 4.0f); break;
        case LockParameter::segmentRate: controls.segmentRateHz = clampValue(value, 0.25f, 80.0f); break;
        case LockParameter::segmentRepeats: controls.segmentRepeats = clampValue(value, 1.0f, 16.0f); break;
        case LockParameter::segmentStep: controls.segmentStep = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::segmentPitch: controls.segmentPitchScatter = clampValue(value, 0.0f, 12.0f); break;
        case LockParameter::segmentLevel: controls.segmentLevelVariation = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::segmentCurve: controls.segmentIntervalCurve = clampValue(value, -1.0f, 1.0f); break;
        case LockParameter::glitchMode: controls.glitchMode = static_cast<Engine::GlitchMode>(clampValue(static_cast<int>(std::lround(value)), 0, 4)); break;
        case LockParameter::glitchClock: controls.glitchClock = static_cast<Engine::CutClock>(clampValue(static_cast<int>(std::lround(value)), 0, 1)); break;
        case LockParameter::glitchDivision: controls.glitchDivision = static_cast<Engine::CutDivision>(clampValue(static_cast<int>(std::lround(value)), 0, 5)); break;
        case LockParameter::glitchRate: controls.glitchRateHz = clampValue(value, 0.25f, 64.0f); break;
        case LockParameter::glitchSlice: controls.glitchSliceMs = clampValue(value, 2.0f, 160.0f); break;
        case LockParameter::glitchRepeats: controls.glitchRepeats = clampValue(value, 1.0f, 16.0f); break;
        case LockParameter::glitchChance: controls.glitchChance = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::glitchMix: controls.glitchMix = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::glitchSteps: controls.glitchSteps = clampValue(value, 1.0f, 16.0f); break;
        case LockParameter::glitchPulses: controls.glitchPulses = clampValue(value, 0.0f, 16.0f); break;
        case LockParameter::glitchRotate: controls.glitchRotate = clampValue(value, 0.0f, 15.0f); break;
        case LockParameter::glitchJump: controls.glitchJumpMs = clampValue(value, 0.0f, 160.0f); break;
        case LockParameter::glitchPitch: controls.glitchPitch = clampValue(value, 0.0f, 24.0f); break;
        case LockParameter::glitchReverse: controls.glitchReverseChance = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::glitchDecay: controls.glitchDecay = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::glitchSeed: controls.glitchSeed = clampValue(value, 1.0f, 9999.0f); break;
        case LockParameter::effectTone: controls.effectTone = clampValue(value, -1.0f, 1.0f); break;
        case LockParameter::effectDrive: controls.effectDrive = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::effectBits: controls.effectBits = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::effectRate: controls.effectRate = clampValue(value, 1.0f, 16.0f); break;
        case LockParameter::effectDelay: controls.effectDelayMs = clampValue(value, 1.0f, 750.0f); break;
        case LockParameter::effectFeedback: controls.effectFeedback = clampValue(value / 100.0f, 0.0f, 0.9f); break;
        case LockParameter::effectWidth: controls.effectWidth = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectMix: controls.effectMix = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::longGrainMode: controls.longGrainMode = static_cast<Engine::GrainMode>(clampValue(static_cast<int>(std::lround(value)), 0, 3)); break;
        case LockParameter::longGrainLength: controls.longGrainLengthMs = clampValue(value, 250.0f, 12000.0f); break;
        case LockParameter::longGrainLayers: controls.longGrainLayers = clampValue(value, 1.0f, 4.0f); break;
        case LockParameter::longGrainPitch: controls.longGrainPitch = clampValue(value, 0.25f, 4.0f); break;
        case LockParameter::longGrainShape: controls.longGrainShape = static_cast<Engine::LongGrainShape>(clampValue(static_cast<int>(std::lround(value)), 0, 3)); break;
        case LockParameter::longGrainEdge: controls.longGrainEdgeMs = clampValue(value, 5.0f, 2000.0f); break;
        case LockParameter::longGrainSpread: controls.longGrainSpread = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::longGrainReverse: controls.longGrainReverseChance = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::longGrainSpray: controls.longGrainSpray = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::longGrainBias: controls.longGrainBias = static_cast<Engine::GrainBias>(clampValue(static_cast<int>(std::lround(value)), 0, 2)); break;
        case LockParameter::longGrainDurationVariation: controls.longGrainDurationVariation = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::longGrainPitchSpray: controls.longGrainPitchSpray = clampValue(value, 0.0f, 24.0f); break;
        case LockParameter::longGrainLevelVariation: controls.longGrainLevelVariation = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::longGrainPhase: controls.longGrainPhaseSpread = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::longGrainAdvance: controls.longGrainAdvance = static_cast<Engine::GrainAdvance>(clampValue(static_cast<int>(std::lround(value)), 0, 1)); break;
        case LockParameter::ampAttack: controls.ampAttackMs = clampValue(value, 0.0f, 10000.0f); break;
        case LockParameter::ampDecay: controls.ampDecayMs = clampValue(value, 0.0f, 10000.0f); break;
        case LockParameter::ampSustain: controls.ampSustain = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::ampRelease: controls.ampReleaseMs = clampValue(value, 0.0f, 20000.0f); break;
        case LockParameter::effectCrossPan: controls.effectCrossPan = clampValue(value / 100.0f, -1.0f, 1.0f); break;
        case LockParameter::effectRotaryRate: controls.effectRotaryRateHz = clampValue(value, 0.0f, 8.0f); break;
        case LockParameter::effectRotaryDepth: controls.effectRotaryDepth = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectRotaryMix: controls.effectRotaryMix = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectRotaryRamp: controls.effectRotaryRampMs = clampValue(value, 50.0f, 8000.0f); break;
        case LockParameter::effectRotaryBalance: controls.effectRotaryBalance = clampValue(value / 100.0f, -1.0f, 1.0f); break;
        case LockParameter::effectRotaryCrossover: controls.effectRotaryCrossoverHz = clampValue(value, 250.0f, 2000.0f); break;
        case LockParameter::effectRotarySpread: controls.effectRotarySpread = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectTapeFormat: controls.effectTapeFormat = clampValue(static_cast<int>(std::lround(value)), 0, 4); break;
        case LockParameter::effectTapeDrive: controls.effectTapeDrive = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectTapeWowRate: controls.effectTapeWowRateHz = clampValue(value, 0.05f, 3.0f); break;
        case LockParameter::effectTapeWowDepth:
            controls.effectTapeWowDepth = clampValue(value / 100.0f, 0.0f, 1.0f);
            controls.effectTapeMechanics = controls.effectTapeWowDepth;
            break;
        case LockParameter::effectTapeFlutterRate: controls.effectTapeFlutterRateHz = clampValue(value, 3.0f, 18.0f); break;
        case LockParameter::effectTapeFlutterDepth:
            controls.effectTapeFlutterDepth = clampValue(value / 100.0f, 0.0f, 1.0f);
            controls.effectTapeMechanics = controls.effectTapeFlutterDepth;
            break;
        case LockParameter::effectTapeHiss: controls.effectTapeHissDb = clampValue(value, -84.0f, -54.0f); break;
        case LockParameter::effectTapeMix: controls.effectTapeMix = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectTapeAge: controls.effectTapeAge = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectTapeCrinkle: controls.effectTapeCrinkle = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectTapeMechanics: controls.effectTapeMechanics = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectTapeInertia: controls.effectTapeInertia = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectReverbAlgorithm: controls.effectReverbAlgorithm = clampValue(static_cast<int>(std::lround(value)), 0, 1); break;
        case LockParameter::effectReverbDecay: controls.effectReverbDecay = clampValue(value, 0.2f, 20.0f); break;
        case LockParameter::effectReverbPre: controls.effectReverbPre = clampValue(value, 0.0f, 200.0f); break;
        case LockParameter::effectReverbDamp: controls.effectReverbDamp = clampValue(value, 500.0f, 18000.0f); break;
        case LockParameter::effectReverbDiff: controls.effectReverbDiff = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectReverbMod: controls.effectReverbMod = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectReverbWidth: controls.effectReverbWidth = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectReverbMix: controls.effectReverbMix = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::effectOrder: controls.effectOrder = clampValue(static_cast<int>(std::lround(value)), 0, 719); break;
        case LockParameter::splitBlend: controls.splitBlend = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::splitLevelA: controls.splitLevelA = clampValue(value, 0.0f, 2.0f); break;
        case LockParameter::splitLevelB: controls.splitLevelB = clampValue(value, 0.0f, 2.0f); break;
        case LockParameter::splitDelayA: controls.splitDelayA = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::splitDelayB: controls.splitDelayB = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::splitReverbA: controls.splitReverbA = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::splitReverbB: controls.splitReverbB = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::splitLevelC: controls.splitLevelC = clampValue(value, 0.0f, 2.0f); break;
        case LockParameter::splitLevelD: controls.splitLevelD = clampValue(value, 0.0f, 2.0f); break;
        case LockParameter::splitDelayC: controls.splitDelayC = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::splitDelayD: controls.splitDelayD = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::splitReverbC: controls.splitReverbC = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::splitReverbD: controls.splitReverbD = clampValue(value, 0.0f, 1.0f); break;
        case LockParameter::splitCurve: controls.splitCurve = clampValue(static_cast<int>(std::lround(value)), 0, 1); break;
        case LockParameter::splitPriority: controls.splitPriority = clampValue(value, -24.0f, 24.0f); break;
        case LockParameter::splitDuckThreshold: controls.splitDuckThresholdDb = clampValue(value, -60.0f, 0.0f); break;
        case LockParameter::splitDuckAttack: controls.splitDuckAttackMs = clampValue(value, 1.0f, 250.0f); break;
        case LockParameter::splitDuckHold: controls.splitDuckHoldMs = clampValue(value, 0.0f, 1000.0f); break;
        case LockParameter::splitDuckRelease: controls.splitDuckReleaseMs = clampValue(value, 10.0f, 3000.0f); break;
        case LockParameter::splitDuckHpf: controls.splitDuckHpfHz = clampValue(value, 20.0f, 2000.0f); break;
        case LockParameter::splitDuckKnee: controls.splitDuckKneeDb = clampValue(value, 0.0f, 24.0f); break;
        case LockParameter::splitDuckRoute: controls.splitDuckRoute = clampValue(static_cast<int>(std::lround(value)), 0, 1); break;
        case LockParameter::cutLaneAdvance: controls.cutLaneAdvance = static_cast<Engine::CutLaneAdvance>(clampValue(static_cast<int>(std::lround(value)), 0, 6)); break;
        case LockParameter::wavesetGroup: {
            constexpr float groups[6u] { 1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 32.0f };
            controls.wavesetGroup = groups[clampValue(
                static_cast<int>(std::lround(value)), 0, 5)];
            break;
        }
        case LockParameter::wavesetRepeats: controls.wavesetRepeats = clampValue(value, 1.0f, 16.0f); break;
        case LockParameter::wavesetStride: controls.wavesetStride = clampValue(value, 1.0f, 16.0f); break;
        case LockParameter::wavesetAdvance: controls.wavesetAdvance = static_cast<Engine::WavesetAdvance>(clampValue(static_cast<int>(std::lround(value)), 0, 2)); break;
        case LockParameter::wavesetDirection: controls.wavesetDirection = static_cast<Engine::WavesetDirection>(clampValue(static_cast<int>(std::lround(value)), 0, 3)); break;
        case LockParameter::wavesetProcess: controls.wavesetProcess = Engine::sanitizeWavesetProcess(static_cast<Engine::WavesetProcess>(clampValue(static_cast<int>(std::lround(value)), 0, 11))); break;
        case LockParameter::wavesetProcessAmount: controls.wavesetProcessAmount = clampValue(value / 100.0f, 0.0f, 1.0f); break;
        case LockParameter::wavesetDetail: controls.wavesetDetail = static_cast<Engine::WavesetDetail>(clampValue(static_cast<int>(std::lround(value)), 0, 4)); break;
        case LockParameter::prismMode: controls.prismMode = std::round(clampValue(value, 0.0f, 4.0f)); break;
        case LockParameter::prismBlurMs: controls.prismBlurMs = clampValue(value, 0.0f, 2000.0f); break;
        case LockParameter::prismDecayMs: controls.prismDecayMs = clampValue(value, 50.0f, 20000.0f); break;
        case LockParameter::prismPitch: controls.prismPitch = clampValue(value, -24.0f, 24.0f); break;
        case LockParameter::prismTilt: controls.prismTilt = clampValue(value, -100.0f, 100.0f) * .01f; break;
        case LockParameter::prismSmear: controls.prismSmear = clampValue(value, 0.0f, 100.0f) * .01f; break;
        case LockParameter::morphAmplitude: controls.morphAmplitude = clampValue(value, 0.0f, 100.0f) * .01f; break;
        case LockParameter::morphFrequency: controls.morphFrequency = clampValue(value, 0.0f, 100.0f) * .01f; break;
        case LockParameter::morphOffset: controls.morphOffset = clampValue(value, -100.0f, 100.0f) * .01f; break;
        case LockParameter::morphBlurMs: controls.morphBlurMs = clampValue(value, 0.0f, 2000.0f); break;
        case LockParameter::morphPitch: controls.morphPitch = clampValue(value, -24.0f, 24.0f); break;
        case LockParameter::textureMode: controls.textureMode = std::round(clampValue(value, 0.0f, 3.0f)); break;
        case LockParameter::textureRate: controls.textureRate = clampValue(value, 0.25f, 24.0f); break;
        case LockParameter::textureLengthMs: controls.textureLengthMs = clampValue(value, 20.0f, 2000.0f); break;
        case LockParameter::textureScatter: controls.textureScatter = clampValue(value, 0.0f, 100.0f) * .01f; break;
        case LockParameter::textureRange: controls.textureRange = std::round(clampValue(value, 0.0f, 24.0f)); break;
        case LockParameter::textureGroup: controls.textureGroup = std::round(clampValue(value, 2.0f, 8.0f)); break;
        case LockParameter::textureSpread: controls.textureSpread = clampValue(value, 0.0f, 100.0f) * .01f; break;
        case LockParameter::textureSeed: controls.textureSeed = std::round(clampValue(value, 1.0f, 9999.0f)); break;
        case LockParameter::textureRegionMode: controls.textureRegionMode = static_cast<Engine::RegionMode>(clampValue(static_cast<int>(std::lround(value)), 0, 4)); break;
        case LockParameter::textureRegionCount: controls.textureRegionCount = std::round(clampValue(value, 1.f, 64.f)); break;
        case LockParameter::formantPitch: controls.formantPitch=clampValue(value,-24.f,24.f);break;
        case LockParameter::formantShift: controls.formantShift=clampValue(value,-24.f,24.f);break;
        case LockParameter::formantSmoothingMs: controls.formantSmoothingMs=clampValue(value,5.f,200.f);break;
        case LockParameter::formantTune: controls.formantTune=clampValue(value,0.f,100.f)*.01f;break;
        case LockParameter::formantFreeze: controls.formantFreeze=value>=.5f?1.f:0.f;break;
        case LockParameter::formantKeytrack: controls.formantKeytrack=clampValue(value,-100.f,100.f)*.01f;break;
        case LockParameter::formantRough: controls.formantRough=clampValue(value,0.f,100.f)*.01f;break;
        case LockParameter::formantSub: controls.formantSub=clampValue(value,0.f,100.f)*.01f;break;
        case LockParameter::formantFreezePosition: controls.formantFreezePosition=clampValue(value,0.f,1.f);break;
        case LockParameter::morphMode: controls.morphMode=std::round(clampValue(value,0.0f,1.0f));break;
        case LockParameter::pulsarEmitModRate: controls.pulsarEmitModRate=clampValue(value,0.01f,20.0f);break;
        case LockParameter::pulsarEmitModDepth: controls.pulsarEmitModDepth=clampValue(value,0.0f,24.0f);break;
        case LockParameter::pulsarFormModRate: controls.pulsarFormModRate=clampValue(value,0.01f,20.0f);break;
        case LockParameter::pulsarFormModDepth: controls.pulsarFormModDepth=clampValue(value,0.0f,24.0f);break;
        case LockParameter::pulsarSpray: controls.pulsarSpray=clampValue(value * .01f,0.0f,1.0f);break;
        case LockParameter::pulsarFormVariation: controls.pulsarFormVariation=clampValue(value,0.0f,24.0f);break;
        case LockParameter::pulsarReverse: controls.pulsarReverse=clampValue(value * .01f,0.0f,1.0f);break;
        case LockParameter::pulsarKeytrack: controls.pulsarKeytrack=clampValue(value * .01f,0.0f,1.0f);break;
        case LockParameter::pulsarRate: controls.pulsarRate=clampValue(value,0.1f,2000.0f);break;
        case LockParameter::pulsarForm: controls.pulsarForm=clampValue(value,s3g_daisy::ThruPulsar::minimumFormHz,s3g_daisy::ThruPulsar::maximumFormHz);break;
        case LockParameter::pulsarSize: controls.pulsarSize=clampValue(value,s3g_daisy::ThruPulsar::minimumSizeMs,s3g_daisy::ThruPulsar::maximumSizeMs);break;
        case LockParameter::pulsarWindow: controls.pulsarWindow=clampValue(std::round(value),0.0f,4.0f);break;
        case LockParameter::pulsarSkew: controls.pulsarSkew=clampValue(value*.01f,0.0f,1.0f);break;
        case LockParameter::pulsarOmit: controls.pulsarOmit=clampValue(value*.01f,0.0f,1.0f);break;
        case LockParameter::pulsarBurst: controls.pulsarBurst=clampValue(std::round(value),0.0f,8.0f);break;
        case LockParameter::pulsarJitter: controls.pulsarJitter=clampValue(value*.01f,0.0f,1.0f);break;
        case LockParameter::pulsarSourceHold: controls.pulsarSourceHold=clampValue(std::round(value),0.0f,1.0f);break;
        case LockParameter::pulsarHoldPosition: controls.pulsarHoldPosition=clampValue(value,0.0f,1.0f);break;
        case LockParameter::stochasticSize: controls.stochasticSize=clampValue(std::round(value),1.0f,64.0f);break;
        case LockParameter::stochasticAmplitude: controls.stochasticAmplitude=clampValue(value * 0.01f,0.0f,1.0f);break;
        case LockParameter::stochasticTiming: controls.stochasticTiming=clampValue(value * 0.01f,0.0f,1.0f);break;
        case LockParameter::stochasticEvolution: controls.stochasticEvolution=clampValue(value,0.0f,1024.0f);break;
        case LockParameter::stochasticMemory: controls.stochasticMemory=clampValue(value * 0.01f,0.0f,1.0f);break;
        case LockParameter::stochasticPull: controls.stochasticPull=clampValue(value * 0.01f,0.0f,1.0f);break;
        case LockParameter::stochasticLaw: controls.stochasticLaw=clampValue(std::round(value),0.0f,3.0f);break;
        case LockParameter::stochasticCapture: controls.stochasticCapture=clampValue(value*.01f,0.f,1.f);break;
        case LockParameter::stochasticDrift: controls.stochasticDrift=clampValue(value * 0.01f,0.0f,1.0f);break;
        case LockParameter::stochasticSourceHold: controls.stochasticSourceHold=value>=.5f?1.f:0.f;break;
        case LockParameter::stochasticHoldPosition: controls.stochasticHoldPosition=clampValue(value,0.f,1.f);break;
        case LockParameter::count: break;
    }
}

float lockedValue(const Engine::Controls& controls, float outputGain,
                  std::size_t index)
{
    if(index>=s3g_thru_fm::controlOffset&&index<s3g_thru_fm::controlOffset+s3g_thru_fm::fields)return controls.fm.patches[std::clamp(controls.tableEditor,0,3)].v[index-s3g_thru_fm::controlOffset];
    if(index>=s3g_thru_noise::controlOffset&&index<s3g_thru_noise::controlOffset+s3g_thru_noise::fields)return controls.noise.patches[std::clamp(controls.tableEditor,0,3)].v[index-s3g_thru_noise::controlOffset];
    if(index>=s3g_thru_partials::controlOffset&&index<s3g_thru_partials::controlOffset+s3g_thru_partials::fields)return controls.partials.patches[std::clamp(controls.tableEditor,0,3)].v[index-s3g_thru_partials::controlOffset];
    if(index>=s3g_thru_reson::controlOffset&&index<s3g_thru_reson::controlOffset+s3g_thru_reson::fields)return controls.reson.patches[std::clamp(controls.tableEditor,0,3)].v[index-s3g_thru_reson::controlOffset];
    if(index>=s3g_thru_bore::controlOffset&&index<s3g_thru_bore::controlOffset+s3g_thru_bore::fields)return controls.bore.patches[std::clamp(controls.tableEditor,0,3)].v[index-s3g_thru_bore::controlOffset];
    if(index>=s3g_thru_lowform::controlOffset&&index<s3g_thru_lowform::controlOffset+s3g_thru_lowform::fields)return controls.lowform.patches[std::clamp(controls.tableEditor,0,3)].v[index-s3g_thru_lowform::controlOffset];
    if(index>=s3g_thru_scanned::controlOffset&&index<s3g_thru_scanned::controlOffset+s3g_thru_scanned::fields)return controls.scanned.patches[std::clamp(controls.tableEditor,0,3)].v[index-s3g_thru_scanned::controlOffset];
    if(index>=s3g_thru_table::controlOffset&&index<s3g_thru_table::controlOffset+s3g_thru_table::fields)
        return controls.table.patches[std::clamp(controls.tableEditor,0,3)].v[index-s3g_thru_table::controlOffset];
    switch (static_cast<LockParameter>(index)) {
        case LockParameter::locus: return controls.locus;
        case LockParameter::field: return controls.field;
        case LockParameter::speed: return controls.speed;
        case LockParameter::manualLane: return controls.manualLane + 1.0f;
        case LockParameter::laneCycles: return controls.laneCycles;
        case LockParameter::algorithm: return static_cast<float>(controls.algorithm);
        case LockParameter::join: return controls.join;
        case LockParameter::outputGain: return outputGain;
        case LockParameter::motionMode: return static_cast<float>(controls.motion);
        case LockParameter::motionSound: return static_cast<float>(controls.motionSound);
        case LockParameter::motionRate: return controls.motionSoundRateHz;
        case LockParameter::lanesMode: return static_cast<float>(controls.lanes);
        case LockParameter::lanePath: return static_cast<float>(controls.lanePath);
        case LockParameter::lanesStretch: return controls.lanesStretch ? 1.0f : 0.0f;
        case LockParameter::stretchRatio: return controls.lanesStretchRatio;
        case LockParameter::lane1Gain: return controls.laneGains[0u];
        case LockParameter::lane2Gain: return controls.laneGains[1u];
        case LockParameter::lane3Gain: return controls.laneGains[2u];
        case LockParameter::lane4Gain: return controls.laneGains[3u];
        case LockParameter::grainMode: return static_cast<float>(controls.grains);
        case LockParameter::grainSize: return controls.grainSizeMs;
        case LockParameter::grainDensity: return controls.grainDensityHz;
        case LockParameter::grainPitch: return controls.grainPitch;
        case LockParameter::grainWindow: return static_cast<float>(controls.grainWindow);
        case LockParameter::grainSpread: return controls.grainStereoSpread;
        case LockParameter::cutupsMode: return static_cast<float>(controls.cutups);
        case LockParameter::motionTravel: return controls.motionTravel;
        case LockParameter::motionJitter: return controls.motionJitter;
        case LockParameter::packetDuty: return controls.packetDuty * 100.0f;
        case LockParameter::motorRate: return controls.motorRateHz;
        case LockParameter::motorSymmetry: return controls.motorSymmetry * 100.0f;
        case LockParameter::motorShape: return static_cast<float>(controls.motorShape);
        case LockParameter::laneBlend: return static_cast<float>(controls.laneBlend);
        case LockParameter::lanePathShape: return static_cast<float>(controls.lanePathShape);
        case LockParameter::lanePathOffset: return controls.lanePathOffset;
        case LockParameter::lanePathSkew: return controls.lanePathSkew;
        case LockParameter::lanePathCurve: return controls.lanePathCurve;
        case LockParameter::laneSlew: return controls.laneSlewMs;
        case LockParameter::grainSpray: return controls.grainSpray;
        case LockParameter::grainBias: return static_cast<float>(controls.grainBias);
        case LockParameter::grainPitchSpray: return controls.grainPitchSpray;
        case LockParameter::grainReverse: return controls.grainReverseChance * 100.0f;
        case LockParameter::grainSizeVariation: return controls.grainSizeVariation;
        case LockParameter::grainLevelVariation: return controls.grainLevelVariation;
        case LockParameter::grainTiming: return static_cast<float>(controls.grainTiming);
        case LockParameter::grainTimingScatter: return controls.grainTimingScatter;
        case LockParameter::grainEnvelopeSkew: return controls.grainEnvelopeSkew;
        case LockParameter::grainProcess: return static_cast<float>(controls.grainProcess);
        case LockParameter::grainProcessAmount: return controls.grainProcessAmount;
        case LockParameter::grainRegionCount: return controls.grainRegionCount;
        case LockParameter::grainAdvance: return static_cast<float>(controls.grainAdvance);
        case LockParameter::cutClock: return static_cast<float>(controls.cutClock);
        case LockParameter::cutDivision: return static_cast<float>(controls.cutDivision);
        case LockParameter::cutRate: return controls.cutRateHz;
        case LockParameter::cutTimeVariation: return controls.cutTimeVariation;
        case LockParameter::cutGate: return controls.cutGate * 100.0f;
        case LockParameter::cutJoin: return controls.cutJoinMs;
        case LockParameter::cutRegionCount: return controls.cutRegionCount;
        case LockParameter::cutRepeats: return controls.cutRepeats;
        case LockParameter::cutReverse: return controls.cutReverseChance * 100.0f;
        case LockParameter::cutPitchVariation: return controls.cutPitchVariation;
        case LockParameter::cutLevelVariation: return controls.cutLevelVariation;
        case LockParameter::cutLaneOrder: return static_cast<float>(controls.cutLaneOrder);
        case LockParameter::cutPolyPath: return static_cast<float>(controls.cutPolyPath);
        case LockParameter::cutRegionMode: return static_cast<float>(controls.cutRegionMode);
        case LockParameter::sampleMode: return static_cast<float>(controls.sampleMode);
        case LockParameter::sampleRegionMode: return static_cast<float>(controls.sampleRegionMode);
        case LockParameter::sampleRegionCount: return controls.sampleRegionCount;
        case LockParameter::motionRateBasis: return static_cast<float>(controls.motionRateBasis);
        case LockParameter::motionPathRate: return controls.motionPathRate;
        case LockParameter::motionStep: return controls.motionStep;
        case LockParameter::motionSeed: return controls.motionSeed;
        case LockParameter::segmentTrigger: return static_cast<float>(controls.segmentTrigger);
        case LockParameter::segmentOverlap: return static_cast<float>(controls.segmentOverlap);
        case LockParameter::segmentLayers: return controls.segmentLayerLimit;
        case LockParameter::segmentRate: return controls.segmentRateHz;
        case LockParameter::segmentRepeats: return controls.segmentRepeats;
        case LockParameter::segmentStep: return controls.segmentStep;
        case LockParameter::segmentPitch: return controls.segmentPitchScatter;
        case LockParameter::segmentLevel: return controls.segmentLevelVariation;
        case LockParameter::segmentCurve: return controls.segmentIntervalCurve;
        case LockParameter::glitchMode: return static_cast<float>(controls.glitchMode);
        case LockParameter::glitchClock: return static_cast<float>(controls.glitchClock);
        case LockParameter::glitchDivision: return static_cast<float>(controls.glitchDivision);
        case LockParameter::glitchRate: return controls.glitchRateHz;
        case LockParameter::glitchSlice: return controls.glitchSliceMs;
        case LockParameter::glitchRepeats: return controls.glitchRepeats;
        case LockParameter::glitchChance: return controls.glitchChance * 100.0f;
        case LockParameter::glitchMix: return controls.glitchMix * 100.0f;
        case LockParameter::glitchSteps: return controls.glitchSteps;
        case LockParameter::glitchPulses: return controls.glitchPulses;
        case LockParameter::glitchRotate: return controls.glitchRotate;
        case LockParameter::glitchJump: return controls.glitchJumpMs;
        case LockParameter::glitchPitch: return controls.glitchPitch;
        case LockParameter::glitchReverse: return controls.glitchReverseChance * 100.0f;
        case LockParameter::glitchDecay: return controls.glitchDecay * 100.0f;
        case LockParameter::glitchSeed: return controls.glitchSeed;
        case LockParameter::effectTone: return controls.effectTone;
        case LockParameter::effectDrive: return controls.effectDrive;
        case LockParameter::effectBits: return controls.effectBits;
        case LockParameter::effectRate: return controls.effectRate;
        case LockParameter::effectDelay: return controls.effectDelayMs;
        case LockParameter::effectFeedback: return controls.effectFeedback * 100.0f;
        case LockParameter::effectWidth: return controls.effectWidth * 100.0f;
        case LockParameter::effectMix: return controls.effectMix * 100.0f;
        case LockParameter::longGrainMode: return static_cast<float>(controls.longGrainMode);
        case LockParameter::longGrainLength: return controls.longGrainLengthMs;
        case LockParameter::longGrainLayers: return controls.longGrainLayers;
        case LockParameter::longGrainPitch: return controls.longGrainPitch;
        case LockParameter::longGrainShape: return static_cast<float>(controls.longGrainShape);
        case LockParameter::longGrainEdge: return controls.longGrainEdgeMs;
        case LockParameter::longGrainSpread: return controls.longGrainSpread;
        case LockParameter::longGrainReverse: return controls.longGrainReverseChance * 100.0f;
        case LockParameter::longGrainSpray: return controls.longGrainSpray;
        case LockParameter::longGrainBias: return static_cast<float>(controls.longGrainBias);
        case LockParameter::longGrainDurationVariation: return controls.longGrainDurationVariation;
        case LockParameter::longGrainPitchSpray: return controls.longGrainPitchSpray;
        case LockParameter::longGrainLevelVariation: return controls.longGrainLevelVariation;
        case LockParameter::longGrainPhase: return controls.longGrainPhaseSpread;
        case LockParameter::longGrainAdvance: return static_cast<float>(controls.longGrainAdvance);
        case LockParameter::ampAttack: return controls.ampAttackMs;
        case LockParameter::ampDecay: return controls.ampDecayMs;
        case LockParameter::ampSustain: return controls.ampSustain * 100.0f;
        case LockParameter::ampRelease: return controls.ampReleaseMs;
        case LockParameter::effectCrossPan: return controls.effectCrossPan * 100.0f;
        case LockParameter::effectRotaryRate: return controls.effectRotaryRateHz;
        case LockParameter::effectRotaryDepth: return controls.effectRotaryDepth * 100.0f;
        case LockParameter::effectRotaryMix: return controls.effectRotaryMix * 100.0f;
        case LockParameter::effectRotaryRamp: return controls.effectRotaryRampMs;
        case LockParameter::effectRotaryBalance: return controls.effectRotaryBalance * 100.0f;
        case LockParameter::effectRotaryCrossover: return controls.effectRotaryCrossoverHz;
        case LockParameter::effectRotarySpread: return controls.effectRotarySpread * 100.0f;
        case LockParameter::effectTapeFormat: return static_cast<float>(controls.effectTapeFormat);
        case LockParameter::effectTapeDrive: return controls.effectTapeDrive * 100.0f;
        case LockParameter::effectTapeWowRate: return controls.effectTapeWowRateHz;
        case LockParameter::effectTapeWowDepth: return controls.effectTapeWowDepth * 100.0f;
        case LockParameter::effectTapeFlutterRate: return controls.effectTapeFlutterRateHz;
        case LockParameter::effectTapeFlutterDepth: return controls.effectTapeFlutterDepth * 100.0f;
        case LockParameter::effectTapeHiss: return controls.effectTapeHissDb;
        case LockParameter::effectTapeMix: return controls.effectTapeMix * 100.0f;
        case LockParameter::effectTapeAge: return controls.effectTapeAge * 100.0f;
        case LockParameter::effectTapeCrinkle: return controls.effectTapeCrinkle * 100.0f;
        case LockParameter::effectTapeMechanics: return controls.effectTapeMechanics * 100.0f;
        case LockParameter::effectTapeInertia: return controls.effectTapeInertia * 100.0f;
        case LockParameter::effectReverbAlgorithm: return controls.effectReverbAlgorithm;
        case LockParameter::effectReverbDecay: return controls.effectReverbDecay;
        case LockParameter::effectReverbPre: return controls.effectReverbPre;
        case LockParameter::effectReverbDamp: return controls.effectReverbDamp;
        case LockParameter::effectReverbDiff: return controls.effectReverbDiff * 100.0f;
        case LockParameter::effectReverbMod: return controls.effectReverbMod * 100.0f;
        case LockParameter::effectReverbWidth: return controls.effectReverbWidth * 100.0f;
        case LockParameter::effectReverbMix: return controls.effectReverbMix * 100.0f;
        case LockParameter::effectOrder: return controls.effectOrder;
        case LockParameter::splitBlend: return controls.splitBlend;
        case LockParameter::splitLevelA: return controls.splitLevelA;
        case LockParameter::splitLevelB: return controls.splitLevelB;
        case LockParameter::splitDelayA: return controls.splitDelayA;
        case LockParameter::splitDelayB: return controls.splitDelayB;
        case LockParameter::splitReverbA: return controls.splitReverbA;
        case LockParameter::splitReverbB: return controls.splitReverbB;
        case LockParameter::splitLevelC: return controls.splitLevelC;
        case LockParameter::splitLevelD: return controls.splitLevelD;
        case LockParameter::splitDelayC: return controls.splitDelayC;
        case LockParameter::splitDelayD: return controls.splitDelayD;
        case LockParameter::splitReverbC: return controls.splitReverbC;
        case LockParameter::splitReverbD: return controls.splitReverbD;
        case LockParameter::splitCurve: return static_cast<float>(controls.splitCurve);
        case LockParameter::splitPriority: return controls.splitPriority;
        case LockParameter::splitDuckThreshold: return controls.splitDuckThresholdDb;
        case LockParameter::splitDuckAttack: return controls.splitDuckAttackMs;
        case LockParameter::splitDuckHold: return controls.splitDuckHoldMs;
        case LockParameter::splitDuckRelease: return controls.splitDuckReleaseMs;
        case LockParameter::splitDuckHpf: return controls.splitDuckHpfHz;
        case LockParameter::splitDuckKnee: return controls.splitDuckKneeDb;
        case LockParameter::splitDuckRoute: return static_cast<float>(controls.splitDuckRoute);
        case LockParameter::cutLaneAdvance: return static_cast<float>(controls.cutLaneAdvance);
        case LockParameter::wavesetGroup:
            return controls.wavesetGroup >= 32.0f ? 5.0f
                : (controls.wavesetGroup >= 16.0f ? 4.0f
                : (controls.wavesetGroup >= 8.0f ? 3.0f
                : (controls.wavesetGroup >= 4.0f ? 2.0f
                : (controls.wavesetGroup >= 2.0f ? 1.0f : 0.0f))));
        case LockParameter::wavesetRepeats: return controls.wavesetRepeats;
        case LockParameter::wavesetStride: return controls.wavesetStride;
        case LockParameter::wavesetAdvance: return static_cast<float>(controls.wavesetAdvance);
        case LockParameter::wavesetDirection: return static_cast<float>(controls.wavesetDirection);
        case LockParameter::wavesetProcess: return static_cast<float>(controls.wavesetProcess);
        case LockParameter::wavesetProcessAmount: return controls.wavesetProcessAmount * 100.0f;
        case LockParameter::wavesetDetail: return static_cast<float>(controls.wavesetDetail);
        case LockParameter::prismMode: return controls.prismMode;
        case LockParameter::prismBlurMs: return controls.prismBlurMs;
        case LockParameter::prismDecayMs: return controls.prismDecayMs;
        case LockParameter::prismPitch: return controls.prismPitch;
        case LockParameter::prismTilt: return controls.prismTilt * 100.0f;
        case LockParameter::prismSmear: return controls.prismSmear * 100.0f;
        case LockParameter::morphAmplitude: return controls.morphAmplitude * 100.0f;
        case LockParameter::morphFrequency: return controls.morphFrequency * 100.0f;
        case LockParameter::morphOffset: return controls.morphOffset * 100.0f;
        case LockParameter::morphBlurMs: return controls.morphBlurMs;
        case LockParameter::morphPitch: return controls.morphPitch;
        case LockParameter::textureMode: return controls.textureMode;
        case LockParameter::textureRate: return controls.textureRate;
        case LockParameter::textureLengthMs: return controls.textureLengthMs;
        case LockParameter::textureScatter: return controls.textureScatter * 100.0f;
        case LockParameter::textureRange: return controls.textureRange;
        case LockParameter::textureGroup: return controls.textureGroup;
        case LockParameter::textureSpread: return controls.textureSpread * 100.0f;
        case LockParameter::textureSeed: return controls.textureSeed;
        case LockParameter::textureRegionMode: return static_cast<float>(controls.textureRegionMode);
        case LockParameter::textureRegionCount: return controls.textureRegionCount;
        case LockParameter::formantPitch: return controls.formantPitch;
        case LockParameter::formantShift: return controls.formantShift;
        case LockParameter::formantSmoothingMs: return controls.formantSmoothingMs;
        case LockParameter::formantTune: return controls.formantTune*100;
        case LockParameter::formantFreeze: return controls.formantFreeze;
        case LockParameter::formantKeytrack: return controls.formantKeytrack*100;
        case LockParameter::formantRough: return controls.formantRough*100;
        case LockParameter::formantSub: return controls.formantSub*100;
        case LockParameter::formantFreezePosition: return controls.formantFreezePosition;
        case LockParameter::morphMode: return controls.morphMode;
        case LockParameter::pulsarEmitModRate: return controls.pulsarEmitModRate;
        case LockParameter::pulsarEmitModDepth: return controls.pulsarEmitModDepth;
        case LockParameter::pulsarFormModRate: return controls.pulsarFormModRate;
        case LockParameter::pulsarFormModDepth: return controls.pulsarFormModDepth;
        case LockParameter::pulsarSpray: return controls.pulsarSpray*100;
        case LockParameter::pulsarFormVariation: return controls.pulsarFormVariation;
        case LockParameter::pulsarReverse: return controls.pulsarReverse*100;
        case LockParameter::pulsarKeytrack: return controls.pulsarKeytrack*100;
        case LockParameter::pulsarRate: return controls.pulsarRate;
        case LockParameter::pulsarForm: return controls.pulsarForm;
        case LockParameter::pulsarSize: return controls.pulsarSize;
        case LockParameter::pulsarWindow: return controls.pulsarWindow;
        case LockParameter::pulsarSkew: return controls.pulsarSkew*100;
        case LockParameter::pulsarOmit: return controls.pulsarOmit*100;
        case LockParameter::pulsarBurst: return controls.pulsarBurst;
        case LockParameter::pulsarJitter: return controls.pulsarJitter*100;
        case LockParameter::pulsarSourceHold: return controls.pulsarSourceHold;
        case LockParameter::pulsarHoldPosition: return controls.pulsarHoldPosition;
        case LockParameter::stochasticSize: return controls.stochasticSize;
        case LockParameter::stochasticAmplitude: return controls.stochasticAmplitude*100;
        case LockParameter::stochasticTiming: return controls.stochasticTiming*100;
        case LockParameter::stochasticEvolution: return controls.stochasticEvolution;
        case LockParameter::stochasticMemory: return controls.stochasticMemory*100;
        case LockParameter::stochasticPull: return controls.stochasticPull*100;
        case LockParameter::stochasticLaw: return controls.stochasticLaw;
        case LockParameter::stochasticCapture: return controls.stochasticCapture*100;
        case LockParameter::stochasticDrift: return controls.stochasticDrift*100;
        case LockParameter::stochasticSourceHold: return controls.stochasticSourceHold;
        case LockParameter::stochasticHoldPosition: return controls.stochasticHoldPosition;
        case LockParameter::count: return 0.0f;
    }
    return 0.0f;
}

std::uint16_t memoryU16(const std::uint8_t* bytes)
{
    return static_cast<std::uint16_t>(bytes[0])
        | static_cast<std::uint16_t>(bytes[1]) << 8u;
}

std::uint32_t memoryU32(const std::uint8_t* bytes)
{
    return static_cast<std::uint32_t>(bytes[0])
        | static_cast<std::uint32_t>(bytes[1]) << 8u
        | static_cast<std::uint32_t>(bytes[2]) << 16u
        | static_cast<std::uint32_t>(bytes[3]) << 24u;
}

int copyText(const char* text, char* buffer, int bufferLength)
{
    if (!text || !buffer || bufferLength < 1) return -1;
    const std::size_t length = std::strlen(text);
    if (length >= static_cast<std::size_t>(bufferLength)) return -1;
    std::memcpy(buffer, text, length + 1u);
    return static_cast<int>(length);
}

bool writeBytes(std::FILE* file, const void* data, std::size_t bytes)
{
    return file && data && std::fwrite(data, 1u, bytes, file) == bytes;
}

bool writeU16(std::FILE* file, std::uint16_t value)
{
    const std::uint8_t bytes[2] {
        static_cast<std::uint8_t>(value & 0xffu),
        static_cast<std::uint8_t>((value >> 8u) & 0xffu),
    };
    return writeBytes(file, bytes, sizeof(bytes));
}

bool writeU32(std::FILE* file, std::uint32_t value)
{
    const std::uint8_t bytes[4] {
        static_cast<std::uint8_t>(value & 0xffu),
        static_cast<std::uint8_t>((value >> 8u) & 0xffu),
        static_cast<std::uint8_t>((value >> 16u) & 0xffu),
        static_cast<std::uint8_t>((value >> 24u) & 0xffu),
    };
    return writeBytes(file, bytes, sizeof(bytes));
}

bool writeU64(std::FILE* file, std::uint64_t value)
{
    return writeU32(file, static_cast<std::uint32_t>(value & 0xffffffffu))
        && writeU32(file, static_cast<std::uint32_t>(value >> 32u));
}

bool readU16(std::FILE* file, std::uint16_t& value)
{
    std::uint8_t bytes[2] {};
    if (!file || std::fread(bytes, 1u, sizeof(bytes), file) != sizeof(bytes)) return false;
    value = static_cast<std::uint16_t>(bytes[0])
        | static_cast<std::uint16_t>(bytes[1]) << 8u;
    return true;
}

bool readU32(std::FILE* file, std::uint32_t& value)
{
    std::uint8_t bytes[4] {};
    if (!file || std::fread(bytes, 1u, sizeof(bytes), file) != sizeof(bytes)) return false;
    value = static_cast<std::uint32_t>(bytes[0])
        | static_cast<std::uint32_t>(bytes[1]) << 8u
        | static_cast<std::uint32_t>(bytes[2]) << 16u
        | static_cast<std::uint32_t>(bytes[3]) << 24u;
    return true;
}

bool readU64(std::FILE* file, std::uint64_t& value)
{
    std::uint32_t low = 0u;
    std::uint32_t high = 0u;
    if (!readU32(file, low) || !readU32(file, high)) return false;
    value = static_cast<std::uint64_t>(low)
        | static_cast<std::uint64_t>(high) << 32u;
    return true;
}

bool checksummedPayloadSize(const char* path, long& payloadSize)
{
    payloadSize = 0l;
    if (!path) return false;
    std::FILE* file = std::fopen(path, "rb");
    if (!file || std::fseek(file, 0l, SEEK_END) != 0) {
        if (file) std::fclose(file);
        return false;
    }
    const long totalSize = std::ftell(file);
    if (totalSize < 4l || std::fseek(file, totalSize - 4l, SEEK_SET) != 0) {
        std::fclose(file);
        return false;
    }
    std::uint32_t expected = 0u;
    if (!readU32(file, expected) || std::fseek(file, 0l, SEEK_SET) != 0) {
        std::fclose(file);
        return false;
    }
    std::uint32_t checksum = 2166136261u;
    std::array<std::uint8_t, 4096u> bytes {};
    long remaining = totalSize - 4l;
    while (remaining > 0l) {
        const std::size_t request = std::min<std::size_t>(bytes.size(),
            static_cast<std::size_t>(remaining));
        if (std::fread(bytes.data(), 1u, request, file) != request) {
            std::fclose(file);
            return false;
        }
        for (std::size_t index = 0u; index < request; ++index) {
            checksum ^= bytes[index];
            checksum *= 16777619u;
        }
        remaining -= static_cast<long>(request);
    }
    std::fclose(file);
    if (checksum != expected) return false;
    payloadSize = totalSize - 4l;
    return true;
}

bool appendFileChecksum(const char* path)
{
    if (!path) return false;
    std::FILE* file = std::fopen(path, "rb");
    if (!file) return false;
    std::uint32_t checksum = 2166136261u;
    std::array<std::uint8_t, 4096u> bytes {};
    std::size_t count = 0u;
    while ((count = std::fread(bytes.data(), 1u, bytes.size(), file)) != 0u) {
        for (std::size_t index = 0u; index < count; ++index) {
            checksum ^= bytes[index];
            checksum *= 16777619u;
        }
    }
    const bool readOk = std::feof(file) != 0;
    std::fclose(file);
    if (!readOk) return false;
    file = std::fopen(path, "ab");
    if (!file) return false;
    const bool wrote = writeU32(file, checksum);
    return s3g_thru_storage::closeFile(file,path,wrote);
}

bool replaceFileWithBackup(const char* temporary, const char* path)
{
    if (!temporary || !path) return false;
    std::array<char, kPersistencePathSize> backup {};
    const int length = std::snprintf(backup.data(), backup.size(), "%s.bak", path);
    if (length <= 0 || static_cast<std::size_t>(length) >= backup.size()) {
        return false;
    }
    const bool hadOriginal = access(path, F_OK) == 0;
    if(hadOriginal) {
        if(!s3g_thru_storage::rename(path,backup.data())
            ||!s3g_thru_storage::syncParent(path))return false;
    }
    if(s3g_thru_storage::rename(temporary,path))return s3g_thru_storage::syncParent(path);
    if(hadOriginal) {
        s3g_thru_storage::rename(backup.data(),path);
        s3g_thru_storage::syncParent(path);
    }
    return false;
}

bool writeF32(std::FILE* file, float value)
{
    static_assert(sizeof(float) == sizeof(std::uint32_t),
                  "clip storage requires 32-bit floats");
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &value, sizeof(bits));
    return writeU32(file, bits);
}

bool readF32(std::FILE* file, float& value)
{
    std::uint32_t bits = 0u;
    if (!readU32(file, bits)) return false;
    std::memcpy(&value, &bits, sizeof(value));
    return std::isfinite(value);
}

bool jsonNumber(const char* json, const char* key, float& result)
{
    if (!json || !key) return false;
    char clip[64] {};
    const int keyLength = std::snprintf(clip, sizeof(clip), "\"%s\"", key);
    if (keyLength <= 0 || keyLength >= static_cast<int>(sizeof(clip))) return false;
    const char* found = std::strstr(json, clip);
    if (!found) return false;
    found = std::strchr(found + keyLength, ':');
    if (!found) return false;
    char* end = nullptr;
    const float parsed = std::strtof(found + 1, &end);
    if (end == found + 1 || !std::isfinite(parsed)) return false;
    result = parsed;
    return true;
}

bool jsonUnsigned64(const char* json, const char* key, std::uint64_t& result)
{
    if (!json || !key) return false;
    char clip[64] {};
    const int keyLength = std::snprintf(clip, sizeof(clip), "\"%s\"", key);
    if (keyLength <= 0 || keyLength >= static_cast<int>(sizeof(clip))) return false;
    const char* found = std::strstr(json, clip);
    if (!found) return false;
    found = std::strchr(found + keyLength, ':');
    if (!found) return false;
    const char* number = found + 1;
    while (*number == ' ' || *number == '\t' || *number == '\r'
           || *number == '\n') ++number;
    if (*number == '-') return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long long parsed = std::strtoull(number, &end, 10);
    if (end == number || errno == ERANGE) return false;
    result = static_cast<std::uint64_t>(parsed);
    return true;
}

float softLimit(float sample)
{
    constexpr float knee = 0.90f;
    constexpr float limit = 0.999969f;
    const float magnitude = std::abs(sample);
    if (magnitude <= knee) return sample;
    const float headroom = limit - knee;
    const float over = magnitude - knee;
    const float shaped = knee + headroom * over / (over + headroom);
    return std::copysign(shaped, sample);
}

float ditherUniform(std::uint32_t& state)
{
    state ^= state << 13u;
    state ^= state >> 17u;
    state ^= state << 5u;
    return static_cast<float>(state >> 8u) * (1.0f / 16777216.0f);
}

int16_t toInt16(float sample, std::uint32_t& ditherState)
{
    const float bounded = clampValue(sample, -kOutputCeiling, kOutputCeiling);
    float scaled = bounded * 32767.0f;
    if (bounded != 0.0f) {
        scaled += ditherUniform(ditherState) - ditherUniform(ditherState);
    }
    const float ceilingCounts = std::round(kOutputCeiling * 32767.0f);
    scaled = clampValue(scaled, -ceilingCounts, ceilingCounts);
    return static_cast<int16_t>(clampValue(std::lrintf(scaled), -32768l, 32767l));
}

enum class AmpEnvelopeStage : std::uint8_t {
    idle = 0u,
    attack,
    decay,
    sustain,
    release,
};

struct PlaybackVoice {
    s3g_thru_sequence::Voice sequence;
    int bankSlot=-1,bankAsset=-1;
    float bankRate=1,bankLevel=1,bankStart=0,bankEnd=1,bankPan=0;
    bool bankEnded=false;
    int bankReverse=0,bankPlay=0;
    double bankPosition=0;
    std::array<float,2> bankLast {},bankTail {};
    std::size_t bankTailFrames=0;
    Engine engine;
    Engine::Controls stealControls {};
    int engineSlot=-1, assignedAlgorithm=-1;
    VoiceEntryVariation entryVariation {};
    float pressureTarget=0,pressureState=0,pressureBrakePhase=0;
    float panState=0,stealPan=0,stealTone=0,pressureToneMix=0,pressureToneCoefficient=1;
    std::array<float,2> pressureToneState {};
    bool pressureBrakeHeld=false;
    std::array<std::array<float, kBlockFrames>, kChannelCount> output {};
    std::array<float*, kChannelCount> outputPointers {};
    int note = -1;
    int sourcePad = -1;
    int part = 0;
    int velocity = 100;
    s3g_thru_material::VoiceSource material{}, materialTail{};
    bool midiExternal=false;
    bool sliceCached=false,sliceAudition=false,sliceAbsolute=false;
    int sliceCachedLane=-1;
    std::uint64_t sliceSourceRevision=0;
    float sliceLow=0,sliceHigh=1,sliceLead=0;
    int midiInput=-1,midiChannel=-1;
    float midiGain=1;
    std::array<float,3> midiTarget {},midiValue {};
    WindExpression windTarget=kNeutralWind,windValue=kNeutralWind;
    s3g_thru_bore::Gesture boreTarget=s3g_thru_bore::neutral,boreValue=s3g_thru_bore::neutral;
    float boreExcitation=0.f;
    bool borePressureRelease=false;
    std::size_t variantLane = 0u;
    std::array<std::uint32_t, kLaneCount> regionRevisions {};
    std::uint32_t age = 0u;
    float laneOffset = 0.0f;
    float cutLanePressure = 0.0f;
    float recordedStackPhase = 0.0f;
    float liveStackPhase = 0.0f;
    float envelope = 0.0f;
    float envelopeStageStart = 0.0f;
    float envelopeSustain = 1.0f;
    float stochasticListenLevel = 0;
    float gainState = 1.0f;
    float stealOutputGain = 1.0f;
    std::uint32_t envelopeStageFrames = 0u;
    std::uint32_t envelopeStageDuration = 0u;
    std::size_t stealFadeRemaining = 0u;
    AmpEnvelopeStage envelopeStage = AmpEnvelopeStage::idle;
    int clipNoteIndex = -1;
    std::uint32_t pulsarSeed = 0;
    bool active = false;
    bool held = false;
    bool clipOwned = false;
    bool recordedStackPhaseValid = false;
    bool liveStackPhaseValid = false;
    bool envelopeDurationSet = false;
    bool stealPending = false;
    bool panicRelease = false;
};

// Two preallocated banks let a fade transfer live DSP ownership without
// copying the large per-voice histories on the audio callback.
class PlaybackVoiceBank {
    using Storage=std::array<PlaybackVoice,kVoiceCount>;
    std::unique_ptr<Storage> values_;
public:
    PlaybackVoiceBank()=default;
    PlaybackVoiceBank(const PlaybackVoiceBank&)=delete;
    PlaybackVoiceBank& operator=(const PlaybackVoiceBank&)=delete;
    PlaybackVoiceBank(PlaybackVoiceBank&&) noexcept=default;
    PlaybackVoiceBank& operator=(PlaybackVoiceBank&&) noexcept=default;
    bool allocate(){if(!values_)values_.reset(new(std::nothrow) Storage {});return bool(values_);}
    void swap(PlaybackVoiceBank& other) noexcept {values_.swap(other.values_);}
    std::size_t size() const {return values_?kVoiceCount:0;}
    PlaybackVoice* data(){return values_?values_->data():nullptr;}
    const PlaybackVoice* data() const {return values_?values_->data():nullptr;}
    PlaybackVoice* begin(){return data();}
    PlaybackVoice* end(){auto* p=data();return p?p+kVoiceCount:p;}
    const PlaybackVoice* begin() const {return data();}
    const PlaybackVoice* end() const {const auto* p=data();return p?p+kVoiceCount:p;}
    PlaybackVoice& operator[](std::size_t i){return (*values_)[i];}
    const PlaybackVoice& operator[](std::size_t i) const {return (*values_)[i];}
};

struct AudioRoll {
    float* left = nullptr;
    float* right = nullptr;
    std::size_t frameCount = 0u;
    std::size_t readFrame = 0u;
    int note = -1;
    int sourcePad = -1;
    int clipNoteIndex = -1;
    int capturedSourceCount = 0;
    int part = 0;
    std::uint32_t age = 0u;
    float envelope = 0.0f;
    float target = 0.0f;
    float retriggerFromLeft = 0.0f;
    float retriggerFromRight = 0.0f;
    std::size_t retriggerFadeRemaining = 0u;
    bool active = false;
    bool held = false;
    bool clipOwned = false;
};

struct PlaybackEffectsState {
    // Shared dry/wet reference. Two samples support the causal cubic reader
    // without adding the transport's former fixed 7 ms to every note.
    static constexpr std::size_t kTapeReferenceDelayFrames = 2u;
    std::unique_ptr<float[]> effectDelayBuffer;
    std::size_t effectDelayCapacity = 0u;
    std::size_t effectDelayWrite = 0u;
    std::array<float, 2u> effectToneState {};
    s3g_daisy::ThruLoFi effectLoFi;
    s3g_daisy::ThruDrive effectDrive;
    s3g_daisy::ThruReverb reverb;
    s3g_daisy::ThruEffectOrder effectOrder {0,1,2,3,4,5};
    int effectOrderCode = 0;
    int effectOrderTransition = 0;
    float effectOrderPhase = 1.0f;
    float effectOrderStep = 1.0f;
    float effectControlSlew = 1.0f;
    float effectToneValue = 0.0f;
    float effectToneAlpha = 1.0f;
    float effectDriveValue = 0.0f;
    float effectFeedbackValue = 0.35f;
    float effectWidthValue = 1.0f;
    float effectMixValue = 0.0f;
    float effectCrossPanValue = -1.0f;
    float effectRotaryDepthValue = 0.7f;
    float effectRotaryMixValue = 0.0f;
    float effectRotaryCrossoverAlphaValue = 0.1f;
    float effectRotaryHornGainValue = 1.0f;
    float effectRotaryDrumGainValue = 1.0f;
    float effectRotarySpreadValue = 1.0f;
    float effectDelayCurrentFrames = 1.0f;
    float effectDelayFromFrames = 1.0f;
    float effectDelayToFrames = 1.0f;
    float effectDelayPendingFrames = 1.0f;
    std::size_t effectDelayTransitionFrames = 1u;
    std::size_t effectDelayTransitionRemaining = 0u;
    float effectMixSlew = 1.0f;
    std::unique_ptr<float[]> rotaryDelayBuffer;
    std::size_t rotaryDelayCapacity = 0u;
    std::size_t rotaryDelayWrite = 0u;
    float rotaryCrossoverState = 0.0f;
    float rotaryHornRateState = 0.8f;
    float rotaryDrumRateState = 0.656f;
    float rotaryHornSin = 0.0f;
    float rotaryHornCos = 1.0f;
    float rotaryDrumSin = 1.0f;
    float rotaryDrumCos = 0.0f;
    std::unique_ptr<float[]> tapeDelayBuffer;
    std::size_t tapeDelayCapacity = 0u;
    std::size_t tapeDelayWrite = 0u;
    std::array<float, 2u> tapeBandwidthState {};
    std::array<float, 2u> tapeHeadState {};
    std::array<float, 2u> tapeCrinkleLowState {};
    std::array<float, 2u> tapeHissLowState {};
    std::array<float, 2u> tapeHissHighpassState {};
    std::array<std::uint32_t, 2u> tapeNoiseState {
        0x54415045u, 0x48495353u
    };
    float tapeDriveValue = 0.10f;
    float tapeFormatValue = 0.0f;
    float tapeAgeValue = 0.0f;
    float tapeCrinkleValue = 0.0f;
    float tapeMechanicsValue = 0.05f;
    float tapeInertiaValue = 0.0f;
    float tapeInertiaSecondsValue = 0.05f;
    float tapeTransportSeconds = 0.05f;
    float tapeHissGainValue = 0.0002511886f;
    float tapeMixValue = 0.0f;
    float tapeBandwidthAlphaValue = 1.0f;
    float tapeStereoWidthValue = 1.0f;
    float tapeHeadAmountValue = 0.015f;
    float tapeSaturationBaseValue = 0.015f;
    float tapeHissAlphaValue = 1.0f;
    float tapeWowSin = 0.0f;
    float tapeWowCos = 1.0f;
    float tapeFlutterSin = 0.0f;
    float tapeFlutterCos = 1.0f;
    float tapeDrift = 0.0f;
    float tapeDriftTarget = 0.0f;
    std::size_t tapeDriftCountdown = 0u;
    std::uint32_t tapeDriftNoiseState = 0x574f5746u;
    std::size_t tapeCrinkleWait = 0u;
    std::size_t tapeCrinkleRemaining = 0u;
    std::size_t tapeCrinkleLength = 1u;
    float tapeCrinkleAmplitude = 0.0f;
    bool tapeCrinkleScheduled = false;
    float tapeTransportProgress = 0.0f;
    std::unique_ptr<float[]> rollStorage;
    std::array<AudioRoll, kRollCount> rolls {};
    std::size_t rollCapacityFrames = 0u;
    std::size_t rollHistoryWrite = 0u;
    std::size_t rollHistoryFrames = 0u;
    float rollFadeCoefficient = 1.0f;
};

constexpr auto kComposerDiscreteLocks=[](){std::array<bool,kLockParameterCount> out{};for(const auto& p:s3g_thru_midi::parameters)if(p.lock>=0&&p.lock<int(kLockParameterCount))out[p.lock]=out[p.lock]||p.integer;return out;}();
struct ThruInstance;
void captureComposerReadouts(ThruInstance&);

struct ThruInstance : PlaybackEffectsState {
    struct MidiView { int part=-1, id=-1; };
    struct MidiCcPickup {
        int id=-1,part=-2,last=-1,value=0;
        bool engaged=false;
    };
    std::array<MidiView,8> midiView {};
    std::size_t midiViewCount=0, midiFeedbackCursor=0;
    std::array<bool,s3g_thru_midi::count*5> midiWatched {};
    std::array<std::array<s3g_thru_midi::Decoder,16>,2> midiDecoders {};
    // Generic CC uses the first eight pickup slots. MNLT needs independent
    // pickup state for 64 controls on each of four parts, eight shared
    // Performance controls plus shared dual-mixer controls, so simultaneous
    // edits never reset one another's pickup.
    std::array<std::array<MidiCcPickup,274>,2> midiCcPickups {};
    int midiControlMode=0,midiCcChannel=9,midiCcBase=20,midiTakeover=0,midiControlPart=0;
    int e16Page=0,e16Pair=0;
    int e16NativePage=-1,e16NativeToken=0;
    std::uint64_t e16NativeLease=0;
    bool e16RemoteRequested=false,e16RemoteActive=false;
    std::uint64_t e16RemoteLease=0;
    std::uint32_t e16RemoteHeld=0,e16RemoteButtons=0;
    bool midiFeedbackInitialized=false;
    std::uint32_t midiFeedbackEpoch=1;
    std::uint32_t midiRevision=1;
    Engine engine;
    s3g_daisy::ThruWavesetWorker wavesetWorker;
    s3g_daisy::ThruSpectralWorker spectralWorker;
    std::atomic<std::uint32_t> spectralReadyMask{0},spectralPendingMask{0};
    std::size_t spectralNextLane=0;
    std::array<std::uint64_t, kLaneCount> wavesetSourceRevisions {1u,1u,1u,1u};
    std::atomic<std::uint32_t> wavesetReadyMask {0u}, wavesetPendingMask {0u};
    std::size_t wavesetNextLane = 0u;
    PlaybackVoiceBank voices;
    std::array<s3g_daisy::ThruStochasticPartMeter,4> stochasticPartMeters {};
    std::array<std::array<std::array<float,kBlockFrames>,2>,4> stochasticListenBus {};
    Engine::Controls controls;
    s3g_thru_names::Name projectTitle{};
    std::string loadedNamesJson;
    struct SplitPart { Engine::Controls controls; PartSettings settings; };
    std::array<SplitPart,4u> splitParts;
    std::array<s3g_daisy::ThruPartEffects,4u> splitInserts;
    Engine::Controls splitSingleControls;
    PartSettings splitSingleSettings;
    std::array<float,4> splitLanePreferences {-1,-1,-1,-1};
    std::array<float,4> splitLaneApplied {};
    bool splitEnabled = false, splitInitialized = false, sharedDual = false, quadMode = false, quadInitialized = false;
    s3g_thru_sequence::Pattern sequenceLive,sequencePlayback;
    s3g_thru_sequence::StripProcessor sequenceStripProcessor;
    s3g_thru_sequence::EventList sequenceEvents;
    s3g_thru_sequence::Step sequenceStepClipboard;
    bool sequenceClipboardReady=false;
    int sequenceStep=0,sequenceChild=0,sequenceEditStep=-1;
    double sequenceBeat=0;
    bool sequenceClockPrimed=false;
    // Base lane phase belongs to RATE/Swing. Warp continuity is disposable.
    std::array<double,4> sequenceBeatOffsets{},sequenceWarpOffsets{};
    s3g_thru_sequence::SharedWarp sequenceSharedWarp{};
    std::array<int,4> sequenceCursor{-1,-1,-1,-1};
    std::array<std::atomic<int>,4> sequencePublishedCursor{};
    std::array<std::uint64_t,4> sequenceEventCount{};
    struct SequenceWindowStart { std::int64_t tick=-1;float position=.5f; };
    std::array<std::array<SequenceWindowStart,8>,4> sequenceWindowStarts{};
    // Last actual onset, independent of which step the editor happens to hold.
    struct SequenceHitReadout {
        std::uint64_t serial=0,sourceRevision=0;
        int step=-1,child=0,slice=0,count=0;
        float position=0,low=0,high=0,note=60,velocity=100,duration=0;
    };
    std::array<SequenceHitReadout,4> sequenceLastHits{};
    std::array<std::uint64_t,32> sequencePadTimes{};
    std::array<int,32> sequencePadParts{};
    std::array<int,4> sequenceSteps{},sequenceChildren{};
    std::array<std::array<std::array<std::int64_t,8>,32>,4> sequenceLastEvent{};
    std::array<int,4> sequenceLastRate{-1,-1,-1,-1};
    std::array<s3g_thru_sequence::DirectionTraversal,4> sequenceDirections{};
    std::array<std::int64_t,4> sequenceEmittedTick{-1,-1,-1,-1};
    std::array<std::atomic<int>,4> sequenceRequestedRate{};
    std::array<bool,32> sequencePadConsumed{};
    std::array<bool,4> sequenceMuted{};
    int sequenceSendClock = 1;
    bool sequenceClockSending = false;
    double sequenceMidiPulsePhase = 0;
    struct SequenceMidiNote {
        std::uint64_t endFrame = 0;
        int channel = 0, pitch = 0;
        bool audition = false;
    };
    std::array<std::array<SequenceMidiNote,2>,4> sequenceMidiNotes{};
    // Two accepted note-ons per lane. A 13-bit event holds 1 + step * 128 + pitch.
    // Publish the pair together so a UI poll sees consecutive sends.
    std::array<std::atomic<std::uint32_t>,4> sequenceMidiHistory{};
    std::array<std::array<bool,s3g_thru_sequence::laneFields>,4> sequenceOverrides{};
    std::uint32_t sequencePads=0,sequenceRevision=0,sequenceOverflows=0;
    int sequenceUndoLane=-1,sequenceUndoStep=-1;
    int splitFocus = 0, midiPart = 0, lastNonSingleMode = 1;
    VoiceEngineSettings voiceEngineSettings;
    std::uint32_t voiceEngineRandom=0x56454e47u;
    struct EngineTraversal {int next=-1;std::uint8_t shuffle=0;};
    std::array<EngineTraversal,4> voiceEngineTraversal {};
    std::array<Engine::Controls,4u> splitClipControls;
    std::array<std::array<std::array<float,kBlockFrames>,2u>,4u> splitBus {};
    std::array<std::array<float,kBlockFrames>,2u> splitDelayInput {}, splitReverbInput {};
    std::array<std::array<float,kBlockFrames>,4u> splitFrameGain {};
    std::unique_ptr<float[]> splitRollHistory;
    std::array<std::size_t,4u> splitRollWrite {}, splitRollFrames {};
    std::array<float,4u> splitPolyGain {1.0f,1.0f,1.0f,1.0f};
    std::array<std::uint32_t,4u> splitVariationCounter {};
    std::array<int,4u> splitLastVariationLane {-1,-1,-1,-1};
    std::array<float,kBlockFrames> splitEnvelopePower[4u] {};
    float splitBlendState = 0.5f, splitCurveState = 1.0f;
    std::array<float,4u> splitLevelState {1.0f,1.0f,1.0f,1.0f}, splitDelayState {}, splitReverbState {};
    std::array<bool,kLockParameterCount> splitMixerOverrides {};
    std::array<float,4u> splitDuckGainState {1.0f,1.0f,1.0f,1.0f};
    std::array<std::uint32_t,4u> splitDuckHoldRemaining {};
    std::array<float,2u> splitDuckHpfInput {}, splitDuckHpfOutput {};
    float splitDuckEnvelope = 0.0f;
    int splitDuckKey = -1;
    std::unique_ptr<float[]> storage;
    std::unique_ptr<float[]> preparedClipStorage;
    std::size_t laneCapacityFrames = 0u;
    std::size_t planeCapacityFrames = 0u;
    float sampleRate = static_cast<float>(MOVE_SAMPLE_RATE);

    std::array<std::array<float, kBlockFrames>, kChannelCount> input {};
    std::array<std::array<float, kBlockFrames>, kChannelCount> output {};
    std::array<std::array<float, kBlockFrames>, kChannelCount> silentInput {};
    std::array<std::array<float, kBlockFrames>, 2u> monitorInput {};
    std::array<std::array<float, kBlockFrames>, 2u> voiceMix {};
    std::array<float, kBlockFrames> voiceEnvelopePower {};
    std::array<std::array<std::array<float,kBlockFrames>,2>,4> resonBus {};
    std::array<s3g_thru_reson::Density,4> resonDensity {};
    std::array<const float*, kChannelCount> inputPointers {};
    std::array<const float*, kChannelCount> silentInputPointers {};
    std::array<float*, kChannelCount> outputPointers {};
    s3g_daisy::ThruOutputLimiter outputLimiter;
    float limiterGain = 1.0f;
    std::array<std::uint32_t, 2u> ditherState {
        0x5333474cu, 0x54485255u
    };
    float programEnvelope = 0.0f;
    float programAttackCoefficient = 1.0f;
    float programReleaseCoefficient = 1.0f;
    float polyphonyGain = 1.0f;
    float polyphonyAttackCoefficient = 1.0f;
    float polyphonyReleaseCoefficient = 1.0f;
    bool polyphonyCompensation = true;

    std::array<int, 32u> padMappedNotes {};
    std::array<int, 32u> latchedPadNotes {};
    std::array<std::uint64_t, 32u> latchedPadDeadlines {};
    std::array<bool, 32u> ignorePadRelease {};
    std::uint32_t noteClock = 0u;
    int activeNote = -1;
    int rootNote = 60;
    int padOctave = 0;
    int pressureMode = 1;
    int holdReleaseMs = 0;
    int voiceMode = 0;
    struct HeldKey { int note=-1,velocity=100,pad=-1; std::uint32_t age=0; };
    std::array<std::array<HeldKey,288>,4> heldKeys {};
    bool shiftHeld = false;
    PadMode padMode = PadMode::keys;
    PadScale padScale = PadScale::chromatic;
    LaneVariation laneVariation = LaneVariation::manual;
    std::uint32_t variationCounter = 0u;
    int lastVariationLane = -1;
    float performanceLane = 0.0f;
    std::array<float, 544u> liveStackHoldPhases {};
    std::array<bool, 544u> liveStackHoldPhaseValid {};
    bool stackScanPaused = false;
    bool glitchBufferLocked = false;
    std::size_t selectedLane = 0u;
    int recordSource = 0;
    float recordGain = 1.0f;
    float monitorLevel = 0.0f;
    float outputGain = 1.0f;
    float previewLevel = 0.7f;
    int previewRoute = 0;
    float previewRouteState = 0.0f;
    float previewPartGainState = 1.0f;
    std::array<float,4u> splitMeter {};
    float monitorGainState = 0.0f;
    float previewLevelState = 0.7f;
    float gainControlSlew = 1.0f;
    std::array<float, 2u> lastVoiceMixSample {};
    std::array<float, 2u> lastPreviewSample {}, previewTransitionTail {};
    std::array<float, 2u> lastDirectPreviewSample {}, directPreviewTransitionTail {};
    std::array<std::array<float,kBlockFrames>,2u> directPreview {};
    std::size_t previewTransitionRemaining = 0u;
    std::array<float, 2u> sourceTransitionTail {};
    std::size_t sourceTransitionFrames = 1u;
    std::size_t sourceTransitionRemaining = 0u;
    float sampleTrimStart = 0.0f;
    float sampleTrimEnd = 1.0f;

    std::array<ClipSlot, kClipSlotCount> clipSlots {};
    SavedChainBanks chainBanks {};
    int chainBankIndex = 0, chainPlayBank = 0;
    int chainLaunchBank = -1, chainLaunchSlot = -1;
    SavedClipChain chainUndo {}, chainClipboard {};
    ClipChainEntry entryClipboard {};
    bool undoIsChain=false, chainClipboardValid=false, entryClipboardValid=false;
    int chainUndoBank=-1,chainUndoSlot=-1;
    std::array<char,40> chainUndoKey {};
    std::uint64_t chainUndoFrame=0;
    auto& playingChain() {return chainBanks[static_cast<std::size_t>(chainPlayBank)];}
    const auto& playingChain() const {return chainBanks[static_cast<std::size_t>(chainPlayBank)];}
    bool chainAdvanceRequested = false, chainLaunchingFirst = false;
    auto& clipChain() { return chainBanks[static_cast<std::size_t>(chainBankIndex)].entries; }
    const auto& clipChain() const { return chainBanks[static_cast<std::size_t>(chainBankIndex)].entries; }
    auto& currentChain() { return chainBanks[static_cast<std::size_t>(chainBankIndex)]; }
    const auto& currentChain() const { return chainBanks[static_cast<std::size_t>(chainBankIndex)]; }
    Engine::Controls clipControls;
    float clipOutputGain = 1.0f;
    double clipPositionMs = 0.0;
    double clipAbsolutePositionMs = 0.0;
    std::uint64_t pulsarClipCycle = 0;
    std::atomic<std::uint64_t> renderClockSamples { 0u };
    std::uint64_t clipRecordStartSample = 0u;
    std::array<int, 1056u> clipOpenNoteIndices {};
    std::array<double, 1056u> clipOpenNoteStarts {};
    std::array<std::uint32_t, 32u> clipLastPressureTimes {};
    std::array<float, 32u> clipLastPressureValues {};
    std::array<int, kClipCurveLaneCount> clipLastPointIndices {};
    std::uint16_t clipRecordStartNoteCount = 0u;
    std::uint16_t clipRecordStartPointCount = 0u;
    std::uint8_t clipRecordingTake = 0u;
    ClipRecordMode clipRecordMode = ClipRecordMode::replace;
    bool clipRecording = false;
    bool clipReplacing = true;
    bool clipFinishPending = false;
    bool clipNeedsStart = false;
    float tempoBpm = 120.0f;
    float tempoSwing = 0.5f;
    LaunchQuantize launchQuantize = LaunchQuantize::off;
    double transportBeats = 0.0;
    bool clipLaunchPending = false;
    std::size_t grainVoiceLimit = 8u;
    bool clipPlaying = false;
    bool chainEnabled = false;
    int chainPosition = 0;
    int chainRepeat = 0;
    int chainEditSlot = 0;
    int chainNextSlot = -1;
    std::uint32_t performanceRandom = 0x53334754u;
    std::uint64_t clipLaunchSerial=0;
    int activeClip = 0;
    int queuedClip = -1;
    bool activeClipOccupied = false;
    bool clipBankInitialized = false;
    ClipSlot undoClip {};
    int undoClipIndex = -1;
    bool undoAvailable = false;
    bool persistentStateDirty = false;
    std::uint32_t pendingCaptureSaveMask = 0u;
    std::uint32_t pendingRegionAnalysisMask = 0u;
    std::array<int, kLaneCount> pendingCaptureClips { -1, -1, -1, -1 };
    std::atomic<std::uint64_t> maximumRenderMicros { 0u };
    std::atomic<std::uint64_t> renderOverruns { 0u };
    std::atomic<float> limiterReductionDb { 0.0f };
    std::atomic<float> limiterMaximumReductionDb { 0.0f };

    std::unique_ptr<float[]> sampleStage;
    pthread_t sampleWorker {};
    pthread_mutex_t sampleWorkerMutex {};
    pthread_cond_t sampleWorkerCondition {};
    std::atomic<int> sampleWorkerRunning { 0 };
    std::atomic<int> sampleLoadState {
        static_cast<int>(SampleLoadState::idle)
    };
    std::atomic<int> clipPrepareState {
        static_cast<int>(ClipPrepareState::idle)
    };
    std::atomic<int> clipPrepareRequest { -1 };
    std::atomic<int> preparedClip { -1 };
    std::array<std::size_t, kLaneCount> preparedLaneFrames {};
    std::array<s3g_thru_material::Arrangement,kLaneCount> preparedMaterial{};
    std::array<float, kLaneCount> preparedLaneRates {};
    std::array<LaneSourceKind, kLaneCount> preparedLaneKinds {
        LaneSourceKind::empty, LaneSourceKind::empty,
        LaneSourceKind::empty, LaneSourceKind::empty
    };
    std::array<RegionMap, kLaneCount> activeRegions {};
    std::array<RegionMap, kLaneCount> preparedRegions {};
    std::array<std::unique_ptr<s3g_daisy::ThruWavesetBank>,kLaneCount> preparedWavesetBanks;
    std::array<std::unique_ptr<s3g_daisy::ThruSpectralBank>,kLaneCount> preparedSpectralBanks;
    RegionMap sampleStageRegions {};
    std::array<s3g_thru::SliceMap,kLaneCount> fileSliceMaps {}, preparedFileSlices {};
    s3g_thru::SliceMap sampleStageFileSlices {};
    std::array<WaveBins, kLaneCount> preparedWaveMinimum {};
    std::array<WaveBins, kLaneCount> preparedWaveMaximum {};
    WaveBins sampleStageWaveMinimum {};
    WaveBins sampleStageWaveMaximum {};
    std::array<std::uint32_t, kLaneCount> laneRegionRevisions {};
    std::array<std::array<char, kPersistencePathSize>, kLaneCount>
        preparedLanePaths {};
    std::array<std::array<char, 64u>, kLaneCount> preparedLaneLabels {};
    std::array<char, kPersistencePathSize> sampleRequestPath {}, sampleRequestFolder {};
    std::array<char, 96u> sampleLoadedName {};
    std::array<char, 128u> sampleLoadError {};
    int sampleRequestLane = 0;
    int sampleRequestClip = 0;
    struct {
        unsigned request = 0;
        int clip = -1, lane = 0;
        std::atomic<SampleLoadState> status{SampleLoadState::idle};
        std::array<char, 128u> error{};
    } materialFolderResult;
    bool sampleRequestFromClip = false;
    bool sampleRequestPreview = false;
    bool samplePreviewCancelled = false;
    int sampleApplyLane = 0;
    std::size_t sampleStageFrames = 0u;
    float sampleStageRate = static_cast<float>(MOVE_SAMPLE_RATE);
    std::size_t sampleCopyFrame = 0u;
    bool sampleRemovalRequested = false;
    std::size_t previewFrame = 0u;
    std::size_t previewEndFrame = 0u; // Zero means the full decoded source.
    std::size_t previewEdgeFrames = 0u;
    double samplePreviewLow = 0.0, samplePreviewHigh = 1.0;
    std::size_t previewFadeFrames = 1u;
    std::size_t voiceStealFadeFrames = 1u;
    std::size_t previewFadeInRemaining = 0u;
    std::size_t previewFadeOutRemaining = 0u;
    bool previewActive = false;
    bool previewStopRequested = false;
    bool sampleWorkerReady = false;
    bool sampleWorkerSignaled = false;
    std::array<std::array<char, 64u>, kLaneCount> laneSourceLabels {};
    std::array<std::array<char, kPersistencePathSize>, kLaneCount>
        currentLaneSourcePaths {};
    std::array<LaneSourceKind, kLaneCount> currentLaneSourceKinds {
        LaneSourceKind::empty, LaneSourceKind::empty,
        LaneSourceKind::empty, LaneSourceKind::empty
    };
    std::array<std::array<char, kPersistencePathSize>, kLaneCount>
        pendingClipSourcePaths {};
    std::uint32_t pendingClipSourceMask = 0u;

    #include "thru_synth.inc"

    ~ThruInstance() {
        releaseSequenceMidi();
        stopSequenceMidiClock();
        stopSynth();
        finishBankCapture();stopPatternFades();stopBackgroundWork();stopSampleWorker();wavesetWorker.stop();spectralWorker.stop();
        if(bankPool){for(auto& voice:voices)releaseBankVoice(voice);releaseBankIndices(bankAssets);releaseBankIndices(preparedBankAssets);if(bankUndoAsset>=0)bankUnpin(*bankPool,bankUndoAsset);}
    }

    std::array<WaveBins, kLaneCount> waveMinimum {};
    std::array<WaveBins, kLaneCount> waveMaximum {};
    std::uint32_t waveDirtyMask = 0u;
    bool waveTextDirty = false;
    std::array<char, kWaveTextSize> waveText {};
    std::array<char, 160u> lastError {};
    std::array<char, kPersistencePathSize> moduleDirectory {};
    std::uint32_t pendingClearMask = 0u;
    std::uint32_t recordingLaneMask = 0u;
    bool persistenceEnabled = false;
    bool persistenceRestored = false;
    std::uint64_t persistenceGeneration = 0u;
    std::uint64_t nextCaptureId = 1u;

#include "thru_sequence_slices.inc"
#include "thru_sequence_lfo.inc"
#include "thru_sequence.inc"
#include "thru_sequence_sound_locks.inc"
#include "thru_sequence_generate.inc"
#include "thru_sequence_types.inc"
#include "thru_output_mixer.inc"
#include "thru_sequence_type_storage.inc"
#include "thru_layers.inc"
#include "thru_bank.inc"
#include "thru_midi_notes.inc"
#include "thru_midi_mailbox.inc"
#include "thru_midi_custom.inc"
    bool materialMode = false;
#include "thru_material.inc"
#include "thru_background.inc"
#include "thru_slices.inc"
#include "thru_projects.inc"
#include "thru_naming.inc"
#include "thru_composer.inc"
#include "thru_timing.inc"
#include "thru_split.inc"
#include "thru_voice_engines.inc"
#include "thru_gestures.inc"
#include "thru_stack_paths.inc"
#include "thru_capture.inc"
#include "thru_spectral.inc"
#include "thru_pulsar_recall.inc"
#include "thru_pattern_fades.inc"
#include "thru_chain_banks.inc"
#include "thru_clipboard.inc"
#include "thru_chain_performance.inc"

    bool prepare(const char* moduleDir, bool renderOnly = false)
    {
        if(!voices.allocate()){setError("Cannot allocate playback voice bank");return false;}
        const int hostRate = g_host && g_host->sample_rate > 0
            ? g_host->sample_rate : MOVE_SAMPLE_RATE;
        sampleRate = static_cast<float>(hostRate);
        fadeLookahead.prepare(sampleRate);
        fadeLookahead.setEnabled(patternLookahead!=0,true);
        for(auto& memory:liveMemories)if(!memory.prepare(hostRate)){setError("Live Memory allocation failed");return false;}
        laneCapacityFrames = static_cast<std::size_t>(hostRate) * kLaneSeconds;
        planeCapacityFrames = laneCapacityFrames * Engine::kLaneChannels;
        const std::size_t totalFloats = planeCapacityFrames * kChannelCount;
        try {if(!bankPool)bankPool=std::make_shared<BankPool>();}
        catch(...) {setError("Cannot allocate Bank sample pool");return false;}
        bankRecordAudio.reset(new(std::nothrow) float[laneCapacityFrames*2]);
        if(!bankRecordAudio){setError("Cannot allocate Bank capture buffer");return false;}
        storage.reset(new (std::nothrow) float[totalFloats] {});
        preparedClipStorage.reset(new (std::nothrow) float[totalFloats] {});
        sampleStage.reset(new (std::nothrow) float[planeCapacityFrames] {});
        partCaptureStorage.reset(new (std::nothrow) float[planeCapacityFrames] {});
        effectDelayCapacity = static_cast<std::size_t>(hostRate) + 1u;
        effectDelayBuffer.reset(new (std::nothrow)
            float[effectDelayCapacity * 2u] {});
        rotaryDelayCapacity = static_cast<std::size_t>(std::ceil(
            hostRate * 0.025f)) + 2u;
        rotaryDelayBuffer.reset(new (std::nothrow)
            float[rotaryDelayCapacity * 2u] {});
        // The ordinary tape path uses only a few milliseconds. The larger
        // rolling buffer is reserved for the optional transport-inertia
        // gesture, whose longest stop/start ramp is four seconds.
        tapeDelayCapacity = static_cast<std::size_t>(std::ceil(
            hostRate * 2.10f)) + 4u;
        tapeDelayBuffer.reset(new (std::nothrow)
            float[tapeDelayCapacity * 2u] {});
        rollCapacityFrames = static_cast<std::size_t>(std::ceil(
            sampleRate * kMaximumRollSeconds)) + kBlockFrames;
        rollStorage.reset(new (std::nothrow) float[
            (kRollCount + 1u) * 2u * rollCapacityFrames] {});
        splitRollHistory.reset(new (std::nothrow) float[8u * rollCapacityFrames] {});
        if (!splitRollHistory || !storage || !preparedClipStorage || !sampleStage || !partCaptureStorage
            || !effectDelayBuffer || !rotaryDelayBuffer || !tapeDelayBuffer
            || !rollStorage
            || !reverb.prepare(sampleRate)
            || !outputLimiter.prepare(sampleRate, kOutputCeiling)) {
            setError("Unable to allocate active and prepared sample banks");
            return false;
        }
        if(!partRecorder.prepare(sampleRate,partCaptureStorage.get(),partCaptureStorage.get(),
            partCaptureStorage.get(),partCaptureStorage.get(),planeCapacityFrames)) return false;
        for (std::size_t index = 0u; index < rolls.size(); ++index) {
            const std::size_t offset = (index + 1u) * 2u
                * rollCapacityFrames;
            rolls[index].left = rollStorage.get() + offset;
            rolls[index].right = rolls[index].left + rollCapacityFrames;
        }
        if (!engine.prepare(sampleRate,
                            storage.get() + planeCapacityFrames * 0u,
                            storage.get() + planeCapacityFrames * 1u,
                            storage.get() + planeCapacityFrames * 2u,
                            storage.get() + planeCapacityFrames * 3u,
                            planeCapacityFrames)) {
            setError("Sample Motion engine preparation failed");
            return false;
        }
        controls.mix = 1.0f;
        controls.join = 1.0f;
        controls.lanePath = Engine::LanePath::triangle;
        controls.recordInputGain = 1.0f;
        for (auto& label : laneSourceLabels) {
            std::snprintf(label.data(), label.size(), "EMPTY");
        }
        padMappedNotes.fill(-1);
        latchedPadNotes.fill(-1);
        latchedPadDeadlines.fill(0u);
        ignorePadRelease.fill(false);
        clipOpenNoteIndices.fill(-1);
        clipLastPressureTimes.fill(0xffffffffu);
        clipLastPressureValues.fill(-1.0f);
        clipLastPointIndices.fill(-1);
        clipControls = controls;
        clipOutputGain = outputGain;
        rollFadeCoefficient = 1.0f
            - std::exp(-1.0f / (sampleRate * 0.003f));
        gainControlSlew = 1.0f
            - std::exp(-1.0f / (sampleRate * 0.005f));
        sourceTransitionFrames = std::max<std::size_t>(1u,
            static_cast<std::size_t>(std::lround(sampleRate * 0.005f)));
        previewFadeFrames = std::max<std::size_t>(1u,
            static_cast<std::size_t>(std::lround(sampleRate * 0.003f)));
        voiceStealFadeFrames = std::max<std::size_t>(1u,
            static_cast<std::size_t>(std::lround(sampleRate * 0.005f)));
        if(!layersRack.prepare(sampleRate))return false;
        for (auto& insert : splitInserts) if (!insert.prepare(sampleRate)) return false;
        effectLoFi.prepare(sampleRate);
        effectDrive.reset();
        effectOrderStep = 1.0f / (sampleRate * 0.020f);
        effectControlSlew = 1.0f
            - std::exp(-1.0f / (sampleRate * 0.005f));
        effectMixSlew = 1.0f
            - std::exp(-1.0f / (sampleRate * 0.012f));
        effectDelayTransitionFrames = std::max<std::size_t>(1u,
            static_cast<std::size_t>(std::lround(sampleRate * 0.010f)));
        effectDelayCurrentFrames = sampleRate
            * controls.effectDelayMs * 0.001f;
        effectDelayFromFrames = effectDelayCurrentFrames;
        effectDelayToFrames = effectDelayCurrentFrames;
        effectDelayPendingFrames = effectDelayCurrentFrames;
        effectRotaryCrossoverAlphaValue = 1.0f - std::exp(
            -6.28318530718f * 800.0f / sampleRate);
        programAttackCoefficient = 1.0f
            - std::exp(-1.0f / (sampleRate * 0.010f));
        programReleaseCoefficient = 1.0f
            - std::exp(-1.0f / (sampleRate * 0.180f));
        for(auto& compressor:resonDensity)compressor.prepare(sampleRate);
        polyphonyAttackCoefficient = 1.0f
            - std::exp(-1.0f / (sampleRate * 0.002f));
        polyphonyReleaseCoefficient = 1.0f
            - std::exp(-1.0f / (sampleRate * 0.080f));
        for (std::size_t channel = 0u; channel < kChannelCount; ++channel) {
            inputPointers[channel] = input[channel].data();
            silentInputPointers[channel] = silentInput[channel].data();
            outputPointers[channel] = output[channel].data();
        }
        initializeSplitState();
        if (moduleDir && moduleDir[0] != '\0'
            && std::strlen(moduleDir) + 32u < moduleDirectory.size()) {
            std::snprintf(moduleDirectory.data(), moduleDirectory.size(), "%s", moduleDir);
            std::snprintf(moduleRootDirectory.data(),moduleRootDirectory.size(),"%s",moduleDir);
            selectProjectDataDirectory();
            persistenceEnabled = true;
            std::array<char, kPersistencePathSize> capturesDirectory {};
            if (persistencePath("captures", capturesDirectory.data(),
                                capturesDirectory.size())) {
                const bool created=mkdir(capturesDirectory.data(),0700)==0;
                if ((!created&&errno!=EEXIST)
                    ||(created&&!s3g_thru_storage::syncParent(capturesDirectory.data()))) {
                    persistenceEnabled = false;
                    setError("Unable to create the capture directory");
                }
            }
            loadPersistentState();
            reserveCaptureIds();
        }
        customFactory=s3g_thru_custom_midi::nanoProfile();loadCustomMidiMaps();currentCustomProfile();
        if (!clipBankInitialized) captureActiveClip(false);
        effectOrderCode = controls.effectOrder;
        effectOrder = s3g_daisy::decodeEffectOrder(effectOrderCode);
        clipControls = controls;
        clipOutputGain = outputGain;
        for (auto& voice : voices) {
            voice.part = partForVoiceSlot(&voice - voices.data());
            if (!voice.engine.prepare(sampleRate,
                                      storage.get() + planeCapacityFrames * 0u,
                                      storage.get() + planeCapacityFrames * 1u,
                                      storage.get() + planeCapacityFrames * 2u,
                                      storage.get() + planeCapacityFrames * 3u,
                                      planeCapacityFrames)) {
                setError("Playback voice preparation failed");
                return false;
            }
            for (std::size_t channel = 0u; channel < kChannelCount; ++channel) {
                voice.outputPointers[channel] = voice.output[channel].data();
            }
            for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
                if (engine.laneLoaded(lane) && voiceOwnsLane(voice, lane)) {
                    voice.engine.adoptLane(
                        lane, engine.laneFrames(lane), engine.laneSampleRate(lane));
                }
            }
            voice.engine.stopPlayback();
        }
        if (!renderOnly && !wavesetWorker.prepare(laneCapacityFrames)) {
            setError("Unable to start Wavesets analysis worker");
            return false;
        }
        if(!renderOnly && !spectralWorker.prepare(laneCapacityFrames)){setError("Spectral worker could not start");return false;}
        if(renderOnly) {
            patternRenderOnly=true;
            storage.reset();preparedClipStorage.reset();sampleStage.reset();partCaptureStorage.reset();
            engine=Engine{};for(auto& voice:voices)voice.engine=Engine{};
            return true;
        }
        if(!prepareSynth() && g_host && g_host->log)g_host->log("s3g Thru synthesis worker unavailable");
        sampleWorkerReady = startSampleWorker();
        if (!sampleWorkerReady && g_host && g_host->log) {
            g_host->log("s3g Thru sample-library worker unavailable");
        }
        if (!startBackgroundWork()) {
            setError("Unable to start background save/analysis worker");
            return false;
        }
        if(!preparePatternFades()) {setError("Pattern transition renderer unavailable");return false;}
        if(bankMode){queuedClip=activeClip;requestClipPreparation(activeClip);}
        rebuildWaveText();
        return true;
    }

    void setError(const char* message)
    {
        std::snprintf(lastError.data(), lastError.size(), "%s", message ? message : "");
    }

    void updateLimiterTelemetry(float minimumGain)
    {
        const float reductionDb = limiterGain < 0.999999f
            ? -20.0f * std::log10(std::max(limiterGain, 1.0e-9f)) : 0.0f;
        const float maximumReductionDb = minimumGain < 0.999999f
            ? -20.0f * std::log10(std::max(minimumGain, 1.0e-9f)) : 0.0f;
        limiterReductionDb.store(reductionDb, std::memory_order_relaxed);
        float maximum = limiterMaximumReductionDb.load(
            std::memory_order_relaxed);
        while (maximumReductionDb > maximum
               && !limiterMaximumReductionDb.compare_exchange_weak(
                   maximum, maximumReductionDb, std::memory_order_relaxed,
                   std::memory_order_relaxed)) {
        }
    }

    void processOutputLimiter(float inputLeft,
                              float inputRight,
                              float& outputLeft,
                              float& outputRight)
    {
        outputLimiter.process(inputLeft, inputRight, outputLeft, outputRight);
        limiterGain = outputLimiter.gain();
    }

    void processProgramBus(float inputLeft,
                           float inputRight,
                           float& outputLeft,
                           float& outputRight)
    {
        const float peak = std::max(
            std::fabs(inputLeft), std::fabs(inputRight));
        const float coefficient = peak > programEnvelope
            ? programAttackCoefficient : programReleaseCoefficient;
        programEnvelope += (peak - programEnvelope) * coefficient;
        programEnvelope = std::max(0.0f, programEnvelope);

        // A light stereo-linked 2:1 compressor replaces the former fixed
        // -6 dB pad. Below the -12 dBFS threshold, +3 dB of makeup restores
        // detail; above it, the square-root gain law raises density while
        // leaving transient containment to the lookahead output limiter.
        const float compressorGain = programEnvelope
                > kProgramCompressorThreshold
            ? std::sqrt(kProgramCompressorThreshold / programEnvelope)
            : 1.0f;
        const float gain = compressorGain * kProgramMakeupGain;
        outputLeft = inputLeft * gain;
        outputRight = inputRight * gain;
    }

    float readRotaryDelay(const float* buffer, float delayFrames) const
    {
        return s3g_daisy::readRotaryDelaySample(
            buffer, rotaryDelayCapacity, rotaryDelayWrite, delayFrames);
    }

    float readTapeDelay(std::size_t channel, float delayFrames) const
    {
        if (!tapeDelayBuffer || tapeDelayCapacity < 4u) return 0.0f;
        const float bounded = clampValue(
            delayFrames, 2.0f, static_cast<float>(tapeDelayCapacity - 3u));
        float position = static_cast<float>(tapeDelayWrite) - bounded;
        while (position < 0.0f) {
            position += static_cast<float>(tapeDelayCapacity);
        }
        const std::size_t one = static_cast<std::size_t>(position)
            % tapeDelayCapacity;
        const std::size_t zero = (one + tapeDelayCapacity - 1u)
            % tapeDelayCapacity;
        const std::size_t two = (one + 1u) % tapeDelayCapacity;
        const std::size_t three = (one + 2u) % tapeDelayCapacity;
        const float fraction = position
            - std::floor(position);
        const float* buffer = tapeDelayBuffer.get()
            + channel * tapeDelayCapacity;
        const float c0 = buffer[one];
        const float c1 = 0.5f * (buffer[two] - buffer[zero]);
        const float c2 = buffer[zero] - 2.5f * buffer[one]
            + 2.0f * buffer[two] - 0.5f * buffer[three];
        const float c3 = 0.5f * (buffer[three] - buffer[zero])
            + 1.5f * (buffer[one] - buffer[two]);
        return ((c3 * fraction + c2) * fraction + c1) * fraction + c0;
    }

    static float tapeNoise(std::uint32_t& state)
    {
        state ^= state << 13u;
        state ^= state >> 17u;
        state ^= state << 5u;
        return static_cast<float>(state & 0x00ffffffu)
                * (2.0f / 16777215.0f)
            - 1.0f;
    }

    float readEffectDelay(std::size_t channel, float delayFrames) const
    {
        if (!effectDelayBuffer || effectDelayCapacity < 2u) return 0.0f;
        const float bounded = clampValue(
            delayFrames, 1.0f, static_cast<float>(effectDelayCapacity - 1u));
        float position = static_cast<float>(effectDelayWrite) - bounded;
        while (position < 0.0f) {
            position += static_cast<float>(effectDelayCapacity);
        }
        const std::size_t raw = static_cast<std::size_t>(position);
        const std::size_t first = raw % effectDelayCapacity;
        const std::size_t second = (first + 1u) % effectDelayCapacity;
        const float fraction = position - static_cast<float>(raw);
        const float* buffer = effectDelayBuffer.get()
            + channel * effectDelayCapacity;
        return buffer[first] + (buffer[second] - buffer[first]) * fraction;
    }

    void processEffects(std::size_t frames, const Engine::Controls& fx)
    {
        if (!effectDelayBuffer || effectDelayCapacity < 2u
            || !rotaryDelayBuffer || rotaryDelayCapacity < 2u
            || !tapeDelayBuffer || tapeDelayCapacity < 4u) return;
        const float targetTone = clampValue(fx.effectTone, -1.0f, 1.0f);
        const float targetCutoff = targetTone < 0.0f
            ? 18000.0f * std::pow(80.0f / 18000.0f, -targetTone)
            : 20.0f * std::pow(8000.0f / 20.0f, targetTone);
        const float targetToneAlpha = 1.0f - std::exp(-6.28318530718f
            * clampValue(targetCutoff, 20.0f, sampleRate * 0.45f)
                / sampleRate);
        const float targetDrive
            = clampValue(fx.effectDrive, 0.0f, 1.0f) * 12.0f;
        const float bitsAmount = clampValue(fx.effectBits, 0.0f, 1.0f);
        const std::size_t holdFrames = static_cast<std::size_t>(clampValue(
            std::round(fx.effectRate), 1.0f, 16.0f));
        effectLoFi.request(bitsAmount, holdFrames);
        const float requestedDelayFrames = clampValue(sampleRate
                * clampValue(fx.effectDelayMs, 1.0f, 750.0f) * 0.001f,
            1.0f, static_cast<float>(effectDelayCapacity - 1u));
        // An active delay-tap crossfade cannot be collapsed into one
        // interpolated tap without changing the sample currently heard.
        // Keep it intact and queue the newest automation target instead.
        effectDelayPendingFrames = requestedDelayFrames;
        if (effectDelayTransitionRemaining == 0u
            && std::abs(effectDelayPendingFrames
                - effectDelayCurrentFrames) >= 0.5f) {
            effectDelayFromFrames = effectDelayCurrentFrames;
            effectDelayToFrames = effectDelayPendingFrames;
            effectDelayTransitionRemaining = effectDelayTransitionFrames;
        }
        const float targetFeedback
            = clampValue(fx.effectFeedback, 0.0f, 0.9f);
        const float targetWidth = clampValue(fx.effectWidth, 0.0f, 1.0f);
        const float targetMix = clampValue(fx.effectMix, 0.0f, 1.0f);
        const float targetCrossPan
            = clampValue(fx.effectCrossPan, -1.0f, 1.0f);
        const float targetRotaryDepth
            = clampValue(fx.effectRotaryDepth, 0.0f, 1.0f);
        const float targetRotaryMix
            = clampValue(fx.effectRotaryMix, 0.0f, 1.0f);
        const float rotaryTargetRate = clampValue(
            fx.effectRotaryRateHz, 0.0f, 8.0f);
        const float rampSeconds = clampValue(
            fx.effectRotaryRampMs, 50.0f, 8000.0f) * 0.001f;
        const float hornRateSlew = 1.0f - std::exp(
            -static_cast<float>(frames) / (sampleRate * rampSeconds));
        const float drumRateSlew = 1.0f - std::exp(
            -static_cast<float>(frames) / (sampleRate * rampSeconds * 1.6f));
        const float drumTargetRate = rotaryTargetRate * 0.82f;
        rotaryHornRateState += (rotaryTargetRate - rotaryHornRateState)
            * hornRateSlew;
        rotaryDrumRateState += (drumTargetRate - rotaryDrumRateState)
            * drumRateSlew;
        if (std::abs(rotaryTargetRate - rotaryHornRateState) < 1.0e-4f) {
            rotaryHornRateState = rotaryTargetRate;
        }
        if (std::abs(drumTargetRate - rotaryDrumRateState) < 1.0e-4f) {
            rotaryDrumRateState = drumTargetRate;
        }
        constexpr float kTwoPi = 6.28318530718f;
        const float hornDelta = kTwoPi * rotaryHornRateState / sampleRate;
        const float drumDelta = kTwoPi * rotaryDrumRateState / sampleRate;
        const float hornDeltaSin = std::sin(hornDelta);
        const float hornDeltaCos = std::cos(hornDelta);
        const float drumDeltaSin = std::sin(drumDelta);
        const float drumDeltaCos = std::cos(drumDelta);
        const float targetRotaryCrossover = clampValue(
            fx.effectRotaryCrossoverHz, 250.0f,
            std::min(2000.0f, sampleRate * 0.2f));
        const float targetRotaryBalance = clampValue(
            fx.effectRotaryBalance, -1.0f, 1.0f);
        const float targetRotaryCrossoverAlpha = 1.0f - std::exp(
            -kTwoPi * targetRotaryCrossover / sampleRate);
        const float targetRotaryHornGain
            = std::sqrt(1.0f + targetRotaryBalance);
        const float targetRotaryDrumGain
            = std::sqrt(1.0f - targetRotaryBalance);
        const float targetRotarySpread = clampValue(
            fx.effectRotarySpread, 0.0f, 1.0f);
        const float targetTapeFormat = static_cast<float>(
            clampValue(fx.effectTapeFormat, 0, 4));
        const float tapeFormatSlew = 1.0f
            - std::exp(-1.0f / (sampleRate * 0.020f));
        constexpr float tapeCutoffs[5u] {
            21000.0f, 19000.0f, 16500.0f, 13000.0f, 9000.0f
        };
        constexpr float tapeWidths[5u] {
            1.0f, 0.985f, 0.955f, 0.90f, 0.80f
        };
        constexpr float tapeHeadAmounts[5u] {
            0.015f, 0.020f, 0.030f, 0.045f, 0.065f
        };
        constexpr float tapeSaturationBases[5u] {
            0.015f, 0.025f, 0.040f, 0.065f, 0.10f
        };
        constexpr float tapeHissCutoffs[5u] {
            19000.0f, 17500.0f, 15500.0f, 12500.0f, 9000.0f
        };
        constexpr float agedTapeCutoffs[5u] {
            8500.0f, 7600.0f, 6500.0f, 5200.0f, 3800.0f
        };
        const float formatForCoefficients = clampValue(
            tapeFormatValue, 0.0f, 4.0f);
        const int formatLow = static_cast<int>(
            std::floor(formatForCoefficients));
        const int formatHigh = std::min(4, formatLow + 1);
        const float formatMix = formatForCoefficients
            - static_cast<float>(formatLow);
        const auto formatValue = [&](const float* values) {
            return values[formatLow]
                + (values[formatHigh] - values[formatLow]) * formatMix;
        };
        const float targetTapeDrive = clampValue(
            fx.effectTapeDrive, 0.0f, 1.0f);
        const float targetTapeAge = clampValue(
            fx.effectTapeAge, 0.0f, 1.0f);
        const float targetTapeCrinkle = clampValue(
            fx.effectTapeCrinkle, 0.0f, 1.0f);
        const float targetTapeMechanics = clampValue(
            fx.effectTapeMechanics, 0.0f, 1.0f);
        const float targetTapeInertia = clampValue(
            fx.effectTapeInertia, 0.0f, 1.0f);
        const float hissDb = clampValue(
            fx.effectTapeHissDb, -84.0f, -54.0f);
        // The bottom HISS detent is a genuine noise-free state rather than
        // merely a very quiet noise floor.
        const float targetTapeHissGain = hissDb <= -83.5f ? 0.0f
            : std::sqrt(3.0f) * std::pow(10.0f, hissDb / 20.0f);
        const float targetTapeMix = clampValue(
            fx.effectTapeMix, 0.0f, 1.0f);
        const float ageCurve = targetTapeAge
            * std::sqrt(targetTapeAge);
        const float formatTapeCutoff = formatValue(tapeCutoffs);
        const float formatAgedCutoff = formatValue(agedTapeCutoffs);
        const float tapeCutoff = formatTapeCutoff * std::pow(
            formatAgedCutoff / formatTapeCutoff,
            ageCurve);
        const float targetTapeBandwidthAlpha = 1.0f - std::exp(
            -kTwoPi * std::min(tapeCutoff, sampleRate * 0.45f)
                / sampleRate);
        const float tapeHissCutoff = formatValue(tapeHissCutoffs)
            * std::pow(0.55f, ageCurve);
        const float targetTapeHissAlpha = 1.0f - std::exp(
            -kTwoPi * std::min(tapeHissCutoff, sampleRate * 0.45f)
                / sampleRate);
        const float targetTapeWidth = formatValue(tapeWidths)
            * (1.0f - 0.18f * ageCurve);
        const float targetTapeHeadAmount = formatValue(tapeHeadAmounts)
            + 0.08f * ageCurve;
        const float targetTapeSaturationBase
            = formatValue(tapeSaturationBases) + 0.22f * ageCurve;
        const float tapeHeadAlpha = 1.0f - std::exp(
            -kTwoPi * 85.0f / sampleRate);
        const float tapeHissHighpassAlpha = 1.0f - std::exp(
            -kTwoPi * 650.0f / sampleRate);
        const float tapeDriftAlpha = 1.0f - std::exp(
            -1.0f / (sampleRate * 0.22f));
        // Mechanics changes severity much more than speed. Format supplies a
        // small physical baseline, while the drift source prevents an LFO-like
        // repeating motion.
        const float wowRate = 0.14f + 0.26f * targetTapeMechanics
            + 0.025f * formatForCoefficients;
        const float flutterRate = 5.5f + 3.0f * targetTapeMechanics
            + 0.75f * formatForCoefficients;
        const float wowDelta = kTwoPi * wowRate / sampleRate;
        const float flutterDelta = kTwoPi * flutterRate / sampleRate;
        const float wowDeltaSin = std::sin(wowDelta);
        const float wowDeltaCos = std::cos(wowDelta);
        const float flutterDeltaSin = std::sin(flutterDelta);
        const float flutterDeltaCos = std::cos(flutterDelta);
        const bool tapeTransportPaused = stackScanPaused
            || (clipPlaying && clipControls.laneScanPaused);
        const float targetTapeInertiaSeconds = targetTapeInertia > 1.0e-4f
            ? 0.05f * std::pow(80.0f, targetTapeInertia) : 0.05f;
        reverb.beginBlock(fx.effectReverbAlgorithm, fx.effectReverbDecay,
            fx.effectReverbPre, fx.effectReverbDamp, fx.effectReverbDiff,
            fx.effectReverbMod, fx.effectReverbWidth, fx.effectReverbMix);
        float* rotaryLow = rotaryDelayBuffer.get();
        float* rotaryHigh = rotaryLow + rotaryDelayCapacity;
        const auto colorBlock = [&](std::array<float, 2u>& signal) {
            float colored[2u] {};
            for (std::size_t channel = 0u; channel < 2u; ++channel) {
                const float inputSample = signal[channel];
                effectToneState[channel] += effectToneAlpha
                    * (inputSample - effectToneState[channel]);
                const float low = effectToneState[channel];
                const float high = inputSample - low;
                float sample = effectToneValue < 0.0f
                    ? inputSample + (low - inputSample) * -effectToneValue
                    : inputSample + (high - inputSample) * effectToneValue;
                colored[channel] = sample;
            }
            signal = effectDrive.process({colored[0u], colored[1u]}, effectDriveValue);
        };
        std::size_t routingFrame = 0u;
        const auto delayBlock = [&](std::array<float, 2u>& signal) {
            float delayMix = 1.0f;
            if (effectDelayTransitionRemaining != 0u) {
                delayMix = 1.0f
                    - static_cast<float>(effectDelayTransitionRemaining)
                        / static_cast<float>(effectDelayTransitionFrames);
                delayMix = delayMix * delayMix * (3.0f - 2.0f * delayMix);
            }
            float delayed[2u] {};
            for (std::size_t channel = 0u; channel < 2u; ++channel) {
                if (effectDelayTransitionRemaining == 0u) {
                    delayed[channel] = readEffectDelay(
                        channel, effectDelayCurrentFrames);
                } else {
                    const float from = readEffectDelay(
                        channel, effectDelayFromFrames);
                    const float to = readEffectDelay(
                        channel, effectDelayToFrames);
                    delayed[channel] = from + (to - from) * delayMix;
                }
            }
            float postDelay[2u] {};
            for (std::size_t channel = 0u; channel < 2u; ++channel) {
                const float feedbackSample = delayed[channel]
                        * (1.0f - effectWidthValue)
                    + delayed[1u - channel] * effectWidthValue;
                effectDelayBuffer[channel * effectDelayCapacity
                    + effectDelayWrite] = softLimit(
                        (splitEnabled ? splitDelayInput[channel][routingFrame] : signal[channel])
                            + feedbackSample * effectFeedbackValue);
                postDelay[channel] = splitEnabled
                    ? signal[channel] + delayed[channel] * effectMixValue
                    : signal[channel] + (delayed[channel] - signal[channel]) * effectMixValue;
            }
            effectDelayWrite = (effectDelayWrite + 1u) % effectDelayCapacity;
            if (effectDelayTransitionRemaining != 0u
                && --effectDelayTransitionRemaining == 0u) {
                effectDelayCurrentFrames = effectDelayToFrames;
                effectDelayFromFrames = effectDelayToFrames;
                if (std::abs(effectDelayPendingFrames
                        - effectDelayCurrentFrames) >= 0.5f) {
                    effectDelayToFrames = effectDelayPendingFrames;
                    effectDelayTransitionRemaining
                        = effectDelayTransitionFrames;
                }
            }

            signal = {postDelay[0u], postDelay[1u]};
        };
        const auto stereoBlock = [&](std::array<float, 2u>& signal) {
            const float mono = (signal[0u] + signal[1u]) * 0.5f;
            float stereo[2u] {};
            if (effectCrossPanValue <= 0.0f) {
                const float collapse = effectCrossPanValue + 1.0f;
                stereo[0u] = signal[0u]
                    + (mono - signal[0u]) * collapse;
                stereo[1u] = signal[1u]
                    + (mono - signal[1u]) * collapse;
            } else {
                stereo[0u] = mono + (signal[1u] - mono)
                    * effectCrossPanValue;
                stereo[1u] = mono + (signal[0u] - mono)
                    * effectCrossPanValue;
            }

            const float rotaryInput = (stereo[0u] + stereo[1u]) * 0.5f;
            const float rotarySide = (stereo[0u] - stereo[1u]) * 0.5f;
            rotaryCrossoverState += effectRotaryCrossoverAlphaValue
                * (rotaryInput - rotaryCrossoverState);
            rotaryLow[rotaryDelayWrite] = rotaryCrossoverState;
            rotaryHigh[rotaryDelayWrite] = rotaryInput - rotaryCrossoverState;

            if (effectRotaryMixValue > 1.0e-5f) {
                const float rotaryDepth = effectRotaryDepthValue;
                const float hornModulation = sampleRate * 0.00085f
                    * rotaryDepth * rotaryHornCos;
                const float drumModulation = sampleRate * 0.00038f
                    * rotaryDepth * rotaryDrumCos;
                const float hornBase = sampleRate * 0.0032f;
                const float drumBase = sampleRate * 0.0046f;
                const float hornLeft = readRotaryDelay(
                    rotaryHigh, hornBase + hornModulation);
                const float hornRight = readRotaryDelay(
                    rotaryHigh, hornBase - hornModulation);
                const float drumLeft = readRotaryDelay(
                    rotaryLow, drumBase + drumModulation);
                const float drumRight = readRotaryDelay(
                    rotaryLow, drumBase - drumModulation);
                const float hornPan = rotaryHornSin * rotaryDepth;
                const float drumPan = rotaryDrumSin * rotaryDepth;
                const float sideLevel = 0.55f
                    + 0.15f * rotaryDepth * rotaryHornCos;
                const float rotaryLeft = effectRotaryHornGainValue * hornLeft
                        * (1.0f - 0.52f * hornPan)
                    + effectRotaryDrumGainValue * drumLeft
                        * (1.0f - 0.34f * drumPan)
                    + rotarySide * sideLevel;
                const float rotaryRight = effectRotaryHornGainValue * hornRight
                        * (1.0f + 0.52f * hornPan)
                    + effectRotaryDrumGainValue * drumRight
                        * (1.0f + 0.34f * drumPan)
                    - rotarySide * sideLevel;
                const float wetMid = (rotaryLeft + rotaryRight) * 0.5f;
                const float wetSide = (rotaryLeft - rotaryRight) * 0.5f
                    * effectRotarySpreadValue;
                const float wetLeft = wetMid + wetSide;
                const float wetRight = wetMid - wetSide;
                signal[0u] = stereo[0u]
                    + (wetLeft - stereo[0u]) * effectRotaryMixValue;
                signal[1u] = stereo[1u]
                    + (wetRight - stereo[1u]) * effectRotaryMixValue;
            } else {
                signal[0u] = stereo[0u];
                signal[1u] = stereo[1u];
            }

        };
        const auto tapeBlock = [&](std::array<float, 2u>& signal) {
            float tapeDry[2u] {};
            const auto referenceRead = (tapeDelayWrite + tapeDelayCapacity
                - kTapeReferenceDelayFrames) % tapeDelayCapacity;
            for (std::size_t channel = 0u; channel < 2u; ++channel) {
                tapeDelayBuffer[channel * tapeDelayCapacity
                    + tapeDelayWrite] = signal[channel];
                tapeDry[channel] = tapeDelayBuffer[
                    channel * tapeDelayCapacity + referenceRead];
            }
            if (tapeDriftCountdown == 0u) {
                tapeDriftTarget = tapeNoise(tapeDriftNoiseState);
                const float interval = 0.20f
                    + 0.25f * (tapeNoise(tapeDriftNoiseState) + 1.0f);
                tapeDriftCountdown = std::max<std::size_t>(1u,
                    static_cast<std::size_t>(sampleRate * interval));
            }
            --tapeDriftCountdown;
            tapeDrift += (tapeDriftTarget - tapeDrift) * tapeDriftAlpha;

            // CRNK models an occasional soft crease dragging across the head,
            // not dust, scratches, or phonograph crackle. Events are long
            // enough that their varispeed excursion stays continuous; most of
            // the character comes from temporary bandwidth and level loss.
            float crinkleShape = 0.0f;
            if (tapeCrinkleValue <= 1.0e-4f
                && tapeCrinkleRemaining == 0u) {
                tapeCrinkleScheduled = false;
                tapeCrinkleWait = 0u;
            } else if (!tapeCrinkleScheduled
                && tapeCrinkleRemaining == 0u) {
                const float amount = std::max(0.001f, tapeCrinkleValue);
                const float rate = 0.04f + 1.36f * amount * amount;
                const float randomScale = 0.60f + 0.80f
                    * (0.5f + 0.5f * tapeNoise(tapeDriftNoiseState));
                tapeCrinkleWait = std::max<std::size_t>(1u,
                    static_cast<std::size_t>(sampleRate / rate
                        * randomScale));
                tapeCrinkleScheduled = true;
            }
            if (tapeCrinkleRemaining != 0u) {
                const float phase = 1.0f
                    - static_cast<float>(tapeCrinkleRemaining)
                        / static_cast<float>(tapeCrinkleLength);
                const float triangle = 1.0f
                    - std::fabs(2.0f * phase - 1.0f);
                // Quintic smootherstep has zero first and second derivatives
                // at both ends, avoiding a high-frequency edge as the event
                // enters, turns around, and leaves.
                const float window = triangle * triangle * triangle
                    * (triangle * (triangle * 6.0f - 15.0f) + 10.0f);
                crinkleShape = tapeCrinkleAmplitude * window;
                --tapeCrinkleRemaining;
                if (tapeCrinkleRemaining == 0u) {
                    tapeCrinkleScheduled = false;
                }
            } else if (tapeCrinkleScheduled) {
                if (tapeCrinkleWait != 0u) {
                    --tapeCrinkleWait;
                } else {
                    const float randomAmount = 0.5f + 0.5f
                        * tapeNoise(tapeDriftNoiseState);
                    const float amountCurve = tapeCrinkleValue
                        * tapeCrinkleValue
                        * (0.25f + 0.75f * tapeCrinkleValue);
                    tapeCrinkleLength = std::max<std::size_t>(1u,
                        static_cast<std::size_t>(sampleRate
                            * (0.055f + 0.225f * randomAmount
                                * (0.35f + 0.65f * tapeCrinkleValue))));
                    tapeCrinkleRemaining = tapeCrinkleLength;
                    tapeCrinkleAmplitude = amountCurve
                        * (0.35f + 0.65f * randomAmount);
                }
            }

            // INRT turns the existing Loop/Stack Hold gesture into a tape
            // transport gesture on the wet path. A quadratic delay trajectory
            // falls from normal speed to rest and returns at up to double
            // speed. The stopped wet tape is silent; the dry path still obeys
            // MIX, just as it would around a stopped parallel tape machine.
            const bool inertiaEnabled = tapeInertiaValue > 1.0e-4f;
            // Duration belongs to a complete stop/return gesture. Retiming
            // an audible trajectory would rescale its accumulated read delay.
            // Apply live INRT edits once the transport returns to normal speed.
            if (tapeTransportProgress == 0.0f) tapeTransportSeconds = tapeInertiaSecondsValue;
            const float inertiaSeconds = tapeTransportSeconds;
            const float transportTarget
                = inertiaEnabled && tapeTransportPaused ? 1.0f : 0.0f;
            const float transportStep = 1.0f
                / std::max(1.0f, inertiaSeconds * sampleRate);
            if (tapeTransportProgress < transportTarget) {
                tapeTransportProgress = std::min(transportTarget,
                    tapeTransportProgress + transportStep);
            } else if (tapeTransportProgress > transportTarget) {
                tapeTransportProgress = std::max(transportTarget,
                    tapeTransportProgress - transportStep);
            }
            if (tapeMixValue > 1.0e-5f || targetTapeMix > 1.0e-5f) {
                const float wowWave = 0.68f * tapeWowSin
                    + 0.32f * tapeDrift;
                const float flutterWave = 0.76f * tapeFlutterSin
                    + 0.24f * (2.0f * tapeFlutterSin * tapeFlutterCos);
                const float mechanicsCurve = tapeMechanicsValue
                    * tapeMechanicsValue
                    * (0.22f + 0.78f * tapeMechanicsValue)
                    * (1.0f + 0.12f * tapeFormatValue)
                    * (1.0f + 0.35f * tapeAgeValue);
                const float wowExcursion = sampleRate * 0.0028f
                    * mechanicsCurve;
                const float flutterExcursion = sampleRate * 0.00022f
                    * mechanicsCurve;
                const float crinkleExcursion = sampleRate * 0.00075f
                    * crinkleShape;
                const float transportExcursion = 0.5f * inertiaSeconds
                    * sampleRate * tapeTransportProgress
                    * tapeTransportProgress;
                // Stable coloration shares the dry reference exactly. Only
                // intentional wow/flutter needs extra causal delay headroom;
                // that moving wet reader can still chorus at partial MIX.
                const float tapeDelayFrames
                    = static_cast<float>(kTapeReferenceDelayFrames)
                    + sampleRate * 0.007f * mechanicsCurve
                    + wowExcursion * wowWave
                    + flutterExcursion * flutterWave
                    + crinkleExcursion + transportExcursion;
                float tapeWet[2u] {};
                const float driveCurve = tapeDriveValue * tapeDriveValue;
                const float driveGain = 1.0f + 0.9952623f * driveCurve;
                const float saturation = tapeSaturationBaseValue
                    + 0.34f * driveCurve;
                const float ageCondition = tapeAgeValue
                    * (0.35f + 0.65f * tapeAgeValue);
                const float levelStability = 1.0f
                    - 0.018f * ageCondition * (0.5f + 0.5f * tapeDrift);
                const float crinkleLevel = 1.0f
                    - 0.18f * crinkleShape;
                const float crinkleLowAlpha = 1.0f
                    - std::exp(-6.28318530718f * 3200.0f / sampleRate);
                for (std::size_t channel = 0u; channel < 2u; ++channel) {
                    const float delayed = readTapeDelay(
                        channel, tapeDelayFrames);
                    tapeBandwidthState[channel] += tapeBandwidthAlphaValue
                        * (delayed - tapeBandwidthState[channel]);
                    tapeHeadState[channel] += tapeHeadAlpha
                        * (tapeBandwidthState[channel]
                            - tapeHeadState[channel]);
                    const float headed = tapeBandwidthState[channel]
                        + tapeHeadAmountValue * tapeHeadState[channel];
                    const float driven = headed * driveGain;
                    const float saturated = driven
                        / (1.0f + saturation * std::fabs(driven))
                        * (1.0f + 0.18f * saturation);
                    tapeCrinkleLowState[channel] += crinkleLowAlpha
                        * (saturated - tapeCrinkleLowState[channel]);
                    const float crinkleColored = saturated
                        + (tapeCrinkleLowState[channel] - saturated)
                            * (0.72f * crinkleShape);

                    const float noise = tapeNoise(tapeNoiseState[channel]);
                    tapeHissLowState[channel] += tapeHissAlphaValue
                        * (noise - tapeHissLowState[channel]);
                    tapeHissHighpassState[channel] += tapeHissHighpassAlpha
                        * (tapeHissLowState[channel]
                            - tapeHissHighpassState[channel]);
                    const float hiss = tapeHissLowState[channel]
                        - tapeHissHighpassState[channel];
                    tapeWet[channel] = crinkleColored * levelStability
                        * crinkleLevel
                        + hiss * tapeHissGainValue;
                }
                const float tapeMid = (tapeWet[0u] + tapeWet[1u]) * 0.5f;
                const float tapeSide = (tapeWet[0u] - tapeWet[1u]) * 0.5f
                    * tapeStereoWidthValue;
                tapeWet[0u] = tapeMid + tapeSide;
                tapeWet[1u] = tapeMid - tapeSide;
                const float transportSquared = tapeTransportProgress
                    * tapeTransportProgress;
                const float transportGain = 1.0f
                    - transportSquared * transportSquared;
                tapeWet[0u] *= transportGain;
                tapeWet[1u] *= transportGain;
                // A squared audio taper gives useful resolution near a clean
                // mastering-reel blend while reaching a fully wet effect.
                const float tapeWetAmount = tapeMixValue * tapeMixValue;
                signal[0u] = tapeDry[0u]
                    + (tapeWet[0u] - tapeDry[0u]) * tapeWetAmount;
                signal[1u] = tapeDry[1u]
                    + (tapeWet[1u] - tapeDry[1u]) * tapeWetAmount;
            } else {
                signal[0u] = tapeDry[0u];
                signal[1u] = tapeDry[1u];
            }
            tapeDelayWrite = (tapeDelayWrite + 1u) % tapeDelayCapacity;

        };
        for (std::size_t frame = 0u; frame < frames; ++frame) {
            routingFrame = frame;
            effectToneValue += (targetTone - effectToneValue)
                * effectControlSlew;
            effectToneAlpha += (targetToneAlpha - effectToneAlpha)
                * effectControlSlew;
            effectDriveValue += (targetDrive - effectDriveValue)
                * effectControlSlew;
            effectFeedbackValue += (targetFeedback - effectFeedbackValue)
                * effectControlSlew;
            effectWidthValue += (targetWidth - effectWidthValue)
                * effectControlSlew;
            effectMixValue += (targetMix - effectMixValue)
                * effectMixSlew;
            effectCrossPanValue += (targetCrossPan - effectCrossPanValue)
                * effectControlSlew;
            effectRotaryDepthValue +=
                (targetRotaryDepth - effectRotaryDepthValue)
                    * effectControlSlew;
            effectRotaryMixValue +=
                (targetRotaryMix - effectRotaryMixValue)
                    * effectMixSlew;
            effectRotaryCrossoverAlphaValue +=
                (targetRotaryCrossoverAlpha
                    - effectRotaryCrossoverAlphaValue)
                    * effectControlSlew;
            effectRotaryHornGainValue +=
                (targetRotaryHornGain - effectRotaryHornGainValue)
                    * effectControlSlew;
            effectRotaryDrumGainValue +=
                (targetRotaryDrumGain - effectRotaryDrumGainValue)
                    * effectControlSlew;
            effectRotarySpreadValue +=
                (targetRotarySpread - effectRotarySpreadValue)
                    * effectControlSlew;
            tapeDriveValue += (targetTapeDrive - tapeDriveValue)
                * effectControlSlew;
            tapeFormatValue += (targetTapeFormat - tapeFormatValue)
                * tapeFormatSlew;
            tapeAgeValue += (targetTapeAge - tapeAgeValue)
                * effectControlSlew;
            tapeCrinkleValue += (targetTapeCrinkle - tapeCrinkleValue)
                * effectControlSlew;
            tapeMechanicsValue +=
                (targetTapeMechanics - tapeMechanicsValue)
                    * effectControlSlew;
            tapeInertiaValue +=
                (targetTapeInertia - tapeInertiaValue)
                    * effectControlSlew;
            tapeInertiaSecondsValue +=
                (targetTapeInertiaSeconds - tapeInertiaSecondsValue)
                    * effectControlSlew;
            tapeHissGainValue +=
                (targetTapeHissGain - tapeHissGainValue)
                    * effectControlSlew;
            tapeMixValue += (targetTapeMix - tapeMixValue)
                * effectMixSlew;
            tapeBandwidthAlphaValue +=
                (targetTapeBandwidthAlpha - tapeBandwidthAlphaValue)
                    * effectControlSlew;
            tapeStereoWidthValue +=
                (targetTapeWidth - tapeStereoWidthValue)
                    * effectControlSlew;
            tapeHeadAmountValue +=
                (targetTapeHeadAmount - tapeHeadAmountValue)
                    * effectControlSlew;
            tapeSaturationBaseValue +=
                (targetTapeSaturationBase
                    - tapeSaturationBaseValue) * effectControlSlew;
            tapeHissAlphaValue +=
                (targetTapeHissAlpha - tapeHissAlphaValue)
                    * effectControlSlew;
            if (effectOrderTransition == 0 && fx.effectOrder != effectOrderCode)
                effectOrderTransition = -1;
            if (effectOrderTransition < 0) {
                effectOrderPhase = std::max(0.0f, effectOrderPhase - effectOrderStep);
                if (effectOrderPhase == 0.0f) {
                    effectOrderCode = clampValue(fx.effectOrder, 0, 719);
                    effectOrder = s3g_daisy::decodeEffectOrder(effectOrderCode);
                    effectOrderTransition = 1;
                }
            } else if (effectOrderTransition > 0) {
                effectOrderPhase = std::min(1.0f, effectOrderPhase + effectOrderStep);
                if (effectOrderPhase == 1.0f) effectOrderTransition = 0;
            }
            std::array<float, 2u> signal {voiceMix[0u][frame], voiceMix[1u][frame]};
            for (const int block : effectOrder) {
                switch (block) {
                    case 0: if (!splitEnabled) colorBlock(signal); break;
                    case 1: if (!splitEnabled) signal = effectLoFi.process(signal); break;
                    case 2: delayBlock(signal); break;
                    case 3: if (!splitEnabled) stereoBlock(signal); break;
                    case 4: tapeBlock(signal); break;
                    case 5:
                        if (splitEnabled) {
                            const auto wet = reverb.process({splitReverbInput[0][frame],splitReverbInput[1][frame]},true);
                            signal[0] += wet[0]; signal[1] += wet[1];
                        } else signal = reverb.process(signal);
                        break;
                }
            }
            const float routeGain = effectOrderPhase * effectOrderPhase
                * (3.0f - 2.0f * effectOrderPhase);
            voiceMix[0u][frame] = signal[0u] * routeGain;
            voiceMix[1u][frame] = signal[1u] * routeGain;
            const float nextWowCos = tapeWowCos * wowDeltaCos
                - tapeWowSin * wowDeltaSin;
            tapeWowSin = tapeWowSin * wowDeltaCos
                + tapeWowCos * wowDeltaSin;
            tapeWowCos = nextWowCos;
            const float nextFlutterCos = tapeFlutterCos * flutterDeltaCos
                - tapeFlutterSin * flutterDeltaSin;
            tapeFlutterSin = tapeFlutterSin * flutterDeltaCos
                + tapeFlutterCos * flutterDeltaSin;
            tapeFlutterCos = nextFlutterCos;

            const float nextHornCos = rotaryHornCos * hornDeltaCos
                - rotaryHornSin * hornDeltaSin;
            rotaryHornSin = rotaryHornSin * hornDeltaCos
                + rotaryHornCos * hornDeltaSin;
            rotaryHornCos = nextHornCos;
            const float nextDrumCos = rotaryDrumCos * drumDeltaCos
                - rotaryDrumSin * drumDeltaSin;
            rotaryDrumSin = rotaryDrumSin * drumDeltaCos
                + rotaryDrumCos * drumDeltaSin;
            rotaryDrumCos = nextDrumCos;
            rotaryDelayWrite = (rotaryDelayWrite + 1u)
                % rotaryDelayCapacity;
        }
        const float hornMagnitude = std::sqrt(rotaryHornSin * rotaryHornSin
            + rotaryHornCos * rotaryHornCos);
        const float drumMagnitude = std::sqrt(rotaryDrumSin * rotaryDrumSin
            + rotaryDrumCos * rotaryDrumCos);
        if (hornMagnitude > 0.0f) {
            rotaryHornSin /= hornMagnitude;
            rotaryHornCos /= hornMagnitude;
        }
        if (drumMagnitude > 0.0f) {
            rotaryDrumSin /= drumMagnitude;
            rotaryDrumCos /= drumMagnitude;
        }
        const float wowMagnitude = std::sqrt(
            tapeWowSin * tapeWowSin + tapeWowCos * tapeWowCos);
        const float flutterMagnitude = std::sqrt(
            tapeFlutterSin * tapeFlutterSin
                + tapeFlutterCos * tapeFlutterCos);
        if (wowMagnitude > 0.0f) {
            tapeWowSin /= wowMagnitude;
            tapeWowCos /= wowMagnitude;
        }
        if (flutterMagnitude > 0.0f) {
            tapeFlutterSin /= flutterMagnitude;
            tapeFlutterCos /= flutterMagnitude;
        }
    }

    void clearError() { lastError[0] = '\0'; }

    void setSampleLoadError(const char* message)
    {
        std::snprintf(sampleLoadError.data(), sampleLoadError.size(), "%s",
                      message ? message : "Sample load failed");
        sampleLoadState.store(static_cast<int>(SampleLoadState::error),
                              std::memory_order_release);
    }

    void setMaterialFolderLoadError(const char* message)
    {
        std::snprintf(materialFolderResult.error.data(), materialFolderResult.error.size(), "%s", message);
        materialFolderResult.status.store(SampleLoadState::error, std::memory_order_release);
        setSampleLoadError(message);
    }

    static float decodeWavSample(const std::uint8_t* data, std::size_t frame,
                                 int channel, int channels, int format,
                                 int bits, int blockAlign)
    {
        const int sourceChannel = channels == 1 ? 0 : channel;
        const int bytesPerSample = bits / 8;
        const std::uint8_t* sample = data + frame * static_cast<std::size_t>(blockAlign)
            + static_cast<std::size_t>(sourceChannel * bytesPerSample);
        if (format == 3 && bits == 32) {
            float value = 0.0f;
            std::memcpy(&value, sample, sizeof(value));
            return std::isfinite(value) ? clampValue(value, -1.0f, 1.0f) : 0.0f;
        }
        if (format != 1) return 0.0f;
        if (bits == 16) {
            const auto value = static_cast<std::int16_t>(memoryU16(sample));
            return static_cast<float>(value) / 32768.0f;
        }
        if (bits == 24) {
            std::int32_t value = static_cast<std::int32_t>(sample[0])
                | static_cast<std::int32_t>(sample[1]) << 8
                | static_cast<std::int32_t>(sample[2]) << 16;
            if ((value & 0x00800000) != 0) value |= static_cast<std::int32_t>(0xff000000u);
            return static_cast<float>(value) / 8388608.0f;
        }
        if (bits == 32) {
            const auto value = static_cast<std::int32_t>(memoryU32(sample));
            return static_cast<float>(value) / 2147483648.0f;
        }
        return 0.0f;
    }

    bool resolveLibraryPath(const char* requestedPath, std::array<char, PATH_MAX>& resolved,
                            bool browserPreview, bool folder) const
    {
        const bool resolvedPath = realpath(requestedPath, resolved.data()) != nullptr;
        const auto inside = [&](const char* root, std::size_t length) {
            return std::strncmp(resolved.data(), root, length) == 0
                || (folder && std::strlen(resolved.data()) == length - 1
                    && std::strncmp(resolved.data(), root, length - 1) == 0);
        };
        const bool inUserLibrary = resolvedPath
            && inside(kSampleLibraryRoot, std::strlen(kSampleLibraryRoot));
        std::array<char, PATH_MAX> localRoot {};
        std::array<char, PATH_MAX> captureRoot {};
        bool inModuleLibrary = false;
        bool inModuleCaptures = false;
        if (resolvedPath && moduleDirectory[0] != '\0') {
            std::array<char, PATH_MAX> requestedLocalRoot {};
            std::snprintf(requestedLocalRoot.data(), requestedLocalRoot.size(),
                          "%s/library", moduleRootDirectory[0]?moduleRootDirectory.data():moduleDirectory.data());
            if (realpath(requestedLocalRoot.data(), localRoot.data())) {
                const std::size_t length = std::strlen(localRoot.data());
                if (length + 1u < localRoot.size()) {
                    localRoot[length] = '/';
                    localRoot[length + 1u] = '\0';
                    inModuleLibrary = inside(localRoot.data(), length + 1u);
                }
            }
            std::snprintf(requestedLocalRoot.data(), requestedLocalRoot.size(),
                          "%s/captures", moduleDirectory.data());
            if (realpath(requestedLocalRoot.data(), captureRoot.data())) {
                const std::size_t length = std::strlen(captureRoot.data());
                if (length + 1u < captureRoot.size()) {
                    captureRoot[length] = '/';
                    captureRoot[length + 1u] = '\0';
                    inModuleCaptures = inside(captureRoot.data(), length + 1u);
                }
            }
        }
        bool inBrowserUploads=false;
        if(browserPreview&&resolvedPath&&!inUserLibrary&&!inModuleLibrary&&!inModuleCaptures){
            // Derive the upload root from immutable prepare-time paths. The
            // sample worker must not read the composer's lazily initialized string.
            const auto directory=std::strncmp(moduleRootDirectory.data(),"/data/",6)
                ?std::string(moduleRootDirectory.data())+"/composer/uploads"
                :std::string(kSampleLibraryRoot)+"s3g Thru/Composer/uploads";
            std::array<char,PATH_MAX> uploads{};
            if(realpath(directory.c_str(),uploads.data())){const std::string prefix=std::string(uploads.data())+"/";inBrowserUploads=std::strncmp(resolved.data(),prefix.c_str(),prefix.size())==0;}
        }
        return resolvedPath && (inUserLibrary || inModuleLibrary || inModuleCaptures || inBrowserUploads);
    }

    bool decodeLibraryWav(const char* requestedPath, float* destinationLeft,
                          float* destinationRight, std::size_t& decodedFrames,
                          float& decodedRate, char* decodedName,
                          std::size_t decodedNameSize, s3g_thru::SliceMap* markers = nullptr, bool browserPreview = false)
    {
        if(markers)*markers={};
        if (!requestedPath || requestedPath[0] == '\0' || !destinationLeft
            || !destinationRight || !decodedName || decodedNameSize == 0u) {
            setSampleLoadError("No sample was selected");
            return false;
        }
        std::array<char, PATH_MAX> resolved {};
        if (!resolveLibraryPath(requestedPath, resolved, browserPreview, false)) {
            setSampleLoadError("Sample must be in UserLibrary or Thru captures");
            return false;
        }
        const int fd = open(resolved.data(), O_RDONLY);
        if (fd < 0) {
            setSampleLoadError("Unable to open sample");
            return false;
        }
        struct stat status {};
        if (fstat(fd, &status) != 0 || status.st_size < 44) {
            close(fd);
            setSampleLoadError("Sample is not a valid WAV file");
            return false;
        }
        const std::size_t mapSize = static_cast<std::size_t>(status.st_size);
        void* mapping = mmap(nullptr, mapSize, PROT_READ, MAP_PRIVATE, fd, 0);
        if (mapping == MAP_FAILED) {
            close(fd);
            setSampleLoadError("Unable to map sample");
            return false;
        }
        const auto* bytes = static_cast<const std::uint8_t*>(mapping);
        bool ok = std::memcmp(bytes, "RIFF", 4u) == 0
            && std::memcmp(bytes + 8u, "WAVE", 4u) == 0;
        int format = 0;
        int channels = 0;
        int bits = 0;
        int blockAlign = 0;
        std::uint32_t sourceRate = 0u;
        const std::uint8_t* audio = nullptr;
        std::size_t audioBytes = 0u;
        for (std::size_t offset = 12u; ok && offset + 8u <= mapSize;) {
            const std::uint32_t chunkSize = memoryU32(bytes + offset + 4u);
            const std::size_t content = offset + 8u;
            if (content > mapSize || chunkSize > mapSize - content) {
                ok = false;
                break;
            }
            if (std::memcmp(bytes + offset, "fmt ", 4u) == 0 && chunkSize >= 16u) {
                format = memoryU16(bytes + content);
                channels = memoryU16(bytes + content + 2u);
                sourceRate = memoryU32(bytes + content + 4u);
                blockAlign = memoryU16(bytes + content + 12u);
                bits = memoryU16(bytes + content + 14u);
                if (format == 0xfffe && chunkSize >= 40u) {
                    format = memoryU16(bytes + content + 24u);
                }
            } else if (std::memcmp(bytes + offset, "data", 4u) == 0) {
                audio = bytes + content;
                audioBytes = chunkSize;
            }
            offset = content + chunkSize + (chunkSize & 1u);
        }
        const bool supported = ok && audio && audioBytes != 0u
            && (channels == 1 || channels == 2)
            && sourceRate >= 8000u && sourceRate <= 192000u
            && blockAlign > 0
            && ((format == 1 && (bits == 16 || bits == 24 || bits == 32))
                || (format == 3 && bits == 32));
        if (!supported) {
            munmap(mapping, mapSize);
            close(fd);
            setSampleLoadError("Use mono/stereo PCM or float WAV");
            return false;
        }
        const std::size_t sourceFrames = audioBytes
            / static_cast<std::size_t>(blockAlign);
        const double ratio = static_cast<double>(sampleRate)
            / static_cast<double>(sourceRate);
        const std::size_t outputFrames = std::min(laneCapacityFrames,
            static_cast<std::size_t>(std::floor(sourceFrames * ratio)));
        if (outputFrames == 0u) {
            munmap(mapping, mapSize);
            close(fd);
            setSampleLoadError("Sample contains no audio");
            return false;
        }
        float* left = destinationLeft;
        float* right = destinationRight;
        const bool nativeRate = std::fabs(
            static_cast<double>(sourceRate) - static_cast<double>(sampleRate))
            < 0.5;
        constexpr int sincTaps = 16;
        constexpr int sincFirstTap = -7;
        constexpr double pi = 3.14159265358979323846;
        const double cutoff = ratio < 1.0 ? ratio * 0.94 : 1.0;
        for (std::size_t frame = 0u; frame < outputFrames; ++frame) {
            if ((frame & 4095u) == 0u
                && sampleWorkerRunning.load(std::memory_order_relaxed) == 0) {
                ok = false;
                break;
            }
            const double sourcePosition = static_cast<double>(frame) / ratio;
            if (nativeRate) {
                const std::size_t sourceFrame = std::min(
                    sourceFrames - 1u, frame);
                left[frame] = decodeWavSample(
                    audio, sourceFrame, 0, channels, format, bits, blockAlign);
                right[frame] = decodeWavSample(
                    audio, sourceFrame, 1, channels, format, bits, blockAlign);
                continue;
            }

            const std::int64_t centre = static_cast<std::int64_t>(
                std::floor(sourcePosition));
            double leftSum = 0.0;
            double rightSum = 0.0;
            double weightSum = 0.0;
            for (int tap = 0; tap < sincTaps; ++tap) {
                const std::int64_t sourceIndex = centre + sincFirstTap + tap;
                if (sourceIndex < 0
                    || sourceIndex >= static_cast<std::int64_t>(sourceFrames)) {
                    continue;
                }
                const double distance = sourcePosition
                    - static_cast<double>(sourceIndex);
                if (std::fabs(distance) >= 8.0) continue;
                const double sincArgument = pi * cutoff * distance;
                const double sinc = std::fabs(sincArgument) < 1.0e-12
                    ? 1.0 : std::sin(sincArgument) / sincArgument;
                const double window = 0.5 + 0.5
                    * std::cos(pi * distance / 8.0);
                const double weight = cutoff * sinc * window;
                const std::size_t sourceFrame = static_cast<std::size_t>(
                    sourceIndex);
                leftSum += static_cast<double>(decodeWavSample(
                    audio, sourceFrame, 0, channels, format, bits,
                    blockAlign)) * weight;
                rightSum += static_cast<double>(decodeWavSample(
                    audio, sourceFrame, 1, channels, format, bits,
                    blockAlign)) * weight;
                weightSum += weight;
            }
            if (std::fabs(weightSum) > 1.0e-12) {
                left[frame] = static_cast<float>(leftSum / weightSum);
                right[frame] = static_cast<float>(rightSum / weightSum);
            } else {
                const std::size_t sourceFrame = std::min(
                    sourceFrames - 1u,
                    static_cast<std::size_t>(std::llround(sourcePosition)));
                left[frame] = decodeWavSample(
                    audio, sourceFrame, 0, channels, format, bits, blockAlign);
                right[frame] = decodeWavSample(
                    audio, sourceFrame, 1, channels, format, bits, blockAlign);
            }
        }
        if(ok && markers)*markers=s3g_thru::readWaveSliceMarkers(bytes,mapSize,ratio,outputFrames);
        munmap(mapping, mapSize);
        close(fd);
        if (!ok) return false;
        decodedFrames = outputFrames;
        decodedRate = sampleRate;
        const char* leaf = std::strrchr(resolved.data(), '/');
        std::snprintf(decodedName, decodedNameSize, "%.*s",
                      static_cast<int>(decodedNameSize - 1u),
                      leaf ? leaf + 1 : resolved.data());
        return true;
    }

    bool loadLibraryWav(const char* requestedPath)
    {
        const bool loaded = decodeLibraryWav(
            requestedPath, sampleStage.get(),
            sampleStage.get() + laneCapacityFrames, sampleStageFrames,
            sampleStageRate, sampleLoadedName.data(), sampleLoadedName.size(), &sampleStageFileSlices, sampleRequestPreview);
        if (loaded) analyzeLoadedSample();
        return loaded;
    }

    void analyzeLoadedSample()
    {
        analyzeRegions(sampleStage.get(), sampleStage.get() + laneCapacityFrames,
                       sampleStageFrames, sampleStageRate, sampleStageRegions);
        analyzeWaveform(sampleStage.get(), sampleStage.get() + laneCapacityFrames,
                        sampleStageFrames, sampleStageWaveMinimum, sampleStageWaveMaximum);
    }

    bool loadMaterialFolder()
    {
        std::array<char, PATH_MAX> directory{};
        if (!resolveLibraryPath(sampleRequestFolder.data(), directory, false, true)) {
            setMaterialFolderLoadError("Choose a folder in the sample library");
            return false;
        }
        s3g_thru_synth::SourceAudio source;
        std::string error;
        const auto cancelled = [&] { return !sampleWorkerRunning.load(std::memory_order_relaxed); };
        if (!s3g_thru_build::materialFolder(directory.data(), sampleRate, laneCapacityFrames,
                                             source, cancelled, error)) {
            setMaterialFolderLoadError(cancelled() ? "Folder load cancelled" : error.c_str());
            return false;
        }
        std::array<char, kPersistencePathSize> temporary{};
        const int length = std::snprintf(temporary.data(), temporary.size(), "%s.tmp", sampleRequestPath.data());
        if (length < 0 || static_cast<std::size_t>(length) >= temporary.size()
            || !writeStereoWavFile(source.left.data(), source.right.data(), source.left.size(), source.rate,
                sampleRequestPath.data(), temporary.data(), true, nullptr, &source.slices)) {
            setMaterialFolderLoadError("Could not save the Material folder WAV");
            return false;
        }
        sampleStageFrames = source.left.size();
        sampleStageRate = source.rate;
        sampleStageFileSlices = source.slices;
        std::copy(source.left.begin(), source.left.end(), sampleStage.get());
        std::copy(source.right.begin(), source.right.end(), sampleStage.get() + laneCapacityFrames);
        analyzeLoadedSample();
        return true;
    }

    static void quantizeWaveform(
        const std::array<float, kWaveBins>& minimum,
        const std::array<float, kWaveBins>& maximum,
        WaveBins& encodedMinimum, WaveBins& encodedMaximum)
    {
        float peak = 0.0f;
        for (std::size_t bin = 0u; bin < kWaveBins; ++bin) {
            peak = std::max(peak, std::fabs(minimum[bin]));
            peak = std::max(peak, std::fabs(maximum[bin]));
        }
        if (peak < 1.0e-5f) {
            encodedMinimum.fill(0);
            encodedMaximum.fill(0);
            return;
        }
        const float scale = 7.0f / peak;
        for (std::size_t bin = 0u; bin < kWaveBins; ++bin) {
            const float low = std::min(0.0f, minimum[bin]);
            const float high = std::max(0.0f, maximum[bin]);
            encodedMinimum[bin] = static_cast<std::int8_t>(std::lrintf(
                clampValue(low * scale, -7.0f, 7.0f)));
            encodedMaximum[bin] = static_cast<std::int8_t>(std::lrintf(
                clampValue(high * scale, -7.0f, 7.0f)));
        }
    }

    static void analyzeWaveform(const float* left, const float* right,
                                std::size_t frames,
                                WaveBins& minimum, WaveBins& maximum)
    {
        if (!left || !right || frames == 0u) {
            minimum.fill(0);
            maximum.fill(0);
            return;
        }
        std::array<float, kWaveBins> rawMinimum {};
        std::array<float, kWaveBins> rawMaximum {};
        if(frames<kWaveBins) {
            for(std::size_t bin=0;bin<kWaveBins;++bin) {
                const auto frame=bin*frames/kWaveBins;
                rawMinimum[bin]=std::min(0.f,std::min(left[frame],right[frame]));
                rawMaximum[bin]=std::max(0.f,std::max(left[frame],right[frame]));
            }
            quantizeWaveform(rawMinimum,rawMaximum,minimum,maximum);return;
        }
        for (std::size_t frame = 0u; frame < frames; ++frame) {
            const std::size_t bin = std::min(kWaveBins - 1u,
                frame * kWaveBins / frames);
            rawMinimum[bin] = std::min(rawMinimum[bin],
                std::min(left[frame], right[frame]));
            rawMaximum[bin] = std::max(rawMaximum[bin],
                std::max(left[frame], right[frame]));
        }
        quantizeWaveform(rawMinimum, rawMaximum, minimum, maximum);
    }

    static void analyzeRegions(const float* left, const float* right,
                               std::size_t frames, float rate,
                               RegionMap& result)
    {
        result = {};
        result.boundaries[0u] = 0.0f;
        if (!left || !right || frames < 2u || !(rate > 0.0f)) {
            result.count = 1u;
            result.boundaries[1u] = result.onsets[1u] = 1.0f;
            return;
        }
        constexpr std::size_t hop = 64u;
        const std::size_t minimumGap = std::max<std::size_t>(
            hop, static_cast<std::size_t>(rate * 0.020f));
        const std::size_t preRoll = static_cast<std::size_t>(rate * 0.001f);
        float fast = 0.0f;
        float slow = 0.0f;
        float previous = 0.0f;
        std::size_t last = 0u;
        std::size_t regions = 1u;
        for (std::size_t frame = 0u; frame < frames; frame += hop) {
            const std::size_t end = std::min(frames, frame + hop);
            float peak = 0.0f;
            float mean = 0.0f;
            for (std::size_t index = frame; index < end; ++index) {
                const float magnitude = std::max(
                    std::fabs(left[index]), std::fabs(right[index]));
                peak = std::max(peak, magnitude);
                mean += magnitude;
            }
            mean /= static_cast<float>(std::max<std::size_t>(1u, end - frame));
            const float energy = peak * 0.65f + mean * 0.35f;
            fast += (energy - fast) * 0.35f;
            slow += (energy - slow) * 0.015f;
            const float novelty = std::max(0.0f, fast - previous);
            const float threshold = std::max(0.0015f, slow * 0.55f);
            if (frame > minimumGap && frame - last >= minimumGap
                && energy > std::max(0.003f, slow * 1.55f)
                && novelty > threshold && regions < Engine::kRegionCount) {
                const std::size_t onset = frame > preRoll ? frame - preRoll : 0u;
                result.onsets[regions] = static_cast<float>(frame) / static_cast<float>(frames);
                result.boundaries[regions++] = static_cast<float>(onset)
                    / static_cast<float>(frames);
                last = frame;
            }
            previous += (fast - previous) * 0.12f;
        }
        result.count = regions;
        result.boundaries[regions] = result.onsets[regions] = 1.0f;
    }

    void installRegionMap(std::size_t lane, const RegionMap& map, bool sourceChanged = true)
    {
        if (lane >= kLaneCount) return;
        if (sourceChanged) ++wavesetSourceRevisions[lane];
        activeRegions[lane] = map;
        engine.setLaneRegions(lane, map.boundaries.data(),
                              std::max<std::size_t>(1u, map.count));
        ++laneRegionRevisions[lane];
        if (laneRegionRevisions[lane] == 0u) ++laneRegionRevisions[lane];
    }

    bool prepareClipBank(int clipIndex,bool requested=false)
    {
        if (clipIndex < 0
            || clipIndex >= static_cast<int>(clipSlots.size())) return false;
        preparedLaneFrames.fill(0u);
        preparedLaneRates.fill(sampleRate);
        preparedRegions.fill(RegionMap {});
        preparedFileSlices.fill(s3g_thru::SliceMap {});
        preparedWaveMinimum.fill(WaveBins {});
        preparedWaveMaximum.fill(WaveBins {});
        for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
            float* left = preparedClipStorage.get()
                + planeCapacityFrames * lane;
            float* right = left + laneCapacityFrames;
            const ClipSlot& clip = clipSlots[static_cast<std::size_t>(clipIndex)];
            const char* path = clip.laneSourcePaths[lane].data();
            const char* label = clip.laneSourceLabels[lane].data();
            const LaneSourceKind kind = clip.laneSourceKinds[lane];
            preparedLaneKinds[lane] = kind;
            preparedLanePaths[lane][0] = '\0';
            preparedLaneLabels[lane][0] = '\0';
            if (kind == LaneSourceKind::empty) continue;
            if (path[0] == '\0') {
                if (!engine.laneLoaded(lane)) continue;
                const std::size_t frames = engine.laneFrames(lane);
                const float* sourceLeft = engine.laneData(lane, 0u);
                const float* sourceRight = engine.laneData(lane, 1u);
                if (!sourceLeft || !sourceRight || frames > laneCapacityFrames) {
                    return false;
                }
                std::copy(sourceLeft, sourceLeft + frames, left);
                std::copy(sourceRight, sourceRight + frames, right);
                preparedLaneFrames[lane] = frames;
                preparedLaneRates[lane] = engine.laneSampleRate(lane);
                preparedLaneKinds[lane] = currentLaneSourceKinds[lane];
                preparedRegions[lane] = activeRegions[lane];
                preparedFileSlices[lane] = fileSliceMaps[lane];
                analyzeWaveform(left, right, frames,
                                preparedWaveMinimum[lane],
                                preparedWaveMaximum[lane]);
                std::snprintf(preparedLanePaths[lane].data(),
                              preparedLanePaths[lane].size(), "%s",
                              currentLaneSourcePaths[lane].data());
                std::snprintf(preparedLaneLabels[lane].data(),
                              preparedLaneLabels[lane].size(), "%s",
                              laneSourceLabels[lane].data());
                continue;
            }
            if (!decodeLibraryWav(path, left, right, preparedLaneFrames[lane],
                                  preparedLaneRates[lane],
                                  preparedLaneLabels[lane].data(),
                                  preparedLaneLabels[lane].size(), &preparedFileSlices[lane])) {
                return false;
            }
            if(!preparedFileSlices[lane].count)preparedFileSlices[lane]=clip.sliceLanes[lane].file;
            analyzeRegions(left, right, preparedLaneFrames[lane],
                           preparedLaneRates[lane], preparedRegions[lane]);
            analyzeWaveform(left, right, preparedLaneFrames[lane],
                            preparedWaveMinimum[lane],
                            preparedWaveMaximum[lane]);
            std::snprintf(preparedLanePaths[lane].data(),
                          preparedLanePaths[lane].size(), "%s", path);
            if (label[0] != '\0') {
                std::snprintf(preparedLaneLabels[lane].data(),
                              preparedLaneLabels[lane].size(), "%s", label);
            }
        }
        const auto& target=clipSlots[static_cast<std::size_t>(clipIndex)];
        if (target.materialMode) {
            try {
                for (std::size_t lane=0;lane<kLaneCount;++lane) {
                    preparedMaterial[lane] = {};
                    const auto count=preparedLaneFrames[lane];
                    if (!count) continue;
                    const auto* left=preparedClipStorage.get()+planeCapacityFrames*lane;
                    const auto* right=left+laneCapacityFrames;
                    s3g_thru_synth::SourceAudio source;
                    source.rate=preparedLaneRates[lane];
                    source.slices=preparedFileSlices[lane];
                    source.left.assign(left,left+count);
                    source.right.assign(right,right+count);
                    preparedMaterial[lane]=s3g_thru_build::arrangeMaterial(source,[&]{
                        return requested && !sampleWorkerRunning.load(std::memory_order_relaxed);
                    }, target.materialPrograms[lane].layout);
                }
            } catch (...) { setSampleLoadError("Unable to prepare Material slices"); return false; }
        }
        const auto algorithm=static_cast<std::size_t>(LockParameter::algorithm);
        bool needsWavesets=clipUsesVoiceEngine(target,8)||clipUsesVoiceEngine(target,13)||clipUsesVoiceEngine(target,14)||(!target.splitEnabled && (target.baseValues[algorithm]==8||target.baseValues[algorithm]==13||target.baseValues[algorithm]==14));
        if (target.materialMode) for (const auto& program : target.materialPrograms) {
            if (!program.initialized) continue;
            const auto engine = static_cast<Engine::PlaybackAlgorithm>(int(program.values[algorithm]));
            needsWavesets |= engine == Engine::PlaybackAlgorithm::wavesets || engine == Engine::PlaybackAlgorithm::pulsar;
        }
        if(target.splitEnabled)for(int part=0;part<(target.quadMode?4:2);++part)needsWavesets|=target.splitValues[part][algorithm]==8||target.splitValues[part][algorithm]==13||target.splitValues[part][algorithm]==14;
        bool needsSpectral=!target.splitEnabled&&(target.baseValues[algorithm]==9||target.baseValues[algorithm]==10||target.baseValues[algorithm]==12);
        if(target.splitEnabled)for(int part=0;part<(target.quadMode?4:2);++part)needsSpectral|=target.splitValues[part][algorithm]==9||target.splitValues[part][algorithm]==10||target.splitValues[part][algorithm]==12;
        needsSpectral|=clipUsesVoiceEngine(target,9)||clipUsesVoiceEngine(target,10)||clipUsesVoiceEngine(target,12);
        try {
            for(std::size_t lane=0;lane<kLaneCount;++lane) {
                preparedWavesetBanks[lane].reset();
                preparedSpectralBanks[lane].reset();
                if(needsSpectral&&preparedLaneFrames[lane]>0) {
                    auto bank=std::make_unique<s3g_daisy::ThruSpectralBank>();const auto* left=preparedClipStorage.get()+planeCapacityFrames*lane;
                    bank->analyze(left,left+laneCapacityFrames,preparedLaneFrames[lane],preparedLaneRates[lane],0);preparedSpectralBanks[lane]=std::move(bank);
                }
                if(needsWavesets&&preparedLaneFrames[lane]>0) {
                    auto bank=std::make_unique<s3g_daisy::ThruWavesetBank>();
                    const auto* left=preparedClipStorage.get()+planeCapacityFrames*lane;
                    bank->analyze(left,left+laneCapacityFrames,preparedLaneFrames[lane],preparedLaneRates[lane],0);
                    preparedWavesetBanks[lane]=std::move(bank);
                }
            }
        } catch(...) {setSampleLoadError("Unable to prepare pattern wavesets");return false;}
        if(!prepareBankSources(clipIndex,requested))return false;
        preparedClip.store(clipIndex, std::memory_order_relaxed);
        return true;
    }

    static void* sampleWorkerEntry(void* opaque)
    {
        auto* instance = static_cast<ThruInstance*>(opaque);
        s3g_daisy::configureBackgroundThread();
        while (true) {
            pthread_mutex_lock(&instance->sampleWorkerMutex);
            while (!instance->sampleWorkerSignaled
                   && instance->sampleWorkerRunning.load(
                       std::memory_order_acquire) != 0) {
                pthread_cond_wait(&instance->sampleWorkerCondition,
                                  &instance->sampleWorkerMutex);
            }
            instance->sampleWorkerSignaled = false;
            pthread_mutex_unlock(&instance->sampleWorkerMutex);
            if (instance->sampleWorkerRunning.load(std::memory_order_acquire) == 0) {
                break;
            }
            if (instance->sampleLoadState.load(std::memory_order_acquire)
                == static_cast<int>(SampleLoadState::requested)) {
                instance->sampleLoadState.store(
                    static_cast<int>(SampleLoadState::loading),
                    std::memory_order_release);
                const bool loaded = instance->sampleRequestFolder[0]
                    ? instance->loadMaterialFolder()
                    : instance->loadLibraryWav(instance->sampleRequestPath.data());
                if (loaded) {
                    instance->sampleLoadState.store(
                        static_cast<int>(SampleLoadState::ready),
                        std::memory_order_release);
                }
                continue;
            }
            if (instance->clipPrepareState.load(std::memory_order_acquire)
                == static_cast<int>(ClipPrepareState::requested)) {
                instance->clipPrepareState.store(
                    static_cast<int>(ClipPrepareState::loading),
                    std::memory_order_release);
                const int target = instance->clipPrepareRequest.load(
                    std::memory_order_relaxed);
                const bool prepared = instance->prepareClipBank(target,true);
                if (prepared
                    && instance->sampleLoadState.load(std::memory_order_acquire)
                        == static_cast<int>(SampleLoadState::error)) {
                    instance->sampleLoadState.store(
                        static_cast<int>(SampleLoadState::complete),
                        std::memory_order_release);
                }
                instance->clipPrepareState.store(static_cast<int>(prepared
                    ? ClipPrepareState::ready : ClipPrepareState::error),
                    std::memory_order_release);
            }
        }
        return nullptr;
    }

    bool startSampleWorker()
    {
        if (pthread_mutex_init(&sampleWorkerMutex, nullptr) != 0) return false;
        if (pthread_cond_init(&sampleWorkerCondition, nullptr) != 0) {
            pthread_mutex_destroy(&sampleWorkerMutex);
            return false;
        }
        sampleWorkerRunning.store(1, std::memory_order_release);
        if (!s3g_daisy::startBackgroundThread(sampleWorker, sampleWorkerEntry, this)) {
            sampleWorkerRunning.store(0, std::memory_order_release);
            pthread_cond_destroy(&sampleWorkerCondition);
            pthread_mutex_destroy(&sampleWorkerMutex);
            return false;
        }
        return true;
    }

    void stopSampleWorker()
    {
        if (!sampleWorkerReady) return;
        sampleWorkerRunning.store(0, std::memory_order_release);
        pthread_mutex_lock(&sampleWorkerMutex);
        sampleWorkerSignaled = true;
        pthread_cond_signal(&sampleWorkerCondition);
        pthread_mutex_unlock(&sampleWorkerMutex);
        pthread_join(sampleWorker, nullptr);
        pthread_cond_destroy(&sampleWorkerCondition);
        pthread_mutex_destroy(&sampleWorkerMutex);
        sampleWorkerReady = false;
    }

    void stopPreviewWithFade()
    {
        if (!previewActive) {
            if (sampleRequestPreview) samplePreviewCancelled = true;
            return;
        }
        previewStopRequested = true;
        if (previewFadeOutRemaining == 0u) {
            previewFadeOutRemaining = previewEdgeFrames?previewEdgeFrames:previewFadeFrames;
        }
    }

    bool materialFolderLoadPending() const
    {
        return materialFolderResult.status.load(std::memory_order_acquire) == SampleLoadState::requested;
    }

    void requestLibrarySample(int lane, const char* path,
                              bool fromClip = false, int ownerClip = -1,
                              bool preview = false, double previewLow = 0.0,
                              double previewHigh = 1.0, bool materialFolder = false)
    {
        if (materialFolderLoadPending()) { setError("Wait for the Material folder"); return; }
        if(partCapturePublishing || partCaptureRecording) {setError("Finish part capture first");return;}
        if (!sampleWorkerReady || lane < 0 || lane >= static_cast<int>(kLaneCount)
            || !path || std::strlen(path) >= sampleRequestPath.size()) {
            setSampleLoadError("Sample loader is unavailable");
            return;
        }
        if (materialFolder && (!materialMode || !persistenceEnabled || !path[0]
            || projectLocked() || patternBusy() || clipPreparationInFlight() || queuedClip >= 0
            || audioRecording() || clipRecording || clipPlaying)) {
            setError("Stop playback and recording to load a Material folder");
            return;
        }
        if(preview&&(!std::isfinite(previewLow)||!std::isfinite(previewHigh)||previewLow<0||previewHigh>1||previewLow>=previewHigh)){setError("Invalid preview region");return;}
        const auto prepareState = static_cast<ClipPrepareState>(
            clipPrepareState.load(std::memory_order_acquire));
        if (prepareState == ClipPrepareState::requested
            || prepareState == ClipPrepareState::loading) {
            setError("Wait for the queued clip to finish preparing");
            return;
        }
        const int current = sampleLoadState.load(std::memory_order_acquire);
        if (current == static_cast<int>(SampleLoadState::previewing)
            && !preview
            && std::strcmp(path, sampleRequestPath.data()) == 0) {
            if (!fromClip) pushClipUndo(activeClip);
            if (sampleRequestLane != lane) {
                // Keep the old preview's already-mixed tail when changing sides.
                beginPreviewTransitionTail();
                previewActive = false;
                previewStopRequested = false;
                previewFadeOutRemaining = 0u;
            } else stopPreviewWithFade();
            sampleRequestLane = lane;
            sampleRequestClip = ownerClip >= 0 ? ownerClip : activeClip;
            sampleRequestFromClip = fromClip;
            sampleRequestPreview = false;
            samplePreviewCancelled = false;
            sampleLoadState.store(static_cast<int>(SampleLoadState::ready),
                                  std::memory_order_release);
            return;
        }
        if (current == static_cast<int>(SampleLoadState::previewing)) {
            // The staging buffer is about to be reused, so retain a short
            // output tail even though the old preview cannot keep reading it.
            beginPreviewTransitionTail();
            previewActive = false;
            previewStopRequested = false;
            previewFadeOutRemaining = 0u;
            sampleLoadState.store(static_cast<int>(SampleLoadState::complete),
                                  std::memory_order_release);
        } else if (current == static_cast<int>(SampleLoadState::requested)
            || current == static_cast<int>(SampleLoadState::loading)
            || current == static_cast<int>(SampleLoadState::ready)
            || current == static_cast<int>(SampleLoadState::removing)
            || current == static_cast<int>(SampleLoadState::copying)) {
            setError("Wait for the current sample load");
            return;
        }
        std::array<char, kPersistencePathSize> destination{};
        if (materialFolder && !allocateCapturePath(activeClip, std::size_t(lane), "material",
                                                    destination.data(), destination.size())) {
            setSampleLoadError("Could not allocate a Material folder WAV");
            return;
        }
        if (!fromClip && !preview) pushClipUndo(activeClip);
        pthread_mutex_lock(&sampleWorkerMutex);
        sampleRequestLane = lane;
        sampleRequestClip = ownerClip >= 0 ? ownerClip : activeClip;
        sampleRequestFromClip = fromClip;
        sampleRequestPreview = preview;
        samplePreviewCancelled = false;
        samplePreviewLow=previewLow;samplePreviewHigh=previewHigh;
        sampleRequestFolder = {};
        if (materialFolder) {
            if (++materialFolderResult.request == 0) ++materialFolderResult.request;
            materialFolderResult.clip = sampleRequestClip;
            materialFolderResult.lane = lane + 1;
            materialFolderResult.status.store(SampleLoadState::requested, std::memory_order_release);
            sampleRequestPath = destination;
            std::snprintf(sampleRequestFolder.data(), sampleRequestFolder.size(), "%s", path);
            const char* leaf = std::strrchr(path, '/');
            std::snprintf(sampleLoadedName.data(), sampleLoadedName.size(), "%s", leaf ? leaf + 1 : path);
        } else {
            std::snprintf(sampleRequestPath.data(), sampleRequestPath.size(), "%s", path);
        }
        sampleLoadError[0] = '\0';
        sampleLoadState.store(static_cast<int>(SampleLoadState::requested),
                              std::memory_order_release);
        sampleWorkerSignaled = true;
        pthread_cond_signal(&sampleWorkerCondition);
        pthread_mutex_unlock(&sampleWorkerMutex);
    }

    bool requestClipPreparation(int clipIndex)
    {
        if (patternBusy()) return false;
        if (pendingCaptureSaveMask != 0u) { maintenanceRequested = true; return false; }
        if (!sampleWorkerReady || audioRecording() || clipIndex < 0
            || clipIndex >= static_cast<int>(clipSlots.size())) return false;
        const auto sampleState = static_cast<SampleLoadState>(
            sampleLoadState.load(std::memory_order_acquire));
        if (sampleState >= SampleLoadState::requested
            && sampleState <= SampleLoadState::copying) return false;
        const auto prepareState = static_cast<ClipPrepareState>(
            clipPrepareState.load(std::memory_order_acquire));
        if (prepareState == ClipPrepareState::requested
            || prepareState == ClipPrepareState::loading) return false;
        if(wantsPatternFade())stopPreviewWithFade();
        initializeClipIfNeeded(clipIndex);
        pthread_mutex_lock(&sampleWorkerMutex);
        bankPrepareSlots=clipSlots[clipIndex].bankSlots;
        clipPrepareRequest.store(clipIndex, std::memory_order_relaxed);
        preparedClip.store(-1, std::memory_order_relaxed);
        clipPrepareState.store(
            static_cast<int>(ClipPrepareState::requested),
            std::memory_order_release);
        sampleWorkerSignaled = true;
        pthread_cond_signal(&sampleWorkerCondition);
        pthread_mutex_unlock(&sampleWorkerMutex);
        return true;
    }

    bool clipPreparationInFlight() const
    {
        const auto state = static_cast<ClipPrepareState>(
            clipPrepareState.load(std::memory_order_acquire));
        return patternBusy() || partCaptureRecording || partCapturePublishing || state == ClipPrepareState::requested
            || state == ClipPrepareState::loading;
    }

    void queueClipSources(int clipIndex)
    {
        pendingClipSourceMask = 0u;
        if (clipIndex < 0
            || clipIndex >= static_cast<int>(clipSlots.size())) return;
        for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
            const ClipSlot& clip = clipSlots[static_cast<std::size_t>(clipIndex)];
            const char* path = clip.laneSourcePaths[lane].data();
            const char* label = clip.laneSourceLabels[lane].data();
            const LaneSourceKind kind = clip.laneSourceKinds[lane];
            if (kind == LaneSourceKind::empty) {
                if (engine.laneLoaded(lane)) {
                    engine.beginLaneRemoval(lane);
                    pendingClearMask |= 1u << lane;
                }
                currentLaneSourcePaths[lane][0] = '\0';
                currentLaneSourceKinds[lane] = LaneSourceKind::empty;
                std::snprintf(laneSourceLabels[lane].data(),
                              laneSourceLabels[lane].size(), "EMPTY");
                activeRegions[lane] = {};
                fileSliceMaps[lane] = {};
                ++laneRegionRevisions[lane];
                clearWaveform(lane);
                continue;
            }
            if (path[0] == '\0') continue;
            if (std::strcmp(path, currentLaneSourcePaths[lane].data()) == 0) {
                // Cached lane WAVs contain audio only. Restore their saved cue
                // map when the original source is already considered loaded.
                if (!fileSliceMaps[lane].count && engine.laneLoaded(lane)
                    && s3g_thru::validSliceMap(clip.sliceLanes[lane].file))
                    fileSliceMaps[lane] = clip.sliceLanes[lane].file;
                currentLaneSourceKinds[lane] = kind;
                if (label[0] != '\0') {
                    std::snprintf(laneSourceLabels[lane].data(),
                                  laneSourceLabels[lane].size(), "%s", label);
                }
                continue;
            }
            std::snprintf(pendingClipSourcePaths[lane].data(),
                          pendingClipSourcePaths[lane].size(), "%s", path);
            pendingClipSourceMask |= 1u << lane;
        }
    }

    void serviceClipSourceQueue()
    {
        if (partCapturePublishing || pendingClipSourceMask == 0u || !sampleWorkerReady) return;
        const int loadState = sampleLoadState.load(std::memory_order_acquire);
        if (loadState == static_cast<int>(SampleLoadState::requested)
            || loadState == static_cast<int>(SampleLoadState::loading)
            || loadState == static_cast<int>(SampleLoadState::ready)
            || loadState == static_cast<int>(SampleLoadState::removing)
            || loadState == static_cast<int>(SampleLoadState::copying)) return;
        for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
            if ((pendingClipSourceMask & (1u << lane)) == 0u) continue;
            pendingClipSourceMask &= ~(1u << lane);
            requestLibrarySample(static_cast<int>(lane),
                                 pendingClipSourcePaths[lane].data(), true,
                                 activeClip);
            break;
        }
    }

    void serviceSampleLoad()
    {
        if (pendingCaptureSaveMask != 0u && !sampleRequestPreview) return;
        auto state = static_cast<SampleLoadState>(
            sampleLoadState.load(std::memory_order_acquire));
        if (state == SampleLoadState::ready) {
            if (audioRecording()) return;
            if (sampleRequestPreview) {
                if(!sampleStageFrames){setSampleLoadError("Sample contains no audio");return;}
                if (samplePreviewCancelled) {
                    sampleRequestPreview = false;
                    samplePreviewCancelled = false;
                    previewActive = false;
                    sampleLoadState.store(
                        static_cast<int>(SampleLoadState::complete),
                        std::memory_order_release);
                    return;
                }
                previewFrame=std::min(sampleStageFrames-1u,static_cast<std::size_t>(std::llround(samplePreviewLow*sampleStageFrames)));
                const auto end=std::max(previewFrame+1u,std::min(sampleStageFrames,static_cast<std::size_t>(std::llround(samplePreviewHigh*sampleStageFrames))));
                previewEndFrame=end==sampleStageFrames?0u:end;
                previewEdgeFrames=std::max<std::size_t>(1u,std::min(previewFadeFrames,(end-previewFrame)/2u));
                const auto owner=static_cast<std::size_t>(sharedDual?splitFocus:isQuad()?sampleRequestLane:sampleRequestLane/2);
                previewPartGainState=splitEnabled?splitFrameGain[owner].back():1.0f;
                previewActive = true;
                previewStopRequested = false;
                previewFadeInRemaining = previewEdgeFrames;
                previewFadeOutRemaining = 0u;
                sampleLoadState.store(static_cast<int>(SampleLoadState::previewing),
                                      std::memory_order_release);
                return;
            }
            closeSliceEditor();
            sampleApplyLane = sampleRequestLane;
            sampleCopyFrame = 0u;
            sampleRemovalRequested = false;
            pendingClearMask |= 1u << sampleApplyLane;
            sampleLoadState.store(static_cast<int>(SampleLoadState::removing),
                                  std::memory_order_release);
            state = SampleLoadState::removing;
        }
        if (state == SampleLoadState::removing) {
            const std::size_t lane = static_cast<std::size_t>(sampleApplyLane);
            if (engine.laneLoaded(lane) && !sampleRemovalRequested) {
                sampleRemovalRequested = engine.beginLaneRemoval(lane);
            }
            if (engine.laneLoaded(lane)) return;
            for (const auto& voice : voices) {
                if (voice.engine.laneLoaded(lane)) return;
            }
            sampleLoadState.store(static_cast<int>(SampleLoadState::copying),
                                  std::memory_order_release);
            state = SampleLoadState::copying;
        }
        if (state != SampleLoadState::copying) return;
        const std::size_t lane = static_cast<std::size_t>(sampleApplyLane);
        float* destinationLeft = engine.writableLane(lane, 0u);
        float* destinationRight = engine.writableLane(lane, 1u);
        const float* sourceLeft = partCapturePublishing ? partCaptureStorage.get() : sampleStage.get();
        const float* sourceRight = sourceLeft + laneCapacityFrames;
        const std::size_t end = std::min(
            sampleStageFrames, sampleCopyFrame + kLibraryCopyFrames);
        std::copy(sourceLeft + sampleCopyFrame, sourceLeft + end,
                  destinationLeft + sampleCopyFrame);
        std::copy(sourceRight + sampleCopyFrame, sourceRight + end,
                  destinationRight + sampleCopyFrame);
        sampleCopyFrame = end;
        if (sampleCopyFrame < sampleStageFrames) return;
        if (!engine.adoptLane(lane, sampleStageFrames, sampleStageRate)) {
            pendingClearMask &= ~(1u << lane);
            if (materialFolderLoadPending()) setMaterialFolderLoadError("Could not adopt loaded sample");
            else setSampleLoadError("Could not adopt loaded sample");
            return;
        }
        installRegionMap(lane, sampleStageRegions);
        fileSliceMaps[lane]=sampleStageFileSlices;
        pendingClearMask &= ~(1u << lane);
        waveMinimum[lane] = sampleStageWaveMinimum;
        waveMaximum[lane] = sampleStageWaveMaximum;
        waveDirtyMask &= ~(1u << lane);
        waveTextDirty = true;
        std::snprintf(laneSourceLabels[lane].data(), laneSourceLabels[lane].size(),
                      "%.*s",
                      static_cast<int>(laneSourceLabels[lane].size() - 1u),
                      sampleLoadedName.data());
        currentLaneSourcePaths[lane] = sampleRequestPath;
        const int owner = clampValue(sampleRequestClip, 0,
                                     static_cast<int>(kClipSlotCount) - 1);
        if (!sampleRequestFromClip) {
            ClipSlot& clip = clipSlots[static_cast<std::size_t>(owner)];
            clip.sliceLanes[lane]={};clip.sliceLanes[lane].file=fileSliceMaps[lane];
            clip.laneSourceKinds[lane] = LaneSourceKind::file;
            clip.laneSourcePaths[lane] = sampleRequestPath;
            std::snprintf(clip.laneSourceLabels[lane].data(),
                          clip.laneSourceLabels[lane].size(), "%.*s",
                          static_cast<int>(clip.laneSourceLabels[lane].size() - 1u),
                          sampleLoadedName.data());
            clip.occupied = true;
            currentLaneSourceKinds[lane] = LaneSourceKind::file;
            markPersistentStateDirty();
        } else {
            const ClipSlot& clip = clipSlots[static_cast<std::size_t>(owner)];
            if(!fileSliceMaps[lane].count)fileSliceMaps[lane]=clip.sliceLanes[lane].file;
            currentLaneSourceKinds[lane] = clip.laneSourceKinds[lane];
            if (clip.laneSourceLabels[lane][0] != '\0') {
                laneSourceLabels[lane] = clip.laneSourceLabels[lane];
            }
        }
        if(partCapturePublishing) {
            completedRecordingLane(lane);
            partCapturePublishing=false;
        }
        composerPanelWaveVersion.fetch_add(1,std::memory_order_relaxed);
        if (materialFolderLoadPending())
            materialFolderResult.status.store(SampleLoadState::complete, std::memory_order_release);
        sampleLoadState.store(static_cast<int>(SampleLoadState::complete),
                              std::memory_order_release);
    }

    void beginVoiceAttack(PlaybackVoice& voice)
    {
        voice.panicRelease = false;
        voice.boreExcitation=0.f;
        voice.borePressureRelease=false;
        voice.envelope = clampValue(voice.envelope, 0.0f, 1.0f);
        voice.envelopeStageStart = voice.envelope;
        voice.envelopeStageFrames = 0u;
        voice.envelopeDurationSet = false;
        voice.envelopeStage = AmpEnvelopeStage::attack;
    }

    void beginVoiceRelease(PlaybackVoice& voice)
    {
        if (!voice.active || voice.envelopeStage == AmpEnvelopeStage::idle
            || voice.envelopeStage == AmpEnvelopeStage::release) return;
        voice.panicRelease = false;
        voice.envelope = clampValue(voice.envelope, 0.0f, 1.0f);
        voice.envelopeStageStart = voice.envelope;
        voice.envelopeStageFrames = 0u;
        voice.envelopeDurationSet = false;
        voice.envelopeStage = AmpEnvelopeStage::release;
    }

    void serviceBoreEnvelope(PlaybackVoice& voice, const Engine::Controls& effective)
    {
        using s3g_thru_bore::breath;
        if(!voice.held)return;
        const bool bore=voice.bankAsset<0&&effective.algorithm==Engine::PlaybackAlgorithm::bore;
        if(bore&&voice.boreTarget[breath]<=0.f) {
            if(!voice.borePressureRelease) {
                voice.borePressureRelease=true;
                if(voice.boreExcitation>0.f)beginVoiceRelease(voice);
                else voice.envelopeStage=AmpEnvelopeStage::idle;
            }
            return;
        }
        if(voice.borePressureRelease) {
            if(bore&&voice.envelopeStage==AmpEnvelopeStage::idle&&voice.boreExcitation>0.f)
                voice.engine.retrigger(false);
            beginVoiceAttack(voice);
        }
        if(bore)voice.boreExcitation=effective.boreGesture[breath];
    }

    void beginVoiceStealTransition(PlaybackVoice& voice)
    {
        // A second trigger can arrive while the first replacement is already
        // fading. Keep the original audible controls and the current fade
        // position; restarting either would raise the outgoing signal again.
        if (voice.stealPending) return;
        voice.stealControls = effectiveControls(voice);
        voice.materialTail = voice.material;
        if (voice.held && !voice.clipOwned && voice.material.legato) clearMaterialTouches();
        voice.stealPan=voice.panState;voice.stealTone=voiceToneAmount(voice);
        voice.stealOutputGain = controlLfoOutputGain(voice.part,voice.clipOwned?clipOutputGain:outputGain)*voice.midiGain*windOutputGain(voice);
        voice.stealFadeRemaining = voiceStealFadeFrames;
        voice.stealPending = true;
    }

    void completeVoiceStealTransition(PlaybackVoice& voice)
    {
        if (!voice.stealPending) return;
        voice.stealPending = false;
        voice.stochasticListenLevel = 0;
        voice.stealFadeRemaining = 0u;
        voice.envelope = 0.0f;
        voice.envelopeStageStart = 0.0f;
        voice.envelopeStageFrames = 0u;
        voice.envelopeStageDuration = 0u;
        voice.envelopeDurationSet = false;
        voice.envelopeStage = AmpEnvelopeStage::idle;

        // A note released during the short steal transition never became
        // audible, so retire it instead of manufacturing a late attack.
        if (!voice.held) {
            voice.active = false;
            voice.note = -1;
            voice.sourcePad = -1;
            voice.clipOwned = false;
            voice.clipNoteIndex = -1;
            voice.engine.stopPlayback();
            return;
        }

        voice.gainState = controlLfoOutputGain(voice.part,voice.clipOwned?clipOutputGain:outputGain)*voice.midiGain*windOutputGain(voice);
        voice.panState=voicePanTarget(voice);voice.pressureToneState={};voice.pressureToneMix=0;voice.pressureToneCoefficient=1;
        voice.envelopeSustain = clampValue(
            (voice.clipOwned ? clipControls : controls).ampSustain,
            0.0f, 1.0f);
        // The outgoing reader is silent now. Resetting it as an inaudible
        // retrigger avoids both the engine's reuse transition and any old
        // pitch/lane state leaking into the replacement note.
        voice.engine.retrigger(false);
        if(voice.sequence.active)voice.engine.seekNormalized(voice.sequence.startPhase);
        beginVoiceAttack(voice);
    }

    float advanceVoiceEnvelope(
        PlaybackVoice& voice, const Engine::Controls& envelopeControls)
    {
        if(voice.sequence.active&&!voice.stealPending) {
            if(voice.sequence.elapsed>=voice.sequence.releaseAt&&voice.held){voice.held=false;beginVoiceRelease(voice);}
            if(voice.sequence.elapsed++>=voice.sequence.frames){voice.envelope=0;voice.envelopeStage=AmpEnvelopeStage::idle;voice.active=voice.held=false;return 0;}
        }
        voice.envelopeSustain += gainControlSlew
            * (clampValue(envelopeControls.ampSustain, 0.0f, 1.0f)
                - voice.envelopeSustain);
        // Zero-length segments may cross more than one breakpoint in a
        // single sample, so resolve them in a small bounded loop.
        for (int transition = 0; transition < 3; ++transition) {
            switch (voice.envelopeStage) {
                case AmpEnvelopeStage::attack: {
                    if (!voice.envelopeDurationSet) {
                        voice.envelopeStageDuration
                            = static_cast<std::uint32_t>(std::llround(
                                std::max(0.0f,
                                    envelopeControls.ampAttackMs)
                                * sampleRate / 1000.0f));
                        voice.envelopeDurationSet = true;
                    }
                    const std::uint32_t duration
                        = voice.envelopeStageDuration;
                    if (duration == 0u) {
                        voice.envelope = 1.0f;
                        voice.envelopeStageStart = 1.0f;
                        voice.envelopeStageFrames = 0u;
                        voice.envelopeDurationSet = false;
                        voice.envelopeStage = AmpEnvelopeStage::decay;
                        continue;
                    }
                    voice.envelopeStageFrames = std::min(
                        duration, voice.envelopeStageFrames + 1u);
                    const float phase = static_cast<float>(
                        voice.envelopeStageFrames)
                        / static_cast<float>(duration);
                    voice.envelope = voice.envelopeStageStart
                        + (1.0f - voice.envelopeStageStart) * phase;
                    if (voice.envelopeStageFrames >= duration) {
                        voice.envelope = 1.0f;
                        voice.envelopeStageStart = 1.0f;
                        voice.envelopeStageFrames = 0u;
                        voice.envelopeDurationSet = false;
                        voice.envelopeStage = AmpEnvelopeStage::decay;
                    }
                    return voice.envelope;
                }
                case AmpEnvelopeStage::decay: {
                    const float sustain = voice.envelopeSustain;
                    if (!voice.envelopeDurationSet) {
                        voice.envelopeStageDuration
                            = static_cast<std::uint32_t>(std::llround(
                                std::max(0.0f,
                                    envelopeControls.ampDecayMs)
                                * sampleRate / 1000.0f));
                        // A zero/very short decay must not drop from the
                        // attack peak to Sustain in one sample. Keep a 1 ms
                        // safety ramp only when there is a level difference.
                        if (std::abs(1.0f - sustain) > 1.0e-6f) {
                            voice.envelopeStageDuration = std::max(
                                voice.envelopeStageDuration,
                                static_cast<std::uint32_t>(std::max(1.0f,
                                    sampleRate * 0.001f)));
                        }
                        voice.envelopeDurationSet = true;
                    }
                    const std::uint32_t duration
                        = voice.envelopeStageDuration;
                    if (duration == 0u) {
                        voice.envelope = sustain;
                        voice.envelopeStageStart = sustain;
                        voice.envelopeStageFrames = 0u;
                        voice.envelopeDurationSet = false;
                        voice.envelopeStage = AmpEnvelopeStage::sustain;
                        continue;
                    }
                    voice.envelopeStageFrames = std::min(
                        duration, voice.envelopeStageFrames + 1u);
                    const float phase = static_cast<float>(
                        voice.envelopeStageFrames)
                        / static_cast<float>(duration);
                    voice.envelope = 1.0f + (sustain - 1.0f) * phase;
                    if (voice.envelopeStageFrames >= duration) {
                        voice.envelope = sustain;
                        voice.envelopeStageStart = sustain;
                        voice.envelopeStageFrames = 0u;
                        voice.envelopeDurationSet = false;
                        voice.envelopeStage = AmpEnvelopeStage::sustain;
                    }
                    return voice.envelope;
                }
                case AmpEnvelopeStage::sustain:
                    voice.envelope = voice.envelopeSustain;
                    return voice.envelope;
                case AmpEnvelopeStage::release: {
                    if (!voice.envelopeDurationSet) {
                        const std::uint32_t requested
                            = static_cast<std::uint32_t>(std::llround(
                                std::max(0.0f,
                                    envelopeControls.ampReleaseMs)
                                * sampleRate / 1000.0f));
                        voice.envelopeStageDuration = voice.sequence.active&&!voice.stealPending&&!voice.panicRelease
                            ?std::uint32_t(std::max<std::uint64_t>(1,voice.sequence.frames-voice.sequence.releaseAt))
                            :std::max(
                            voice.panicRelease ? static_cast<std::uint32_t>(sampleRate * .005f) : requested,
                            static_cast<std::uint32_t>(previewFadeFrames));
                        voice.envelopeDurationSet = true;
                    }
                    const std::uint32_t duration
                        = voice.envelopeStageDuration;
                    voice.envelopeStageFrames = std::min(
                        duration, voice.envelopeStageFrames + 1u);
                    const float phase = static_cast<float>(
                        voice.envelopeStageFrames)
                        / static_cast<float>(duration);
                    voice.envelope = voice.envelopeStageStart * (1.0f - phase);
                    if (voice.envelopeStageFrames >= duration) {
                        voice.envelope = 0.0f;
                        voice.envelopeStage = AmpEnvelopeStage::idle;
                    }
                    return voice.envelope;
                }
                case AmpEnvelopeStage::idle:
                    voice.envelope = 0.0f;
                    return 0.0f;
            }
        }
        return voice.envelope;
    }

    // No file I/O; voices retain their click-safe release and stealing fades.
    void panic()
    {
        synthPreviewWanted=false;
        finishBankCapture();
        postPatternCommand(3);finishPatternFade();
        allNotesOff();
        if (clipRecording) finishClipRecording();
        setClipPlaying(false);
        clipLaunchPending = false; queuedClip = -1; chainNextSlot = -1;
        clipNeedsStart = false;
        stopPreviewWithFade();
        for (auto& voice : voices) {
            if (!voice.active) continue;
            voice.panicRelease = true; // Held=false retires pending steals at their existing fade boundary.
            voice.envelopeStageStart = voice.envelope;
            voice.envelopeStageFrames = 0u; voice.envelopeDurationSet = false;
            voice.envelopeStage = AmpEnvelopeStage::release;
        }
    }

    void allNotesOff()
    {
        releaseSequenceMidi();
        materialTouches = {};
        materialClipPads = {};
        clearMidiKeyState();
        clearLayersTouches();
        heldKeys={};
        cancelPerformanceGestures();
        if (clipRecording) {
            ClipSlot* clip = activeClipSlot();
            if (clip) {
                for (std::size_t key = 0u;
                     key < clipOpenNoteIndices.size(); ++key) {
                    const int index = clipOpenNoteIndices[key];
                    if (index < 0
                        || index >= static_cast<int>(clip->clipNoteCount)) {
                        continue;
                    }
                    const double elapsed = std::max(1.0,
                        clipCaptureAbsoluteMs() - clipOpenNoteStarts[key]);
                    const std::uint32_t maximum = clip->clipDurationMs != 0u
                        ? clip->clipDurationMs : kClipMaximumDurationMs;
                    clip->clipNotes[static_cast<std::size_t>(index)].durationMs =
                        static_cast<std::uint32_t>(clampValue(
                            elapsed, 1.0, static_cast<double>(maximum)));
                }
                clipOpenNoteIndices.fill(-1);
            }
        }
        padMappedNotes.fill(-1);
        latchedPadNotes.fill(-1);
        latchedPadDeadlines.fill(0u);
        ignorePadRelease.fill(false);
        activeNote = -1;
        for (auto& voice : voices) {
            voice.held = false;
            beginVoiceRelease(voice);
        }
        for (auto& roll : rolls) {
            roll.held = false;
            roll.target = 0.0f;
        }
    }

    void updateActiveNote()
    {
        activeNote = -1;
        std::uint32_t newestAge = 0u;
        for (const auto& voice : voices) {
            if (voice.active && voice.held && !voice.clipOwned && !voice.sliceAudition
                && voice.age >= newestAge) {
                activeNote = voice.note;
                newestAge = voice.age;
            }
        }
        for (const auto& roll : rolls) {
            if (roll.active && roll.held && !roll.clipOwned
                && roll.age >= newestAge) {
                activeNote = roll.note;
                newestAge = roll.age;
            }
        }
    }

    void clearPadMappingForVoice(const PlaybackVoice& voice)
    {
        if (voice.sourcePad < 0
            || voice.sourcePad >= static_cast<int>(padMappedNotes.size())) {
            return;
        }
        const std::size_t pad = static_cast<std::size_t>(voice.sourcePad);
        if (padMappedNotes[pad] == voice.note) padMappedNotes[pad] = -1;
        if (latchedPadNotes[pad] == voice.note) {
            latchedPadNotes[pad] = -1;
            latchedPadDeadlines[pad] = 0u;
        }
    }

    PlaybackVoice* findHeldVoiceForNote(int note, int sourcePad)
    {
        for (auto& voice : voices) {
            if (voice.active && !voice.sliceAudition && voice.held && !voice.clipOwned && voice.note == note
                && voice.sourcePad == sourcePad
                && (!splitEnabled || sourcePad >= 0 || voice.part == midiPart)) {
                return &voice;
            }
        }
        return nullptr;
    }

    PlaybackVoice& allocateVoice(int note, int sourcePad)
    {
        const int owner = splitEnabled ? partForInput(sourcePad) : 0;
        if (PlaybackVoice* existing = findHeldVoiceForNote(note, sourcePad)) {
            return *existing;
        }
        for (auto& voice : voices) {
            if ((!splitEnabled || voice.part == owner) && !voice.active) return voice;
        }
        PlaybackVoice* oldest = &voices[splitEnabled ? static_cast<std::size_t>(owner) * voicesPerPart() : 0u];
        for (auto& voice : voices) {
            if (splitEnabled && voice.part != owner) continue;
            if (!voice.held && oldest->held) oldest = &voice;
            else if (voice.held == oldest->held && voice.age < oldest->age) oldest = &voice;
        }
        return *oldest;
    }

    std::size_t chooseVariationLane(int velocity, int part = -1)
    {
        if (part < 0) part = splitFocus;
        const auto& sourceControls = liveControlsForPart(part);
        std::array<std::size_t, kLaneCount> loaded {};
        std::size_t count = 0u;
        for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
            if (engine.laneLoaded(lane) && (!splitEnabled || partOwnsLane(part,lane))) loaded[count++] = lane;
        }
        if (count == 0u) return 0u;
        std::size_t choice = 0u;
        const auto variation = static_cast<LaneVariation>(settingsForPart(part).variation);
        auto& counter = splitEnabled ? splitVariationCounter[part] : variationCounter;
        auto& last = splitEnabled ? splitLastVariationLane[part] : lastVariationLane;
        switch (variation) {
            case LaneVariation::cycle:
                choice = counter++ % count;
                break;
            case LaneVariation::random:
            case LaneVariation::noRepeat: {
                performanceRandom ^= performanceRandom << 13u;
                performanceRandom ^= performanceRandom >> 17u;
                performanceRandom ^= performanceRandom << 5u;
                choice = performanceRandom % count;
                if (variation == LaneVariation::noRepeat && count > 1u
                    && static_cast<int>(loaded[choice]) == last) {
                    choice = (choice + 1u) % count;
                }
                break;
            }
            case LaneVariation::velocity:
                choice = std::min<std::size_t>(count - 1u,
                    static_cast<std::size_t>(clampValue(velocity, 1, 127))
                        * count / 128u);
                break;
            case LaneVariation::manual: {
                const std::size_t requested = static_cast<std::size_t>(clampValue(
                    static_cast<int>(std::lround(sourceControls.manualLane + (splitEnabled && !sharedDual ? static_cast<float>(firstLaneForPart(part)) : 0.0f))), 0, 3));
                for (std::size_t index = 0u; index < count; ++index) {
                    if (loaded[index] == requested) choice = index;
                }
                break;
            }
        }
        last = static_cast<int>(loaded[choice]);
        return loaded[choice];
    }

    ClipSlot* activeClipSlot()
    {
        if(patternRenderOnly)return &clipSlots[0];
        return activeClip >= 0
                && activeClip < static_cast<int>(clipSlots.size())
            ? &clipSlots[static_cast<std::size_t>(activeClip)] : nullptr;
    }

    const ClipSlot* activeClipSlot() const
    {
        if(patternRenderOnly)return &clipSlots[0];
        return activeClip >= 0
                && activeClip < static_cast<int>(clipSlots.size())
            ? &clipSlots[static_cast<std::size_t>(activeClip)] : nullptr;
    }

    double captureElapsedMs() const
    {
        const std::uint64_t now = renderClockSamples.load(
            std::memory_order_relaxed);
        const std::uint64_t elapsed = now >= clipRecordStartSample
            ? now - clipRecordStartSample : 0u;
        return static_cast<double>(elapsed) * 1000.0
            / static_cast<double>(std::max(1.0f, sampleRate));
    }

    double clipCaptureAbsoluteMs() const
    {
        return clipAbsolutePositionMs;
    }

    std::uint32_t clipCaptureTimeMs() const
    {
        const ClipSlot* clip = activeClipSlot();
        const double absolute = clipCaptureAbsoluteMs();
        if (!clipReplacing && clip
            && clip->clipDurationMs >= kClipMinimumDurationMs) {
            return static_cast<std::uint32_t>(std::fmod(
                std::max(0.0, absolute),
                static_cast<double>(clip->clipDurationMs)));
        }
        return static_cast<std::uint32_t>(clampValue(
            absolute, 0.0, static_cast<double>(kClipMaximumDurationMs)));
    }

    int clipCaptureKey(int note, int sourcePad, int part = -1) const
    {
        if(part<0)part=midiPart;
        return sourcePad >= 0 && sourcePad < 32 ? sourcePad
            : 32 + (sourcePad==-2?512:0) + (splitEnabled ? part*128 : 0) + clampValue(note,0,127);
    }

    static std::size_t clipPointLane(const ClipPoint& point)
    {
        if(point.type==ClipPointType::timing)return point.sourcePad==0&&(point.parameter&255u)==0?kClipTimingOffset:kClipCurveLaneCount;
        if(point.type==ClipPointType::sourceParameter)return point.sourcePad<4&&(point.parameter&255u)<s3g_thru_source::fields?kClipSourceOffset+point.sourcePad*s3g_thru_source::fields+(point.parameter&255u):kClipCurveLaneCount;
        if(point.type==ClipPointType::resonDensity)return point.sourcePad<4u&&(point.parameter&255u)==0u?kClipResonDensityOffset+point.sourcePad:kClipCurveLaneCount;
        if(point.type==ClipPointType::scannedParameter)return point.sourcePad<16&&(point.parameter&255u)<s3g_thru_scanned::fields?kClipScannedOffset+point.sourcePad*s3g_thru_scanned::fields+(point.parameter&255u):kClipCurveLaneCount;
        if(point.type==ClipPointType::fmParameter)return point.sourcePad<16&&(point.parameter&255u)<s3g_thru_fm::fields?kClipFmOffset+point.sourcePad*s3g_thru_fm::fields+(point.parameter&255u):kClipCurveLaneCount;
        if(point.type==ClipPointType::noiseParameter)return point.sourcePad<16&&(point.parameter&255u)<s3g_thru_noise::fields?kClipNoiseOffset+point.sourcePad*s3g_thru_noise::fields+(point.parameter&255u):kClipCurveLaneCount;
        if(point.type==ClipPointType::partialsParameter)return point.sourcePad<16&&(point.parameter&255u)<s3g_thru_partials::fields?kClipPartialsOffset+point.sourcePad*s3g_thru_partials::fields+(point.parameter&255u):kClipCurveLaneCount;
        if(point.type==ClipPointType::resonParameter)return point.sourcePad<16&&(point.parameter&255u)<s3g_thru_reson::fields?kClipResonOffset+point.sourcePad*s3g_thru_reson::fields+(point.parameter&255u):kClipCurveLaneCount;
        if(point.type==ClipPointType::boreParameter)return point.sourcePad<16&&(point.parameter&255u)<s3g_thru_bore::fields?kClipBoreOffset+point.sourcePad*s3g_thru_bore::fields+(point.parameter&255u):kClipCurveLaneCount;
        if(point.type==ClipPointType::lowformParameter)return point.sourcePad<16&&(point.parameter&255u)<s3g_thru_lowform::fields?kClipLowformOffset+point.sourcePad*s3g_thru_lowform::fields+(point.parameter&255u):kClipCurveLaneCount;
        if(point.type==ClipPointType::tableParameter)return point.sourcePad<16&&(point.parameter&255u)<s3g_thru_table::fields?kClipTableOffset+point.sourcePad*s3g_thru_table::fields+(point.parameter&255u):kClipCurveLaneCount;
        if(point.type==ClipPointType::sequenceLane) {
            const auto field=point.parameter&255u;
            return point.sourcePad<4u&&field<s3g_thru_sequence::laneFields
                ?kClipSequenceOffset+s3g_thru_sequence::laneCurveOffset(point.sourcePad,field)
                :kClipCurveLaneCount;
        }
        if(point.type==ClipPointType::pooledLfo)return point.sourcePad<8u&&(point.parameter&255u)<11u?kClipPooledLfoOffset+point.sourcePad*11u+(point.parameter&255u):kClipCurveLaneCount;
        if(point.type==ClipPointType::controlLfo)return point.sourcePad<4u&&(point.parameter&255u)<18u?kClipLfoOffset+point.sourcePad*18u+(point.parameter&255u):kClipCurveLaneCount;
        if(point.type==ClipPointType::sequenceRecipe)return sequenceRecipeCurve(point.sourcePad,point.parameter&255u);
        if(point.type==ClipPointType::layersParameter)return (point.sourcePad<6u && (point.parameter&255u)<192u && point.sourcePad*192u+(point.parameter&255u)<LayerPatch::size)?kClipLayersOffset+point.sourcePad*192u+(point.parameter&255u):kClipCurveLaneCount;
        if(point.type==ClipPointType::layersBaseline)return kClipCurveLaneCount;
        if(point.type==ClipPointType::midiExpression)return midiExpressionLane(point.sourcePad,point.parameter&255u);
        if(point.type==ClipPointType::notePressure)return point.sourcePad<4u&&(point.parameter&255u)<128u?kClipNotePressureOffset+point.sourcePad*128u+(point.parameter&255u):kClipCurveLaneCount;
        if (point.type == ClipPointType::partParameter) {
            const std::size_t p=point.parameter&255u;
            return p<kLockParameterCount && point.sourcePad<4u
                ? kClipPartParameterOffset+static_cast<std::size_t>(point.sourcePad)*kLockParameterCount+p : kClipCurveLaneCount;
        }
        if(point.type==ClipPointType::stackPath)
            return point.sourcePad<5u && (point.parameter&255u)<50u ? kClipStackPathOffset+point.sourcePad*50u+(point.parameter&255u) : kClipCurveLaneCount;
        if(point.type==ClipPointType::performance)
            return point.sourcePad<4u && (point.parameter&255u)<9u ? kClipPerformanceOffset+point.sourcePad*9u+(point.parameter&255u) : kClipCurveLaneCount;
        if(point.type==ClipPointType::partHold)
            return point.sourcePad<4u ? kClipPartHoldOffset+point.sourcePad : kClipCurveLaneCount;
        if (point.type == ClipPointType::parameter) {
            const std::size_t parameter = point.parameter & 0xffu;
            return parameter < kLockParameterCount
                ? parameter
                : kClipCurveLaneCount;
        }
        if (point.type == ClipPointType::pressure) {
            return point.sourcePad < 32u
                ? kClipPressureLaneOffset
                    + static_cast<std::size_t>(point.sourcePad)
                : kClipCurveLaneCount;
        }
        if (point.type == ClipPointType::stackPosition) {
            return point.sourcePad < 32u
                ? kClipStackPositionLaneOffset
                    + static_cast<std::size_t>(point.sourcePad)
                : kClipCurveLaneCount;
        }
        if (point.type == ClipPointType::stackHold) {
            return kClipStackHoldLane;
        }
        if (point.type == ClipPointType::rollPosition) {
            return point.sourcePad < 32u
                ? kClipRollPositionLaneOffset
                    + static_cast<std::size_t>(point.sourcePad)
                : kClipCurveLaneCount;
        }
        if (point.type == ClipPointType::rollLanePosition) {
            return point.sourcePad < 32u
                ? kClipRollLanePositionLaneOffset
                    + static_cast<std::size_t>(point.sourcePad)
                : kClipCurveLaneCount;
        }
        return kClipCurveLaneCount;
    }

    static std::uint8_t clipPointTake(const ClipPoint& point)
    {
        return static_cast<std::uint8_t>(point.parameter >> 8u);
    }

    static std::uint16_t clipPointDescriptor(
        std::size_t parameter, std::uint8_t take)
    {
        return static_cast<std::uint16_t>(
            std::min<std::size_t>(parameter, kLockParameterCount - 1u)
            | (static_cast<std::uint16_t>(take) << 8u));
    }

    static void indexSortedClipPoints(ClipSlot& clip)
    {
        clip.clipPointStarts.fill(0u);
        clip.clipPointCounts.fill(0u);
        for (std::size_t index = 0u; index < clip.clipPointCount; ++index) {
            const std::size_t lane = clipPointLane(clip.clipPoints[index]);
            if (lane >= kClipCurveLaneCount) continue;
            if (clip.clipPointCounts[lane] == 0u) {
                clip.clipPointStarts[lane] =
                    static_cast<std::uint16_t>(index);
            }
            ++clip.clipPointCounts[lane];
        }
        std::uint16_t write=0;for(int i=0;i<clip.touchCount;++i){const auto& w=clip.touchSpans[i];bool found=false;if(w.lane<kClipCurveLaneCount)for(int p=clip.clipPointStarts[w.lane];p<int(clip.clipPointStarts[w.lane]+clip.clipPointCounts[w.lane]);++p)if(clipPointTake(clip.clipPoints[p])==w.take){found=true;break;}if(found)clip.touchSpans[write++]=w;}clip.touchCount=write;rebuildTouchLanes(clip);
    }

    // Sequence edits are authored values. With Record off, replacing just
    // the touched curve prevents a fresh Play from restoring old motion.
    template<std::size_t N>
    bool replaceSequenceAutomation(const std::array<std::size_t,N>& lanes,bool undo=false)
    {
        if(!sequenceMode()||clipRecording)return false;
        auto* clip=activeClipSlot();if(!clip||!clip->clipPointCount)return false;
        std::bitset<kClipCurveLaneCount> selected;bool found=false;
        for(const auto lane:lanes)if(lane<kClipCurveLaneCount){selected.set(lane);found|=clip->clipPointCounts[lane]>0;}
        if(!found)return false;
        if(undo)pushClipUndo(activeClip);
        std::size_t at=0;
        for(std::size_t i=0;i<clip->clipPointCount;++i){
            const auto lane=clipPointLane(clip->clipPoints[i]);
            if(lane<kClipCurveLaneCount&&selected.test(lane))continue;
            if(at!=i)clip->clipPoints[at]=clip->clipPoints[i];
            ++at;
        }
        clip->clipPointCount=std::uint16_t(at);clip->pointCapacityReached=false;
        indexSortedClipPoints(*clip);invalidateSequenceRecipePlayback();
        ++sequenceRevision;markPersistentStateDirty();return true;
    }
    bool replaceSequenceLaneAutomation(int part,int field)
    {
        std::array<std::size_t,3> curves{kClipSequenceOffset+s3g_thru_sequence::laneCurveOffset(part,field),kClipCurveLaneCount,kClipCurveLaneCount};
        // Changing UNIT also converts the recipe's duration bounds.
        if(field==8&&sequenceLive.tracks[part].generator.type){curves[1]=kClipRecipeOffset+part*20+16;curves[2]=kClipRecipeOffset+part*20+17;}
        return replaceSequenceAutomation(curves,true);
    }
    void replaceSequenceLockAutomation(int parameter,bool capturePosition=false)
    {
        if(!sequenceMode()||clipRecording||parameter<0||parameter>=int(kLockParameterCount))return;
        const bool local=splitEnabled&&splitPartParameter(std::size_t(parameter));
        const auto curve=[&](int p){return local?kClipPartParameterOffset+splitFocus*kLockParameterCount+p:std::size_t(p);};
        std::array<std::size_t,2> curves{curve(parameter),kClipCurveLaneCount};
        if(capturePosition&&parameter==int(LockParameter::formantFreeze))curves[1]=curve(int(LockParameter::formantFreezePosition));
        if(capturePosition&&parameter==int(LockParameter::stochasticSourceHold))curves[1]=curve(int(LockParameter::stochasticHoldPosition));
        if(capturePosition&&parameter==int(LockParameter::pulsarSourceHold))curves[1]=curve(int(LockParameter::pulsarHoldPosition));
        replaceSequenceAutomation(curves,true);
    }

    static void rebuildClipPointIndex(ClipSlot& clip)
    {
        for(int i=0;i<clip.clipPointCount;++i)if(!clip.clipPoints[i].editorId)clip.clipPoints[i].editorId=nextComposerEventId();
        std::sort(clip.clipPoints.begin(),
                  clip.clipPoints.begin() + clip.clipPointCount,
                  [](const ClipPoint& left, const ClipPoint& right) {
                      const std::size_t leftLane = clipPointLane(left);
                      const std::size_t rightLane = clipPointLane(right);
                      if(leftLane!=rightLane)return leftLane<rightLane;
                      if(left.timeMs!=right.timeMs)return left.timeMs<right.timeMs;
                      if(clipPointTake(left)!=clipPointTake(right))return clipPointTake(left)<clipPointTake(right);
                      return left.editorId<right.editorId;
                  });
        indexSortedClipPoints(clip);
    }

    bool monoKeyInput(int part, int sourcePad) const
    {
        if(sequenceMode())return false;
        const auto settings = settingsForPart(part);
        // External keys follow VOICE independently of the physical pad layout.
        // Non-key pad voices retain their separate polyphonic behavior.
        return settings.voiceMode != 0
            && (sourcePad < 0 || settings.mode == static_cast<int>(PadMode::keys)
                ||Engine::sourceFree(liveControlsForPart(part).algorithm));
    }

#include "thru_source_motion.inc"
#include "thru_table.inc"
#include "thru_scanned.inc"
#include "thru_fm.inc"
#include "thru_noise.inc"
#include "thru_partials.inc"
#include "thru_reson.inc"
#include "thru_lowform.inc"
#include "thru_bore.inc"
#include "thru_control_lfo.inc"

    void captureClipNoteOn(int note, int velocity, int sourcePad, int owner = -1,
                           int materialLane = -1, bool materialLegato = false, float materialPressure = 0)
    {
        ClipSlot* clip = activeClipSlot();
        if (!clipRecording || !clip || (composerRecordConfigured && !(composerRecordMask&1))) return;
        if (clip->clipNoteCount >= kClipNoteCapacity) {
            clip->noteCapacityReached = true;
            return;
        }
        if(!splitEnabled)owner=0;else if(owner<0)owner=partForInput(sourcePad);
        const int key = clipCaptureKey(note, sourcePad, owner);
        if (key < 0 || key >= static_cast<int>(clipOpenNoteIndices.size())) return;
        const std::size_t index = clip->clipNoteCount++;
        ClipNote& captured = clip->clipNotes[index];
        captured.editorId=nextComposerEventId();
        captured.startMs = clipCaptureTimeMs();
        captured.durationMs = 1u;
        captured.note = static_cast<std::uint8_t>(clampValue(note, 0, 127));
        captured.velocity = static_cast<std::uint8_t>(
            clampValue(velocity, 1, 127));
        captured.sourcePad = sourcePad >= 0 && sourcePad < 32
            ? static_cast<std::uint8_t>(sourcePad) : 255u;
        captured.take = clipRecordingTake;
        captured.part = splitEnabled ? static_cast<std::uint8_t>(owner+1) : 0u;
        captured.materialLane = materialLane >= 0 ? std::uint8_t(materialLane) : 255;
        captured.materialLegato = materialLegato;
        bool pressureFound=false;float recordPressure=0;
        captured.engineSlot=captured.engineAlgorithm=255;captured.engineVariation={};captured.initialPressure=0;
        const bool monoKeys=monoKeyInput(owner,sourcePad);
        if (materialLane >= 0) {
            captured.engineAlgorithm = std::uint8_t(controls.algorithm);
            captured.initialPressure = recordPressure = materialPressure;
            pressureFound = true;
        } else for(const auto& v:voices)if(v.active&&v.held&&!v.sliceAudition&&(!splitEnabled||v.part==owner)
            &&((v.note==note&&v.sourcePad==sourcePad)||(monoKeys&&monoKeyInput(owner,v.sourcePad)))&&!v.clipOwned) {
            captured.engineVariation=v.entryVariation;captured.initialPressure=v.pressureTarget;
            const int mode=settingsForPart(v.part).pressure;pressureFound=mode!=0;recordPressure=mode==1||mode==4?v.laneOffset:v.pressureTarget;
            captured.engineSlot=v.engineSlot>=0?static_cast<std::uint8_t>(v.engineSlot):255;
            captured.engineAlgorithm=v.assignedAlgorithm>=0?static_cast<std::uint8_t>(v.assignedAlgorithm):255;
            break;
        }
        clipOpenNoteIndices[static_cast<std::size_t>(key)] =
            static_cast<int>(index);
        clipOpenNoteStarts[static_cast<std::size_t>(key)] =
            clipCaptureAbsoluteMs();
        if(pressureFound)captureClipPoint(sourcePad>=0?ClipPointType::pressure:ClipPointType::notePressure,sourcePad>=0?0u:static_cast<std::size_t>(note),sourcePad>=0?sourcePad:owner,recordPressure);
    }

    void captureClipNoteOff(int note, int sourcePad, int part = -1)
    {
        ClipSlot* clip = activeClipSlot();
        if (!clipRecording || !clip) return;
        const int key = clipCaptureKey(note, sourcePad, part);
        if (key < 0 || key >= static_cast<int>(clipOpenNoteIndices.size())) return;
        const int index = clipOpenNoteIndices[static_cast<std::size_t>(key)];
        if (index >= 0 && index < static_cast<int>(clip->clipNoteCount)) {
            const double elapsed = std::max(1.0,
                clipCaptureAbsoluteMs()
                    - clipOpenNoteStarts[static_cast<std::size_t>(key)]);
            const std::uint32_t maximum = clip->clipDurationMs != 0u
                ? clip->clipDurationMs : kClipMaximumDurationMs;
            clip->clipNotes[static_cast<std::size_t>(index)].durationMs =
                static_cast<std::uint32_t>(clampValue(
                    elapsed, 1.0, static_cast<double>(maximum)));
        }
        clipOpenNoteIndices[static_cast<std::size_t>(key)] = -1;
    }

    void captureClipPoint(ClipPointType type, std::size_t parameter,
                          int sourcePad, float value, std::uint32_t timeOverride=0xffffffffu, bool forceEdge=false)
    {
        ClipSlot* clip = activeClipSlot();
        if (!clipRecording || !clip) return;
        const std::uint32_t time = timeOverride==0xffffffffu ? clipCaptureTimeMs() : timeOverride;
        std::size_t curveLane = kClipCurveLaneCount;
        if(type==ClipPointType::timing)curveLane=sourcePad==0&&parameter==0?kClipTimingOffset:kClipCurveLaneCount;
        if(type==ClipPointType::sourceParameter){curveLane=sourcePad>=0&&sourcePad<4&&parameter<s3g_thru_source::fields?kClipSourceOffset+sourcePad*s3g_thru_source::fields+parameter:kClipCurveLaneCount;}
        if(type==ClipPointType::resonDensity){curveLane=sourcePad>=0&&sourcePad<4&&parameter==0?kClipResonDensityOffset+sourcePad:kClipCurveLaneCount;}
        if(type==ClipPointType::scannedParameter){curveLane=sourcePad>=0&&sourcePad<16&&parameter<s3g_thru_scanned::fields?kClipScannedOffset+sourcePad*s3g_thru_scanned::fields+parameter:kClipCurveLaneCount;}
        if(type==ClipPointType::fmParameter){curveLane=sourcePad>=0&&sourcePad<16&&parameter<s3g_thru_fm::fields?kClipFmOffset+sourcePad*s3g_thru_fm::fields+parameter:kClipCurveLaneCount;}
        if(type==ClipPointType::noiseParameter){curveLane=sourcePad>=0&&sourcePad<16&&parameter<s3g_thru_noise::fields?kClipNoiseOffset+sourcePad*s3g_thru_noise::fields+parameter:kClipCurveLaneCount;}
        if(type==ClipPointType::partialsParameter){curveLane=sourcePad>=0&&sourcePad<16&&parameter<s3g_thru_partials::fields?kClipPartialsOffset+sourcePad*s3g_thru_partials::fields+parameter:kClipCurveLaneCount;}
        if(type==ClipPointType::resonParameter){curveLane=sourcePad>=0&&sourcePad<16&&parameter<s3g_thru_reson::fields?kClipResonOffset+sourcePad*s3g_thru_reson::fields+parameter:kClipCurveLaneCount;}
        if(type==ClipPointType::boreParameter){curveLane=sourcePad>=0&&sourcePad<16&&parameter<s3g_thru_bore::fields?kClipBoreOffset+sourcePad*s3g_thru_bore::fields+parameter:kClipCurveLaneCount;}
        if(type==ClipPointType::lowformParameter){curveLane=sourcePad>=0&&sourcePad<16&&parameter<s3g_thru_lowform::fields?kClipLowformOffset+sourcePad*s3g_thru_lowform::fields+parameter:kClipCurveLaneCount;}
        else if(type==ClipPointType::tableParameter){curveLane=sourcePad>=0&&sourcePad<16&&parameter<s3g_thru_table::fields?kClipTableOffset+sourcePad*s3g_thru_table::fields+parameter:kClipCurveLaneCount;}
        else if(type==ClipPointType::pooledLfo){curveLane=sourcePad>=0&&sourcePad<8&&parameter<11?kClipPooledLfoOffset+sourcePad*11+parameter:kClipCurveLaneCount;}
        else if(type==ClipPointType::controlLfo){curveLane=sourcePad>=0&&sourcePad<4&&parameter<18?kClipLfoOffset+sourcePad*18+parameter:kClipCurveLaneCount;}
        else if(type==ClipPointType::sequenceLane){curveLane=sourcePad>=0&&sourcePad<4&&parameter<s3g_thru_sequence::laneFields
            ?kClipSequenceOffset+s3g_thru_sequence::laneCurveOffset(sourcePad,parameter)
            :kClipCurveLaneCount;}
        else if(type==ClipPointType::sequenceRecipe){curveLane=sequenceRecipeCurve(sourcePad,int(parameter));}
        else if(type==ClipPointType::layersParameter){const auto index=sourcePad>=0?static_cast<std::size_t>(sourcePad)*192u+parameter:LayerPatch::size;curveLane=index<LayerPatch::size?kClipLayersOffset+index:kClipCurveLaneCount;}
        else if(type==ClipPointType::midiExpression) {curveLane=midiExpressionLane(sourcePad,int(parameter));}
        else if(type==ClipPointType::notePressure) {curveLane=sourcePad>=0&&sourcePad<4&&parameter<128u?kClipNotePressureOffset+sourcePad*128u+parameter:kClipCurveLaneCount;}
        else if(type==ClipPointType::stackPath) {
            curveLane=sourcePad>=0 && sourcePad<5 && parameter<50u ? kClipStackPathOffset+static_cast<std::size_t>(sourcePad)*50u+parameter : kClipCurveLaneCount;
        } else if(type==ClipPointType::performance) {
            curveLane=sourcePad>=0 && sourcePad<4 && parameter<9u
                ? kClipPerformanceOffset+static_cast<std::size_t>(sourcePad)*9u+parameter : kClipCurveLaneCount;
        } else if (type == ClipPointType::partParameter) {
            curveLane = sourcePad>=0 && sourcePad<4
                ? kClipPartParameterOffset+static_cast<std::size_t>(sourcePad)*kLockParameterCount+parameter : kClipCurveLaneCount;
        } else if(type==ClipPointType::partHold) {
            curveLane = sourcePad>=0 && sourcePad<4 ? kClipPartHoldOffset+static_cast<std::size_t>(sourcePad) : kClipCurveLaneCount;
        } else if (type == ClipPointType::parameter) {
            curveLane = std::min(parameter, kLockParameterCount - 1u);
        } else if (sourcePad >= 0 && sourcePad < 32) {
            const std::size_t pad = static_cast<std::size_t>(sourcePad);
            if (type == ClipPointType::pressure) {
                curveLane = kClipPressureLaneOffset + pad;
            } else if (type == ClipPointType::stackPosition) {
                curveLane = kClipStackPositionLaneOffset + pad;
            } else if (type == ClipPointType::rollPosition) {
                curveLane = kClipRollPositionLaneOffset + pad;
            } else if (type == ClipPointType::rollLanePosition) {
                curveLane = kClipRollLanePositionLaneOffset + pad;
            }
        } else if (type == ClipPointType::stackHold) {
            curveLane = kClipStackHoldLane;
        }
        if (curveLane >= kClipCurveLaneCount || !composerCaptureAllowed(type,curveLane)) return;
        if(timeOverride==0xffffffffu&&composerRecordSession&&!composerNotePoint(type)){
            ClipPoint point;point.type=type;point.sourcePad=sourcePad>=0?std::uint8_t(sourcePad):255;point.parameter=clipPointDescriptor(parameter,clipRecordingTake);point.timeMs=time;point.value=value;if(composerTouchSlot(curveLane)>=0)composerBeginTouch(point);
        }
        const float use = static_cast<float>(clip->clipPointCount)
            / static_cast<float>(kClipPointCapacity);
        const std::uint32_t minimumInterval = use >= 0.90f ? 40u
            : (use >= 0.75f ? 20u : 10u);
        const float minimumChange = type==ClipPointType::midiExpression ? .001f : use >= 0.90f ? 0.05f
            : (use >= 0.75f ? 0.03f : 0.02f);
        if (type == ClipPointType::pressure && sourcePad >= 0
            && sourcePad < static_cast<int>(clipLastPressureTimes.size())) {
            const std::size_t pad = static_cast<std::size_t>(sourcePad);
            const std::uint32_t previousTime = clipLastPressureTimes[pad];
            const float previousValue = clipLastPressureValues[pad];
            if (previousTime != 0xffffffffu && time >= previousTime
                && time - previousTime < minimumInterval
                && std::fabs(value - previousValue) < minimumChange) return;
            clipLastPressureTimes[pad] = time;
            clipLastPressureValues[pad] = value;
        }
        const bool formantEdge=type==ClipPointType::sequenceLane || type==ClipPointType::sequenceRecipe || ((type==ClipPointType::parameter || type==ClipPointType::partParameter)
            && (parameter==static_cast<std::size_t>(LockParameter::formantFreeze)
                || parameter==static_cast<std::size_t>(LockParameter::formantFreezePosition)
                || parameter==static_cast<std::size_t>(LockParameter::stochasticSourceHold)
                || parameter==static_cast<std::size_t>(LockParameter::stochasticHoldPosition)
                || parameter==static_cast<std::size_t>(LockParameter::pulsarSourceHold)
                || parameter==static_cast<std::size_t>(LockParameter::pulsarHoldPosition)));
        const int previousIndex = clipLastPointIndices[curveLane];
        if (previousIndex >= 0
            && previousIndex < static_cast<int>(clip->clipPointCount)) {
            ClipPoint& previous = clip->clipPoints[
                static_cast<std::size_t>(previousIndex)];
            if((type==ClipPointType::pressure||type==ClipPointType::notePressure||type==ClipPointType::midiExpression)&&time==previous.timeMs){previous.value=value;return;}
            if((type==ClipPointType::sourceParameter||type==ClipPointType::layersParameter||type==ClipPointType::tableParameter||type==ClipPointType::scannedParameter||type==ClipPointType::fmParameter||type==ClipPointType::noiseParameter||type==ClipPointType::resonParameter||type==ClipPointType::resonDensity||type==ClipPointType::lowformParameter||type==ClipPointType::boreParameter||type==ClipPointType::pooledLfo)&&time==previous.timeMs){previous.value=value;return;}
            if(formantEdge && !forceEdge && time>=previous.timeMs && value==previous.value)return;
            if(formantEdge && time==previous.timeMs){previous.value=value;return;}
            if (!formantEdge && !(forceEdge&&type==ClipPointType::timing) && time >= previous.timeMs
                && time - previous.timeMs < minimumInterval
                && std::fabs(value - previous.value) < minimumChange) {
                // Keep a fixed sampling window for Layers: moving its origin
                // on every fast encoder event could erase the entire gesture.
                if(type!=ClipPointType::layersParameter)previous.timeMs = time;
                previous.value = value;
                return;
            }
        }
        if (clip->clipPointCount >= kClipPointCapacity) {
            clip->pointCapacityReached = true;
            if (previousIndex >= 0
                && previousIndex < static_cast<int>(clip->clipPointCount)) {
                ClipPoint& endpoint = clip->clipPoints[
                    static_cast<std::size_t>(previousIndex)];
                endpoint.timeMs = time;
                endpoint.value = value;
            }
            return;
        }
        const std::size_t pointIndex = clip->clipPointCount++;
        ClipPoint& point = clip->clipPoints[pointIndex];
        point.editorId=nextComposerEventId();
        point.timeMs = time;
        point.value = value;
        point.parameter = clipPointDescriptor(parameter, clipRecordingTake);
        point.sourcePad = sourcePad >= 0 && sourcePad < 32
            ? static_cast<std::uint8_t>(sourcePad) : 255u;
        point.type = type;
        clipLastPointIndices[curveLane] = static_cast<int>(pointIndex);
    }

    void captureClipParameter(int parameter)
    {
        if (parameter < 0
            || parameter >= static_cast<int>(kLockParameterCount)) return;
        const bool local=splitEnabled && splitPartParameter(static_cast<std::size_t>(parameter));
        captureClipPoint(local?ClipPointType::partParameter:ClipPointType::parameter,
            static_cast<std::size_t>(parameter), local?splitFocus:-1,
            lockedValue(controls, outputGain,static_cast<std::size_t>(parameter)));
    }

    void seedFormantCapture(int part) {
        auto* clip=activeClipSlot();
        if(!clipRecording || !clipReplacing || !clip)return;
        for(const auto parameter:{LockParameter::formantFreeze,LockParameter::formantFreezePosition}) {
            const auto p=static_cast<std::size_t>(parameter);
            const auto lane=splitEnabled?kClipPartParameterOffset+part*kLockParameterCount+p:p;
            if(clipLastPointIndices[lane]<0)
                captureClipPoint(splitEnabled?ClipPointType::partParameter:ClipPointType::parameter,
                    p,splitEnabled?part:-1,splitEnabled?clip->splitValues[part][p]:clip->baseValues[p],0u);
        }
    }

    void setFormantFreeze(bool enabled) {
        seedFormantCapture(splitEnabled?splitFocus:0);
        if(enabled && controls.formantFreeze<.5f) {
            const int part=splitEnabled?splitFocus:0;
            const PlaybackVoice* reference=nullptr;
            for(const auto& voice:voices)
                if(voice.active && voice.part==part && (!reference || (voice.held&&!reference->held)
                    || (voice.held==reference->held && voice.age>reference->age)))reference=&voice;
            controls.formantFreezePosition=reference?reference->engine.normalizedPosition():clampValue(controls.locus,0.f,1.f);
            captureClipParameter(static_cast<int>(LockParameter::formantFreezePosition));
        }
        controls.formantFreeze=enabled?1.f:0.f;
    }

    void seedStochasticCapture(int part) {
        if(!clipRecording)return;
        const auto& program=splitEnabled?liveControlsForPart(part):controls;
        for(auto parameter:{LockParameter::stochasticSourceHold,LockParameter::stochasticHoldPosition}) {
            const auto index=static_cast<std::size_t>(parameter);
            const auto lane=splitEnabled?kClipPartParameterOffset+part*kLockParameterCount+index:index;
            if(clipLastPointIndices[lane]<0)captureClipPoint(splitEnabled?ClipPointType::partParameter:ClipPointType::parameter,index,splitEnabled?part:-1,lockedValue(program,outputGain,index),0);
        }
    }

    void setStochasticSourceHold(bool enabled) {
        const int part=splitEnabled?splitFocus:0;
        seedStochasticCapture(part);
        if(enabled&&controls.stochasticSourceHold<.5f) {
            const PlaybackVoice* reference=nullptr;
            for(const auto& voice:voices)if(voice.active&&(!splitEnabled||voice.part==part)
                && (voice.assignedAlgorithm>=0?voice.assignedAlgorithm:static_cast<int>(voice.engine.playbackAlgorithm()))==13
                && (!reference||(voice.held&&!reference->held)||(voice.held==reference->held&&voice.age>reference->age)))reference=&voice;
            controls.stochasticHoldPosition=reference?reference->engine.normalizedPosition():clampValue(controls.locus,0.f,1.f);
            captureClipParameter(static_cast<int>(LockParameter::stochasticHoldPosition));
        }
        controls.stochasticSourceHold=enabled?1.f:0.f;
        captureClipParameter(static_cast<int>(LockParameter::stochasticSourceHold));
    }

    void seedPulsarCapture(int part) {
        if(!clipRecording)return;
        const auto& program=splitEnabled?liveControlsForPart(part):controls;
        for(auto parameter:{LockParameter::pulsarSourceHold,LockParameter::pulsarHoldPosition}) {
            const auto index=static_cast<std::size_t>(parameter);
            const auto lane=splitEnabled?kClipPartParameterOffset+part*kLockParameterCount+index:index;
            if(clipLastPointIndices[lane]<0)captureClipPoint(splitEnabled?ClipPointType::partParameter:ClipPointType::parameter,index,splitEnabled?part:-1,lockedValue(program,outputGain,index),0);
        }
    }

    void setPulsarSourceHold(bool enabled) {
        const int part=splitEnabled?splitFocus:0;
        seedPulsarCapture(part);
        if(enabled&&controls.pulsarSourceHold<.5f) {
            const PlaybackVoice* reference=nullptr;
            for(const auto& voice:voices)if(voice.active&&(!splitEnabled||voice.part==part)
                && (voice.assignedAlgorithm>=0?voice.assignedAlgorithm:static_cast<int>(voice.engine.playbackAlgorithm()))==14
                && (!reference||(voice.held&&!reference->held)||(voice.held==reference->held&&voice.age>reference->age)))reference=&voice;
            controls.pulsarHoldPosition=reference?reference->engine.normalizedPosition():clampValue(controls.locus,0.f,1.f);
            captureClipParameter(static_cast<int>(LockParameter::pulsarHoldPosition));
        }
        controls.pulsarSourceHold=enabled?1.f:0.f;
        captureClipParameter(static_cast<int>(LockParameter::pulsarSourceHold));
    }

    float voiceLanePhaseOffset(const PlaybackVoice& voice) const
    {
        const auto cfg=settingsForPart(voice.part);
        return cfg.pressure==1||cfg.pressure==4
            ? clampValue(voice.laneOffset*cfg.engines.pressureDepth,0.0f,1.0f):0.0f;
    }

    float currentVoiceStackPhase(const PlaybackVoice& voice) const
    {
        if (voice.liveStackPhaseValid) return voice.liveStackPhase;
        if (voice.pressureBrakeHeld)return voice.pressureBrakePhase;
        if (voice.clipOwned && (splitEnabled ? splitClipControls[voice.part].laneScanPaused : clipControls.laneScanPaused)
            && voice.recordedStackPhaseValid) {
            return voice.recordedStackPhase;
        }
        return voice.engine.normalizedLaneScanPhase(
            voiceLanePhaseOffset(voice));
    }

    void storeLiveStackPosition(PlaybackVoice& voice, float phase)
    {
        phase = clampValue(phase, 0.0f, 1.0f);
        voice.liveStackPhase = phase;
        voice.liveStackPhaseValid = true;
        const int key = clipCaptureKey(voice.note, voice.sourcePad, voice.part);
        if (key < 0
            || key >= static_cast<int>(liveStackHoldPhases.size())) return;
        liveStackHoldPhases[static_cast<std::size_t>(key)] = phase;
        liveStackHoldPhaseValid[static_cast<std::size_t>(key)] = true;
    }

    void rememberLiveStackPosition(PlaybackVoice& voice)
    {
        storeLiveStackPosition(voice, currentVoiceStackPhase(voice));
    }

    void restoreLiveStackPosition(PlaybackVoice& voice)
    {
        voice.liveStackPhaseValid = false;
        const int key = clipCaptureKey(voice.note, voice.sourcePad, voice.part);
        if (key >= 0
            && key < static_cast<int>(liveStackHoldPhases.size())
            && liveStackHoldPhaseValid[static_cast<std::size_t>(key)]) {
            voice.liveStackPhase = liveStackHoldPhases[
                static_cast<std::size_t>(key)];
            voice.liveStackPhaseValid = true;
            return;
        }
        const auto effective = effectiveControls(voice);
        if (effective.algorithm == Engine::PlaybackAlgorithm::cutups) {
            const auto lane = voice.engine.initialCutupsLane(effective);
            if (lane < kLaneCount) {
                storeLiveStackPosition(voice, static_cast<float>(lane) / 3.0f);
                return;
            }
        }
        rememberLiveStackPosition(voice);
    }

    void captureClipStackPosition(const PlaybackVoice& voice)
    {
        if (voice.sourcePad < 0 || voice.sourcePad >= 32) return;
        captureClipPoint(ClipPointType::stackPosition, 0u,
                         voice.sourcePad, currentVoiceStackPhase(voice));
    }

    void captureActiveStackPositions()
    {
        for (const auto& voice : voices) {
            if (voice.active && voice.held && !voice.sliceAudition && (!splitEnabled || voice.part==splitFocus)) captureClipStackPosition(voice);
        }
    }

    void setStackScanPaused(bool paused)
    {
        if(!paused) setPerformanceValue(splitEnabled?splitFocus:0,8,0);
        if (paused == stackScanPaused) return;
        if (paused) {
            if (!splitEnabled) liveStackHoldPhaseValid.fill(false); else clearSplitHoldKeys(splitFocus);
            for (auto& voice : voices) {
                if (!splitEnabled || voice.part == splitFocus) voice.liveStackPhaseValid = false;
                if (voice.active && (!splitEnabled || voice.part == splitFocus)) rememberLiveStackPosition(voice);
            }
        }
        if (clipRecording) {
            captureClipPoint(splitEnabled?ClipPointType::partHold:ClipPointType::stackHold, 0u, splitEnabled?splitFocus:-1,
                             paused ? 1.0f : 0.0f);
            if (paused) captureActiveStackPositions();
        }
        stackScanPaused = paused;
        if (!paused) {
            if (!splitEnabled) liveStackHoldPhaseValid.fill(false); else clearSplitHoldKeys(splitFocus);
            for (auto& voice : voices) if (!splitEnabled || voice.part == splitFocus) voice.liveStackPhaseValid = false;
            if (splitEnabled) for (int key=0;key<32;++key)
                if (partForInput(key) == splitFocus) liveStackHoldPhaseValid[static_cast<std::size_t>(key)] = false;
        }
    }

    void noteOn(int note, int velocity, int sourcePad = -1,
                int materialCell = -1)
    {
        const bool material = materialCell >= 0;
        note = clampValue(note, 0, 127);
        velocity = clampValue(velocity, 1, 127);
        if(bankMode && partForInput(sourcePad)==1) {
            if(sourcePad>=0 || (note>=60&&note<76))
                startBankVoice(sourcePad>=0?localPad(sourcePad):note-60,sourcePad,velocity);
            return;
        }
        ++noteClock;
        const int owner=splitEnabled?partForInput(sourcePad):0;
        const int mode=settingsForPart(owner).voiceMode;
        const int key=sourcePad>=0?128+sourcePad:sourcePad==-2?160+note:note;
        heldKeys[owner][key]={note,velocity,sourcePad,noteClock};
        PlaybackVoice* mono=nullptr;
        if(!material && monoKeyInput(owner,sourcePad))for(auto& v:voices)
            if(v.material.lane < 0 && v.active && !v.sliceAudition && !v.clipOwned && v.part==owner && monoKeyInput(owner,v.sourcePad)
                && (!mono || v.age>mono->age))mono=&v;
        if(mode==2 && mono && mono->held) {
            mono->note=note;mono->sourcePad=sourcePad;mono->velocity=velocity;mono->age=noteClock;
            mono->sliceCached=false;
            if(sourcePad>=0){mono->midiExternal=false;mono->midiGain=1;mono->midiTarget={};mono->windTarget=kNeutralWind;mono->boreTarget=s3g_thru_bore::neutral;}
            captureClipNoteOn(note,velocity,sourcePad);updateActiveNote();return;
        }
        PlaybackVoice& voice = mono?*mono:allocateVoice(note, sourcePad);
        const bool reusingActiveVoice = voice.active;
        if (reusingActiveVoice) beginVoiceStealTransition(voice);
        voice.midiExternal=false;voice.midiGain=1;voice.midiTarget={};voice.midiValue={};
        voice.windTarget=voice.windValue=kNeutralWind;
        voice.boreTarget=voice.boreValue=s3g_thru_bore::neutral;
        voice.sequence={};voice.sliceCached=false;voice.sliceAudition=false;
        if ((!mode || material) && voice.active && !voice.clipOwned
            && (voice.note != note || voice.sourcePad != sourcePad)) {
            clearPadMappingForVoice(voice);
        }
        voice.material = {};
        if (material) {
            auto& source = voice.material;
            source.lane = int(selectedLane);
            source.clip = activeClip;
            source.project = projectSerial;
            source.revision = wavesetSourceRevisions[selectedLane];
            source.legato = materialLegatoEnabled();
            source.cursor.focus = materialCell;
            source.cursor.random = 0x4b12a61du + std::uint32_t(materialCell);
            voice.engineSlot = -1;
            voice.assignedAlgorithm = int(controls.algorithm);
            voice.entryVariation = {};
        } else assignVoiceEngine(voice,note);
        voice.note = note;
        voice.sourcePad = sourcePad;
        voice.velocity = velocity;
        voice.variantLane = voiceVariationLane(chooseVariationLane(velocity, voice.part),voice);
        const auto& ownerControls = liveControlsForPart(voice.part);
        voice.age = noteClock;
        voice.laneOffset = clampValue(ownerControls.manualLane / (splitEnabled && !sharedDual ? 1.0f : 3.0f), 0.0f, 1.0f);
        voice.cutLanePressure = 0.0f;
        voice.pressureTarget=voice.pressureState=0;voice.pressureBrakeHeld=false;
        voice.recordedStackPhase = 0.0f;
        voice.recordedStackPhaseValid = false;
        voice.liveStackPhase = 0.0f;
        voice.liveStackPhaseValid = false;
        if (!reusingActiveVoice) {
            voice.stochasticListenLevel = 0;
            voice.stealPending = false;
            voice.stealFadeRemaining = 0u;
            voice.panState=voicePanTarget(voice);voice.pressureToneState={};voice.pressureToneMix=0;voice.pressureToneCoefficient=1;
            voice.gainState = outputGain;
            voice.envelopeSustain = clampValue(
                ownerControls.ampSustain, 0.0f, 1.0f);
        }
        voice.active = true;
        voice.held = true;
        voice.clipOwned = false;
        voice.clipNoteIndex = -1;
        performanceLane = voice.laneOffset * 3.0f;
        if (!reusingActiveVoice) {
            beginVoiceAttack(voice);
            voice.engine.retrigger(false);
        }
        triggerControlLfos(voice.part);
        if (!material) {
            if (settingsForPart(voice.part).stackHold) restoreLiveStackPosition(voice);
            captureClipNoteOn(note, velocity, sourcePad);
            if (settingsForPart(voice.part).stackHold) captureClipStackPosition(voice);
        }
        updateActiveNote();
    }

    void noteOff(int note, int sourcePad = -1)
    {
        if(!midiReleasingExternal)postPatternCommand(0,note,sourcePad);
        note = clampValue(note, 0, 127);
        const int owner=splitEnabled?partForInput(sourcePad):0;
        const int key=sourcePad>=0?128+sourcePad:sourcePad==-2?160+note:note;
        heldKeys[owner][key]={};
        for (auto& voice : voices) {
            if (voice.active && !voice.sliceAudition && voice.held && !voice.clipOwned && voice.note == note
                && voice.sourcePad == sourcePad
                && (!splitEnabled || sourcePad >= 0 || voice.part == midiPart)) {
                const HeldKey* prior=nullptr;
                if(voice.material.lane < 0 && monoKeyInput(owner,sourcePad))
                    for(const auto& held:heldKeys[owner])if(held.note>=0 && monoKeyInput(owner,held.pad)
                        && (!prior || held.age>prior->age))prior=&held;
                if(prior) {
                    voice.sliceCached=false;
                    voice.note=prior->note;voice.sourcePad=prior->pad;voice.velocity=prior->velocity;
                    const auto expression=voice.midiValue;const auto wind=voice.windValue;const auto bore=voice.boreValue;
                    initializeMidiVoice(voice);voice.midiValue=expression;voice.windValue=wind;voice.boreValue=bore;
                    if(settingsForPart(owner).voiceMode==1){beginVoiceStealTransition(voice);}
                } else {voice.held = false;
                    if(voice.bankAsset<0 || bankSlots[voice.bankSlot].play==0)beginVoiceRelease(voice);
                }
            }
        }
        captureClipNoteOff(note, sourcePad);
        updateActiveNote();
    }

    void aftertouch(int note, int pressure, int sourcePad = -1)
    {
        const int owner=splitEnabled?partForInput(sourcePad):0;
        if (settingsForPart(owner).pressure == 0) return;
        const float offset = midiUnit(pressure);
        if (sourcePad >= 0) {
            captureClipPoint(ClipPointType::pressure, 0u, sourcePad, offset);
        } else captureClipPoint(ClipPointType::notePressure,static_cast<std::size_t>(clampValue(note,0,127)),owner,offset);
        for (auto& voice : voices) {
            if (voice.active && voice.held && !voice.clipOwned && !voice.sliceAudition
                && voice.note == note && voice.sourcePad == sourcePad
                && (!splitEnabled || sourcePad>=0 || voice.part==midiPart)) {
                voice.pressureTarget=offset;
                voice.laneOffset = offset;
                voice.cutLanePressure = offset;
                if (note == activeNote) performanceLane = offset * 3.0f;
            }
        }
    }

    void setPerformanceLane(float lane)
    {
        performanceLane = clampValue(lane, 0.0f, 3.0f);
        const float offset = performanceLane / 3.0f;
        PlaybackVoice* newest = nullptr;
        for (auto& voice : voices) {
            if (voice.active && voice.held && !voice.clipOwned
                && (!newest || voice.age > newest->age)) {
                newest = &voice;
            }
        }
        if (newest) {
            newest->pressureTarget=offset;
            newest->laneOffset = offset;
            newest->cutLanePressure = offset;
        }
    }

    int padToMidiNote(int hardwareNote) const
    {
        const int index = clampValue(hardwareNote - kFirstPadNote, 0, 31);
        const auto owner = settingsForPart(partForInput(index));
        const auto localMode = Engine::sourceFree(liveControlsForPart(partForInput(index)).algorithm)?PadMode::keys:static_cast<PadMode>(owner.mode);
        if (localMode == PadMode::slices || localMode == PadMode::rolls) {
            return owner.root;
        }
        const int row = isQuad() ? index / 8 % 2 : index / kPadColumns;
        const int column = splitEnabled || layersLive.active ? index % 4 : index % kPadColumns;
        if (owner.scale != 0) {
            const std::size_t scaleIndex = static_cast<std::size_t>(owner.scale);
            const ScaleDefinition& scale = kScaleDefinitions[scaleIndex];
            // Match the overlapping in-key grid: each row begins three scale
            // degrees above the one below, while columns remain consecutive.
            const int degree = row * 3 + column;
            const int scaleSize = static_cast<int>(scale.count);
            const int octave = degree / scaleSize;
            const int interval = scale.intervals[static_cast<std::size_t>(
                degree % scaleSize)];
            return clampValue(owner.root - 12 + owner.octave * 12
                + octave * 12 + interval, 0, 127);
        }
        return clampValue((splitEnabled || layersLive.active ? owner.root - 12 : kPadBaseNote) + owner.octave * 12
            + row * kPadRowInterval + column, 0, 127);
    }

    std::uint64_t holdReleaseSamples(int part=-1) const
    {
        const int milliseconds=part<0?holdReleaseMs:settingsForPart(part).holdMs;
        if (milliseconds <= 0) return 0u;
        return std::max<std::uint64_t>(1u, static_cast<std::uint64_t>(
            std::llround(static_cast<double>(milliseconds)
                * static_cast<double>(sampleRate) / 1000.0)));
    }

    void armPadHoldDeadline(std::size_t pad, std::uint64_t now)
    {
        const std::uint64_t delay = holdReleaseSamples(splitEnabled?partForInput(static_cast<int>(pad)):-1);
        latchedPadDeadlines[pad] = delay == 0u ? 0u : now + delay;
    }

    void releaseLatchedPad(std::size_t pad, bool ignorePhysicalRelease)
    {
        const int note = latchedPadNotes[pad];
        if (note < 0) return;
        latchedPadNotes[pad] = -1;
        latchedPadDeadlines[pad] = 0u;
        if (ignorePhysicalRelease) ignorePadRelease[pad] = true;
        if (releaseMaterialPadGate(static_cast<int>(pad))) return;
        padMappedNotes[pad] = -1;
        if (!releaseAudioRoll(note, static_cast<int>(pad))) {
            noteOff(note, static_cast<int>(pad));
        }
    }

    void setHoldReleaseMs(int milliseconds)
    {
        holdReleaseMs = clampValue(milliseconds, 0, 60000);
        const std::uint64_t now = renderClockSamples.load(
            std::memory_order_relaxed);
        for (std::size_t pad = 0u; pad < latchedPadNotes.size(); ++pad) {
            if(splitEnabled && partForInput(static_cast<int>(pad))!=splitFocus)continue;
            if (latchedPadNotes[pad] >= 0) armPadHoldDeadline(pad, now);
            else latchedPadDeadlines[pad] = 0u;
        }
    }

    void servicePadHoldDeadlines()
    {
        const std::uint64_t now = renderClockSamples.load(
            std::memory_order_relaxed);
        for (std::size_t pad = 0u; pad < latchedPadNotes.size(); ++pad) {
            const std::uint64_t deadline = latchedPadDeadlines[pad];
            if (latchedPadNotes[pad] >= 0 && deadline != 0u
                && now >= deadline) {
                releaseLatchedPad(pad, true);
            }
        }
    }

    static float rollDivisionBeats(int padIndex)
    {
        constexpr float beats[Engine::kCutDivisionCount] {
            1.0f, 0.5f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f, 0.125f,
        };
        const std::size_t division = static_cast<std::size_t>(
            std::max(0, padIndex)) % Engine::kCutDivisionCount;
        return beats[division];
    }

    float* rollHistoryLeft(int part = 0)
    {
        return splitEnabled ? splitRollHistory.get()+static_cast<std::size_t>(part)*2u*rollCapacityFrames : rollStorage.get();
    }

    float* rollHistoryRight(int part = 0)
    {
        return rollHistoryLeft(part)+rollCapacityFrames;
    }

    int activeRollSourceCount(int part = -1) const
    {
        int count = 0;
        for (const auto& voice : voices) {
            if ((!splitEnabled || part<0 || voice.part==part) && voice.active && voice.held) ++count;
        }
        return count;
    }

    void clearPadMappingForRoll(const AudioRoll& roll)
    {
        if (roll.clipOwned || roll.sourcePad < 0
            || roll.sourcePad >= static_cast<int>(padMappedNotes.size())) {
            return;
        }
        const std::size_t pad = static_cast<std::size_t>(roll.sourcePad);
        if (padMappedNotes[pad] == roll.note) padMappedNotes[pad] = -1;
        if (latchedPadNotes[pad] == roll.note) {
            latchedPadNotes[pad] = -1;
            latchedPadDeadlines[pad] = 0u;
        }
    }

    AudioRoll& allocateAudioRoll(int sourcePad, bool clipOwned,
                                 int clipNoteIndex)
    {
        const int owner = rollOwner(sourcePad,clipOwned,clipNoteIndex);
        for (auto& roll : rolls) {
            if (splitEnabled && &roll - rolls.data() >= (owner+1)*voicesPerPart()) continue;
            if (splitEnabled && &roll - rolls.data() < owner*voicesPerPart()) continue;
            if (roll.active && roll.sourcePad == sourcePad
                && roll.clipOwned == clipOwned
                && (!clipOwned || roll.clipNoteIndex == clipNoteIndex)) {
                return roll;
            }
        }
        for (auto& roll : rolls) {
            if (!roll.active && (!splitEnabled || (&roll - rolls.data()) / voicesPerPart() == owner)) return roll;
        }
        AudioRoll* oldest = &rolls[splitEnabled ? owner*voicesPerPart() : 0];
        for (auto& roll : rolls) {
            if (splitEnabled && (&roll - rolls.data()) / voicesPerPart() != owner) continue;
            if (!roll.held && oldest->held) oldest = &roll;
            else if (roll.held == oldest->held && roll.age < oldest->age) {
                oldest = &roll;
            }
        }
        clearPadMappingForRoll(*oldest);
        return *oldest;
    }

    std::size_t rollDivisionFrames(int padIndex) const
    {
        const float seconds = 60.0f / std::max(1.0f, playbackTempoBpm())
            * rollDivisionBeats(padIndex);
        return clampValue<std::size_t>(static_cast<std::size_t>(std::llround(
            seconds * sampleRate)), 1u, rollCapacityFrames);
    }

    void beginAudioRoll(int note, int velocity, int sourcePad,
                        bool clipOwned = false, int clipNoteIndex = -1)
    {
        const int owner = rollOwner(sourcePad,clipOwned,clipNoteIndex);
        if(owner<0||owner>=partCount())return;
        const auto rollHistoryWrite = splitEnabled ? splitRollWrite[static_cast<std::size_t>(owner)] : this->rollHistoryWrite;
        const auto rollHistoryFrames = splitEnabled ? splitRollFrames[static_cast<std::size_t>(owner)] : this->rollHistoryFrames;

        ++noteClock;
        AudioRoll& roll = allocateAudioRoll(
            sourcePad, clipOwned, clipNoteIndex);
        const bool retrigger = roll.active;
        const float retriggerLeft = retrigger
            ? audioRollSample(roll, 0u) : 0.0f;
        const float retriggerRight = retrigger
            ? audioRollSample(roll, 1u) : 0.0f;
        const std::size_t wanted = rollDivisionFrames(localPad(sourcePad));
        const std::size_t available = std::min(wanted, rollHistoryFrames);
        const std::size_t captured = std::max<std::size_t>(1u, available);
        float* historyLeft = rollHistoryLeft(owner);
        float* historyRight = rollHistoryRight(owner);
        if (available == 0u || !historyLeft || !historyRight) {
            roll.left[0u] = 0.0f;
            roll.right[0u] = 0.0f;
        } else {
            const std::size_t start = (rollHistoryWrite
                + rollCapacityFrames - available) % rollCapacityFrames;
            for (std::size_t frame = 0u; frame < available; ++frame) {
                const std::size_t source = (start + frame)
                    % rollCapacityFrames;
                roll.left[frame] = historyLeft[source];
                roll.right[frame] = historyRight[source];
            }
        }
        roll.frameCount = captured;
        roll.readFrame = 0u;
        roll.note = clampValue(note, 0, 127);
        roll.sourcePad = sourcePad;
        roll.part = owner;
        roll.clipNoteIndex = clipNoteIndex;
        roll.capturedSourceCount = activeRollSourceCount(owner);
        roll.age = noteClock;
        roll.target = 1.0f;
        roll.active = true;
        roll.held = true;
        roll.clipOwned = clipOwned;
        if (!retrigger) {
            roll.envelope = 0.0f;
            roll.retriggerFadeRemaining = 0u;
        } else {
            roll.retriggerFromLeft = retriggerLeft;
            roll.retriggerFromRight = retriggerRight;
            roll.retriggerFadeRemaining = previewFadeFrames;
        }
        if (!clipOwned) {
            captureClipNoteOn(roll.note, velocity, sourcePad);
            // These existing point types also act as durable Roll markers.
            // Their values now describe the grouped capture rather than one
            // source cursor, preserving the on-disk clip structure.
            captureClipPoint(ClipPointType::rollPosition, 0u,
                             sourcePad,
                             static_cast<float>(roll.capturedSourceCount));
            captureClipPoint(ClipPointType::rollLanePosition, 0u,
                             sourcePad, 1.0f);
        }
        updateActiveNote();
    }

    bool releaseAudioRoll(int note, int sourcePad,
                          bool clipOwned = false, int clipNoteIndex = -1)
    {
        bool released = false;
        for (auto& roll : rolls) {
            if (!roll.active || roll.clipOwned != clipOwned
                || roll.sourcePad != sourcePad) continue;
            if (clipOwned && roll.clipNoteIndex != clipNoteIndex) continue;
            if (!clipOwned && (roll.note != note
                || (splitEnabled && sourcePad < 0 && roll.part != midiPart))) continue;
            roll.held = false;
            roll.target = 0.0f;
            released = true;
        }
        if (released && !clipOwned) {
            captureClipNoteOff(note, sourcePad);
            updateActiveNote();
        }
        return released;
    }

    void releaseClipRolls()
    {
        for (auto& roll : rolls) {
            if (!roll.active || !roll.clipOwned) continue;
            roll.held = false;
            roll.target = 0.0f;
            roll.clipNoteIndex = -1;
        }
    }

    void rememberRollHistory(std::size_t frames)
    {
        float* left = rollHistoryLeft();
        float* right = rollHistoryRight();
        if (!left || !right || rollCapacityFrames == 0u) return;
        for (std::size_t frame = 0u; frame < frames; ++frame) {
            left[rollHistoryWrite] = voiceMix[0u][frame];
            right[rollHistoryWrite] = voiceMix[1u][frame];
            rollHistoryWrite = (rollHistoryWrite + 1u) % rollCapacityFrames;
            rollHistoryFrames = std::min(
                rollCapacityFrames, rollHistoryFrames + 1u);
        }
    }

    std::size_t audioRollJoinFrames(const AudioRoll& roll) const
    {
        return std::min<std::size_t>(roll.frameCount / 2u,
            static_cast<std::size_t>(std::llround(sampleRate * 0.003f)));
    }

    float audioRollSample(const AudioRoll& roll, std::size_t channel) const
    {
        if (roll.frameCount == 0u) return 0.0f;
        const float* samples = channel == 0u ? roll.left : roll.right;
        const std::size_t frame = std::min(
            roll.readFrame, roll.frameCount - 1u);
        float sample = samples[frame];
        const std::size_t join = audioRollJoinFrames(roll);
        if (join != 0u && frame >= roll.frameCount - join) {
            const std::size_t head = frame - (roll.frameCount - join);
            const float mix = static_cast<float>(head + 1u)
                / static_cast<float>(join);
            sample += (samples[head] - sample) * mix;
        }
        return sample;
    }

    void processAudioRolls(std::size_t frames, int part = -1)
    {
        auto& mixed = part >= 0 ? splitBus[static_cast<std::size_t>(part)] : voiceMix;

        std::array<std::array<float, kBlockFrames>, 2u> rollMix {};
        std::array<float, kBlockFrames> rollGate {};
        std::array<float, kBlockFrames> rollPower {};
        for (auto& roll : rolls) {
            if (!roll.active || (part >= 0 && roll.part != part)) continue;
            for (std::size_t frame = 0u; frame < frames; ++frame) {
                roll.envelope += (roll.target - roll.envelope)
                    * rollFadeCoefficient;
                rollGate[frame] = std::max(rollGate[frame], roll.envelope);
                rollPower[frame] += roll.envelope * roll.envelope;
                float left = audioRollSample(roll, 0u);
                float right = audioRollSample(roll, 1u);
                if (roll.retriggerFadeRemaining != 0u) {
                    const float phase = 1.0f
                        - static_cast<float>(roll.retriggerFadeRemaining)
                            / static_cast<float>(previewFadeFrames);
                    const float mix = phase * phase * (3.0f - 2.0f * phase);
                    left = roll.retriggerFromLeft
                        + (left - roll.retriggerFromLeft) * mix;
                    right = roll.retriggerFromRight
                        + (right - roll.retriggerFromRight) * mix;
                    --roll.retriggerFadeRemaining;
                }
                rollMix[0u][frame] += left * roll.envelope;
                rollMix[1u][frame] += right * roll.envelope;
                ++roll.readFrame;
                if (roll.readFrame >= roll.frameCount) {
                    roll.readFrame = audioRollJoinFrames(roll);
                    if (roll.readFrame >= roll.frameCount) {
                        roll.readFrame = 0u;
                    }
                }
            }
            if (!roll.held && roll.envelope < 1.0e-4f) {
                roll.envelope = 0.0f;
                roll.target = 0.0f;
                roll.active = false;
                roll.note = -1;
                roll.sourcePad = -1;
                roll.clipNoteIndex = -1;
                roll.capturedSourceCount = 0;
                roll.clipOwned = false;
            }
        }
        for (std::size_t frame = 0u; frame < frames; ++frame) {
            const float dry = 1.0f - clampValue(
                rollGate[frame], 0.0f, 1.0f);
            const float rollGain = rollPower[frame] > 1.0f
                ? 1.0f / std::sqrt(rollPower[frame]) : 1.0f;
            mixed[0u][frame] = mixed[0u][frame] * dry
                + rollMix[0u][frame] * rollGain;
            mixed[1u][frame] = mixed[1u][frame] * dry
                + rollMix[1u][frame] * rollGain;
        }
    }

    void padNoteOn(int hardwareNote, int velocity)
    {
        if(sequenceMode()&&hardwareNote>=68&&hardwareNote<100){sequencePadDown(hardwareNote-68);return;}
        if(layersPadOn(hardwareNote-kFirstPadNote,velocity))return;
        if(bankPadOn(hardwareNote-kFirstPadNote,velocity))return;
        if(performancePadOn(hardwareNote-kFirstPadNote)) return;
        if(sliceEditorPadOn(hardwareNote-kFirstPadNote,velocity))return;
        if(materialPadOn(hardwareNote-kFirstPadNote,velocity))return;
        const int index = hardwareNote - kFirstPadNote;
        if (index < 0 || index >= static_cast<int>(padMappedNotes.size())) return;
        const std::size_t pad = static_cast<std::size_t>(index);
        const auto mode = Engine::sourceFree(liveControlsForPart(partForInput(index)).algorithm)?PadMode::keys:static_cast<PadMode>(settingsForPart(partForInput(index)).mode);
        if (mode == PadMode::cues) {
            padMappedNotes[pad] = -1;
            return;
        }
        ignorePadRelease[pad] = false;
        if (shiftHeld) {
            ignorePadRelease[pad] = true;
            if (latchedPadNotes[pad] >= 0) {
                releaseLatchedPad(pad, true);
                return;
            }
            const int mappedNote = padToMidiNote(hardwareNote);
            padMappedNotes[pad] = mappedNote;
            latchedPadNotes[pad] = mappedNote;
            armPadHoldDeadline(pad, renderClockSamples.load(
                std::memory_order_relaxed));
            if (mode == PadMode::rolls) {
                beginAudioRoll(mappedNote, velocity, index);
            } else {
                noteOn(mappedNote, velocity, index);
            }
            return;
        }
        if (latchedPadNotes[pad] >= 0) {
            const int mappedNote = latchedPadNotes[pad];
            padMappedNotes[pad] = mappedNote;
            if (mode == PadMode::rolls) {
                beginAudioRoll(mappedNote, velocity, index);
            } else {
                noteOn(mappedNote, velocity, index);
            }
            return;
        }
        const int mappedNote = padToMidiNote(hardwareNote);
        padMappedNotes[pad] = mappedNote;
        if (mode == PadMode::rolls) {
            beginAudioRoll(mappedNote, velocity, index);
        } else {
            noteOn(mappedNote, velocity, index);
        }
    }

    void padNoteOff(int hardwareNote)
    {
        if(sequenceMode()&&hardwareNote>=68&&hardwareNote<100){sequencePadUp(hardwareNote-68);return;}
        postPatternCommand(1,hardwareNote);
        if(layersPadOff(hardwareNote-kFirstPadNote))return;
        if(bankPadOff(hardwareNote-kFirstPadNote))return;
        if(performancePadOff(hardwareNote-kFirstPadNote)) return;
        sliceEditorPadOff(hardwareNote-kFirstPadNote);
        if(materialPadOff(hardwareNote-kFirstPadNote))return;
        const int index = hardwareNote - kFirstPadNote;
        if (index < 0 || index >= static_cast<int>(padMappedNotes.size())) return;
        const std::size_t pad = static_cast<std::size_t>(index);
        if (ignorePadRelease[pad]) {
            ignorePadRelease[pad] = false;
            return;
        }
        const auto owner = settingsForPart(partForInput(index));
        if (static_cast<PadMode>(owner.mode) == PadMode::cues && padMappedNotes[pad] < 0) {
            if (cueForPad(index)>=0) noteOff(owner.root, index);
            return;
        }
        if (latchedPadNotes[pad] >= 0) return;
        int mappedNote = padMappedNotes[pad];
        if (mappedNote < 0) mappedNote = padToMidiNote(hardwareNote);
        padMappedNotes[pad] = -1;
        if (!releaseAudioRoll(mappedNote, index)) {
            noteOff(mappedNote, index);
        }
    }

    float snapCueToZeroCrossing(float position, int part = -1, int referenceLane = -1) const
    {
        const float requested = clampValue(position, 0.0f, 1.0f);
        std::size_t lane = referenceLane>=0 ? static_cast<std::size_t>(clampValue(referenceLane,0,3)) : selectedLane;
        if (splitEnabled && !sharedDual && part >= 0 && !partOwnsLane(part,lane)) lane = firstLaneForPart(part);
        if (!engine.laneLoaded(lane)) {
            lane = kLaneCount;
            for (std::size_t candidate = 0u; candidate < kLaneCount;
                 ++candidate) {
                if (engine.laneLoaded(candidate) && (!splitEnabled || part < 0 || partOwnsLane(part,candidate))) {
                    lane = candidate;
                    break;
                }
            }
        }
        if (lane >= kLaneCount) return requested;
        const std::size_t frames = engine.laneFrames(lane);
        const float* left = engine.laneData(lane, 0u);
        const float* right = engine.laneData(lane, 1u);
        if (!left || !right || frames < 2u) return requested;

        const double target = std::min(
            static_cast<double>(frames - 1u),
            static_cast<double>(requested) * static_cast<double>(frames));
        const std::size_t radius = std::max<std::size_t>(1u,
            static_cast<std::size_t>(std::llround(
                std::max(1.0f, engine.laneSampleRate(lane))
                * kCueZeroCrossingWindowSeconds)));
        const std::size_t center = static_cast<std::size_t>(
            std::floor(target));
        const std::size_t first = center > radius ? center - radius : 0u;
        const std::size_t last = std::min(
            frames - 1u, center + radius + 1u);

        const auto sampleAt = [frames](const float* samples, double frame) {
            frame = std::max(0.0, std::min(
                frame, static_cast<double>(frames - 1u)));
            const std::size_t a = static_cast<std::size_t>(frame);
            const std::size_t b = std::min(a + 1u, frames - 1u);
            const float mix = static_cast<float>(
                frame - static_cast<double>(a));
            return samples[a] + (samples[b] - samples[a]) * mix;
        };
        double bestFrame = target;
        float bestMagnitude = std::max(
            std::fabs(sampleAt(left, target)),
            std::fabs(sampleAt(right, target)));
        double bestDistance = 0.0;
        const auto consider = [&](double frame) {
            const float magnitude = std::max(
                std::fabs(sampleAt(left, frame)),
                std::fabs(sampleAt(right, frame)));
            const double distance = std::fabs(frame - target);
            if (magnitude < bestMagnitude - 1.0e-7f
                || (std::fabs(magnitude - bestMagnitude) <= 1.0e-7f
                    && distance < bestDistance)) {
                bestFrame = frame;
                bestMagnitude = magnitude;
                bestDistance = distance;
            }
        };
        const auto crossingFraction = [](float a, float b, float& fraction) {
            if (a == 0.0f) {
                fraction = 0.0f;
                return true;
            }
            if (b == 0.0f) {
                fraction = 1.0f;
                return true;
            }
            if ((a < 0.0f) == (b < 0.0f)) return false;
            fraction = std::fabs(a) / (std::fabs(a) + std::fabs(b));
            return true;
        };

        for (std::size_t frame = first; frame <= last; ++frame) {
            consider(static_cast<double>(frame));
            if (frame == 0u) continue;
            float fraction = 0.0f;
            if (crossingFraction(left[frame - 1u], left[frame], fraction)) {
                consider(static_cast<double>(frame - 1u) + fraction);
            }
            if (crossingFraction(right[frame - 1u], right[frame], fraction)) {
                consider(static_cast<double>(frame - 1u) + fraction);
            }
        }
        return clampValue(static_cast<float>(
            bestFrame / static_cast<double>(frames)), 0.0f, 1.0f);
    }

    void storeCue(int slot, float position)
    {
        if (activeClip < 0 || activeClip >= static_cast<int>(clipSlots.size())
            || slot < 0 || slot >= static_cast<int>(kCueCount)) return;
        pushClipUndo(activeClip);
        const int owner=splitEnabled?slot/cuesPerPart():0;
        const PlaybackVoice* reference=nullptr;
        for(const auto& voice:voices)
            if(voice.active && voice.part==owner && (!reference
                || (voice.held&&!reference->held) || (voice.held==reference->held && voice.age>reference->age))) reference=&voice;
        clipSlots[static_cast<std::size_t>(activeClip)].cueStackPositions[slot]=reference
            ? reference->engine.normalizedLanePosition()*3.0f
            : clampValue(liveControlsForPart(owner).manualLane
                +(splitEnabled&&!sharedDual?firstLaneForPart(owner):0),0.0f,3.0f);
        clipSlots[static_cast<std::size_t>(activeClip)].cues[slot]=snapCueToZeroCrossing(position,
            splitEnabled?owner:-1,reference&&reference->held?static_cast<int>(std::round(clipSlots[static_cast<std::size_t>(activeClip)].cueStackPositions[slot])):-1);
        clipSlots[static_cast<std::size_t>(activeClip)].occupied = true;
        markPersistentStateDirty();
    }

    void clearCue(int slot)
    {
        if (activeClip < 0 || activeClip >= static_cast<int>(clipSlots.size())
            || slot < 0 || slot >= static_cast<int>(kCueCount)) return;
        pushClipUndo(activeClip);
        clipSlots[static_cast<std::size_t>(activeClip)].cues[
            static_cast<std::size_t>(slot)] = -1.0f;
        clipSlots[static_cast<std::size_t>(activeClip)].cueStackPositions[slot]=-1.0f;
        markPersistentStateDirty();
    }

    void triggerCue(int slot)
    {
        if (activeClip < 0 || activeClip >= static_cast<int>(clipSlots.size())
            || slot < 0 || slot >= static_cast<int>(kCueCount)) return;
        const float cue = clipSlots[static_cast<std::size_t>(activeClip)].cues[
            static_cast<std::size_t>(slot)];
        if (cue < 0.0f) return;
        const int formantOwner=splitEnabled?slot/cuesPerPart():0;
        auto& formantProgram=splitEnabled&&formantOwner!=splitFocus?splitParts[formantOwner].controls:controls;
        if(formantProgram.algorithm==Engine::PlaybackAlgorithm::stochastic&&formantProgram.stochasticSourceHold>=.5f) {
            seedStochasticCapture(formantOwner);
            formantProgram.stochasticHoldPosition=cue;
            if(clipRecording)captureClipPoint(splitEnabled?ClipPointType::partParameter:ClipPointType::parameter,
                static_cast<std::size_t>(LockParameter::stochasticHoldPosition),splitEnabled?formantOwner:-1,cue);
        }        if(formantProgram.algorithm==Engine::PlaybackAlgorithm::pulsar&&formantProgram.pulsarSourceHold>=.5f) {
            seedPulsarCapture(formantOwner);
            formantProgram.pulsarHoldPosition=cue;
            if(clipRecording)captureClipPoint(splitEnabled?ClipPointType::partParameter:ClipPointType::parameter,
                static_cast<std::size_t>(LockParameter::pulsarHoldPosition),splitEnabled?formantOwner:-1,cue);
        }
        if(formantProgram.algorithm==Engine::PlaybackAlgorithm::formant && formantProgram.formantFreeze>=.5f) {
            seedFormantCapture(formantOwner);
            formantProgram.formantFreezePosition=cue;
            captureClipPoint(splitEnabled?ClipPointType::partParameter:ClipPointType::parameter,
                static_cast<std::size_t>(LockParameter::formantFreezePosition),splitEnabled?formantOwner:-1,cue);
            markPersistentStateDirty();
        }
        const float blend=clipSlots[static_cast<std::size_t>(activeClip)].cueStackPositions[slot];
        if(blend>=0) holdCueBlend(splitEnabled?slot/cuesPerPart():0,blend);
        bool hasPerformanceVoice = false;
        for (const auto& voice : voices) {
            hasPerformanceVoice = hasPerformanceVoice
                || (voice.active && voice.held && !voice.clipOwned
                    && (!splitEnabled || voice.part == slot / cuesPerPart()));
        }
        if (!hasPerformanceVoice) noteOn(settingsForPart(splitEnabled?slot/cuesPerPart():0).root,100,splitEnabled?padForPart(slot/cuesPerPart(),slot%cuesPerPart()):slot);
        for (auto& voice : voices) {
            if (voice.active && (!splitEnabled || voice.part==slot/cuesPerPart())) voice.engine.seekNormalized(cue);
        }
    }

    Engine::Controls effectiveControls(
        const PlaybackVoice& voice,
        const Engine::Controls& liveControls,
        const Engine::Controls& recordedControls) const
    {
        Engine::Controls effective = voice.clipOwned ? recordedControls : liveControls;
        if (voice.material.lane >= 0 && std::size_t(voice.material.lane) != selectedLane) {
            const auto& program = materialPrograms[voice.material.lane];
            if (program.initialized)
                applyMaterialProgram(effective, program, voice.clipOwned ? &materialAutomatedParameters : nullptr);
        }
        const auto owner = settingsForPart(voice.part);
        if(voice.assignedAlgorithm>=0&&!sequenceMode())effective.algorithm=static_cast<Engine::PlaybackAlgorithm>(voice.assignedAlgorithm);
        effective.tableEditor=tableEditLane(voice.part);
        effective.scannedPressure=std::max(voice.pressureTarget,voice.midiValue[2]);
        effective.boreGesture=voice.boreValue;
        // The amp envelope fades the last voiced excitation when the key
        // or breath gate closes. CC 2 still reports the live breath level.
        if(!voice.held||voice.boreTarget[s3g_thru_bore::breath]<=0.f)
            effective.boreGesture[s3g_thru_bore::breath]=voice.boreExcitation;
        applyControlLfoVoice(effective,voice);
        if(voice.sequence.active)applySequenceVoiceSound(effective,voice.sequence.soundLocks,voice.part);
        if(Engine::sourceFree(effective.algorithm)){
            effective.tableNoteHz=440.f*std::exp2((float((voice.note>=0?voice.note:owner.root)+12*voice.entryVariation.octave-69)+voice.midiValue[0])/12.f);
            effective.tableNoteSeed=s3g_thru_table::Library::hash(std::uint32_t(voice.note+1)^std::uint32_t(voice.part*0x52474854u)^(voice.clipOwned?std::uint32_t(voice.clipNoteIndex+1):std::uint32_t(voice.age)));
        }
        if (splitEnabled) {
            effective.stackFirstLane = sharedDual?0.0f:static_cast<float>(firstLaneForPart(voice.part));
            effective.stackLastLane = sharedDual?3.0f:effective.stackFirstLane+(isQuad()?0.0f:1.0f);
            effective.manualLane = effective.stackFirstLane + clampValue(effective.manualLane,0.0f,sharedDual?3.0f:isQuad()?0.0f:1.0f);
        }
        effective.noteStartOffset=voice.entryVariation.position;
        // External Slices keys address regions, independently of playback
        // pitch. Keep intentional bend and per-voice octave variation.
        const float keyTranspose = effective.algorithm == Engine::PlaybackAlgorithm::slices
            && voice.sourcePad < 0 && !voice.sequence.active ? 0.0f : static_cast<float>(voice.note - owner.root);
        const float noteRatio = voice.note >= 0
            ? std::pow(2.0f, (keyTranspose + 12*voice.entryVariation.octave + voice.midiValue[0]) / 12.0f)
            : 1.0f;
        if (effective.algorithm == Engine::PlaybackAlgorithm::grains
            || effective.algorithm == Engine::PlaybackAlgorithm::longGrains
            || effective.algorithm == Engine::PlaybackAlgorithm::wavesets
            || effective.algorithm == Engine::PlaybackAlgorithm::prism
            || effective.algorithm == Engine::PlaybackAlgorithm::morph
            || effective.algorithm == Engine::PlaybackAlgorithm::texture
            || effective.algorithm == Engine::PlaybackAlgorithm::formant
            || effective.algorithm == Engine::PlaybackAlgorithm::stochastic
            || effective.algorithm == Engine::PlaybackAlgorithm::pulsar) {
            // Keep keyboard transposition separate from SPEED's 4x control
            // ceiling. Wavesets applies both in its bounded cycle clock.
            effective.notePitch = clampValue(noteRatio, 0.001f, 512.0f);
        } else if (effective.algorithm == Engine::PlaybackAlgorithm::cutups) {
            // Cut clock remains tempo/free-rate driven while the note retunes
            // each cut reader, matching the source-family Cutups semantics.
            effective.cutPitch = clampValue(
                effective.speed * noteRatio, 0.0625f, 16.0f);
        } else {
            effective.speed = clampValue(
                effective.speed * noteRatio, 0.05f, 4.0f);
        }
        if(effective.algorithm==Engine::PlaybackAlgorithm::formant)
            effective.formantNoteHz=440.f*std::exp2((static_cast<float>((voice.note>=0?voice.note:owner.root)+12*voice.entryVariation.octave-69)+voice.midiValue[0])/12);
        effective.textureScaleMask=0;
        const auto& scale=kScaleDefinitions[static_cast<std::size_t>(owner.scale)];
        for(int interval=0;interval<12;++interval)for(std::size_t degree=0;degree<scale.count;++degree)
            if((interval+(voice.note-owner.root)+1320)%12==scale.intervals[degree])effective.textureScaleMask|=static_cast<std::uint16_t>(1u<<interval);
        effective.pulsarSeed = voice.clipOwned ? voice.pulsarSeed : 0u;
        effective.cutTempoBpm = playbackTempoBpm();
        effective.cutSwing = tempoSwing;
        effective.timingWarp=sequenceWarpMap();
        effective.timingWarpBeats=sequenceSharedWarp.period;
        effective.cutVoiceIndex = static_cast<float>(voice.sourcePad >= 0
            ? localPad(voice.sourcePad) : std::max(0, voice.note - owner.root));
        effective.sampleLane = static_cast<float>(voice.variantLane);
        effective.sampleSlice = static_cast<float>(voice.sourcePad >= 0
            ? localPad(voice.sourcePad) : std::max(0, voice.note - owner.root));
        effective.lanePhaseOffset = effective.algorithm == Engine::PlaybackAlgorithm::cutups
            ? ((owner.pressure==1||owner.pressure==4) ? voice.cutLanePressure*owner.engines.pressureDepth : 0.0f)
            : voiceLanePhaseOffset(voice);
        const float stackExpression=voice.midiValue[1]+(effective.algorithm==Engine::PlaybackAlgorithm::bore?0.f:voice.windValue[windStack]);
        effective.lanePhaseOffset=effective.algorithm==Engine::PlaybackAlgorithm::cutups
            ?clampValue(effective.lanePhaseOffset+stackExpression,0.f,1.f)
            :effective.lanePhaseOffset+stackExpression;
        if(voice.entryVariation.stack!=0) {
            const float phase=effective.lanePhaseOffset+voice.entryVariation.stack;
            effective.lanePhaseOffset=effective.algorithm==Engine::PlaybackAlgorithm::cutups?clampValue(phase,0.0f,1.0f):phase-std::floor(phase);
        }
        const bool liveHold = owner.stackHold != 0;
        const bool recordedHold = voice.clipOwned
            && (splitEnabled ? splitClipControls[static_cast<std::size_t>(voice.part)].laneScanPaused : recordedControls.laneScanPaused);
        effective.laneScanPaused = liveHold || recordedHold;
        effective.lanePhaseOverride = (liveHold
                && voice.liveStackPhaseValid)
            || (recordedHold && voice.recordedStackPhaseValid);
        effective.lanePhaseOverrideValue = liveHold
                && voice.liveStackPhaseValid
            ? voice.liveStackPhase : voice.recordedStackPhase;
        if(voice.pressureBrakeHeld&&!effective.lanePhaseOverride) {effective.laneScanPaused=true;effective.lanePhaseOverride=true;effective.lanePhaseOverrideValue=voice.pressureBrakePhase;}
        applyVoiceCharacter(effective,std::max({voice.pressureState,voice.midiValue[2],effective.algorithm==Engine::PlaybackAlgorithm::bore?0.f:voice.windValue[windCharacter]}));
        applyWindSynthColor(effective,voice.windValue[windCharacter]);
        applyPerformanceLane(effective,voice.part);
        effective.glitchBufferLocked = owner.glitchHold != 0;
        effective.stochasticListenTarget = effective.algorithm == Engine::PlaybackAlgorithm::stochastic
            ? stochasticPartMeters[voice.part].target(voice.stochasticListenLevel) : 0;
        effective.mix = 1.0f;
        effective.recordInputGain = 1.0f;
        applySliceVoiceCache(voice,effective);
        if(sequenceMode()) {
            effective.laneCycles=0;effective.laneScanPaused=true;effective.lanePhaseOverride=true;effective.lanePhaseOverrideValue=0;
            effective.manualLane=effective.sampleLane=float(voice.part);effective.stackFirstLane=effective.stackLastLane=float(voice.part);
            if(voice.sequence.active) {
                effective.locus=voice.sequence.position;effective.noteStartOffset=0;
                if(effective.algorithm==Engine::PlaybackAlgorithm::slices)effective.sampleSlice=voice.sequence.sliceIndex>=0?float(voice.sequence.sliceIndex):std::floor(voice.sequence.position*std::max(1.f,effective.sampleRegionCount));
                effective.ampAttackMs=voice.sequence.attack;effective.ampDecayMs=voice.sequence.decay;effective.ampReleaseMs=voice.sequence.release;
            }
        }
        effective.resonNoteReleased = effective.algorithm == Engine::PlaybackAlgorithm::reson
            && voice.envelopeStage == AmpEnvelopeStage::release;
        applyMaterialVoice(voice, effective);
        return effective;
    }

    Engine::Controls effectiveControls(const PlaybackVoice& voice) const
    {
        return effectiveControls(voice,liveControlsForPart(voice.part),
            splitEnabled ? splitClipControls[static_cast<std::size_t>(voice.part)] : clipControls);
    }

    PlaybackVoice& allocateClipVoice(int owner = 0)
    {
        for (auto& voice : voices) {
            if ((!splitEnabled || voice.part==owner) && !voice.active) return voice;
        }
        PlaybackVoice* candidate = nullptr;
        for (auto& voice : voices) {
            if ((!splitEnabled || voice.part==owner) && !voice.held && (!candidate || voice.age < candidate->age)) {
                candidate = &voice;
            }
        }
        if (candidate) return *candidate;
        candidate = &voices[splitEnabled?static_cast<std::size_t>(owner)*voicesPerPart():0u];
        for (auto& voice : voices) {
            if(splitEnabled && voice.part!=owner)continue;
            if (voice.clipOwned && !candidate->clipOwned) candidate = &voice;
            else if (voice.clipOwned == candidate->clipOwned
                     && voice.age < candidate->age) candidate = &voice;
        }
        return *candidate;
    }

    void releaseClipVoices()
    {
        releaseSequenceMidi();
        materialClipPads = {};
        for (auto& voice : voices) {
            if (!voice.clipOwned) continue;
            voice.held = false;
            beginVoiceRelease(voice);
            voice.clipNoteIndex = -1;
        }
        releaseClipRolls();
    }

    static bool sampleClipCurve(const ClipSlot& clip, std::size_t lane,
                                double position, bool interpolate,
                                float& value)
    {
        if (lane >= kClipCurveLaneCount || clip.clipDurationMs == 0u) {
            return false;
        }
        if(clip.touchLanes.test(lane))return sampleTouchedClipCurve(clip,lane,position,interpolate,value);
        const std::size_t count = clip.clipPointCounts[lane];
        if (count == 0u) return false;
        const auto first = clip.clipPoints.begin() + clip.clipPointStarts[lane];
        const auto last = first + count;
        const auto next = std::upper_bound(first, last, position,
            [](double time, const ClipPoint& point) {
                return time < static_cast<double>(point.timeMs);
            });
        const bool hasPrevious = next != first;
        const bool hasNext = next != last;
        const ClipPoint& before = hasPrevious ? *(next - 1) : *(last - 1);
        // MIDI expression holds its last value until the loop seam.
        if (!interpolate || count == 1u || (lane>=kClipMidiExpressionOffset&&(!hasPrevious||!hasNext))) {
            value = before.value;
            return true;
        }
        const ClipPoint& after = hasNext ? *next : *first;
        const double duration = static_cast<double>(clip.clipDurationMs);
        double beforeTime = static_cast<double>(before.timeMs);
        double afterTime = static_cast<double>(after.timeMs);
        double phase = position;
        if (!hasPrevious) beforeTime -= duration;
        if (!hasNext) afterTime += duration;
        if (phase < beforeTime) phase += duration;
        const float mix = afterTime > beforeTime
            ? static_cast<float>(clampValue(
                (phase - beforeTime) / (afterTime - beforeTime), 0.0, 1.0))
            : 0.0f;
        value = before.value + (after.value - before.value) * mix;
        return true;
    }

    static bool clipPointAt(const ClipSlot& clip, std::size_t lane,
                            std::uint32_t time, float& value)
    {
        if (lane >= kClipCurveLaneCount) return false;
        const std::size_t count = clip.clipPointCounts[lane];
        if (count == 0u) return false;
        const auto first = clip.clipPoints.begin() + clip.clipPointStarts[lane];
        const auto last = first + count;
        const auto point = std::lower_bound(first, last, time,
            [](const ClipPoint& candidate, std::uint32_t target) {
                return candidate.timeMs < target;
            });
        if (point == last || point->timeMs != time) return false;
        value = point->value;
        return true;
    }

    void triggerClipVoice(const ClipSlot& clip, std::size_t noteIndex)
    {
        if (noteIndex >= clip.clipNoteCount) return;
        const ClipNote& event = clip.clipNotes[noteIndex];
        const bool material = event.materialLane < kLaneCount;
        if (material && (!materialMode || event.sourcePad >= 32 || !materialMapCurrent(event.materialLane))) return;
        const int materialCell = material ? s3g_thru_material::gridIndex(event.sourcePad) : -1;
        if (material && !materialMaps[event.materialLane].arrangement.grid[materialCell].occupied()) return;
        const auto materialAlgorithm = materialEngineSupported(static_cast<Engine::PlaybackAlgorithm>(event.engineAlgorithm))
            ? event.engineAlgorithm : static_cast<std::uint8_t>(Engine::PlaybackAlgorithm::sample);
        if (material && event.materialLegato) for (auto& voice : voices) {
            if (!voice.active || !voice.held || !voice.clipOwned || !voice.material.legato
                || voice.material.lane != event.materialLane || voice.assignedAlgorithm != materialAlgorithm) continue;
            voice.clipNoteIndex = int(noteIndex);
            voice.sourcePad = event.sourcePad;
            voice.material.cursor.focus = materialCell;
            voice.material.cursor.pressure = event.initialPressure;
            return;
        }
        const int owner=splitEnabled ? (event.part?event.part-1:partForInput(event.sourcePad<32?event.sourcePad:-1)) : 0;
        if(owner<0||owner>=partCount())return;
        if(sequenceMode() && sequenceLive.tracks[owner].midiChannel) return;
        if(bankMode && owner==1) {
            const int pad=event.sourcePad<32?event.sourcePad:-1,slot=pad>=0?localPad(pad):event.note-60;
            if(slot>=0&&slot<16){triggerControlLfos(owner);startBankVoice(slot,pad,event.velocity,true,static_cast<int>(noteIndex));
                for(auto& voice:voices)if(voice.clipOwned&&voice.clipNoteIndex==static_cast<int>(noteIndex))initializeMidiVoice(voice,&clip,event.startMs);}
            return;
        }
        if (!material && event.sourcePad < 32u) {
            float rollMarker = 0.0f;
            float rollGroupMarker = 0.0f;
            const bool hasRollMarker = clipPointAt(clip,
                kClipRollPositionLaneOffset
                    + static_cast<std::size_t>(event.sourcePad),
                event.startMs, rollMarker);
            const bool hasRollGroupMarker = clipPointAt(clip,
                kClipRollLanePositionLaneOffset
                    + static_cast<std::size_t>(event.sourcePad),
                event.startMs, rollGroupMarker);
            if (hasRollMarker && hasRollGroupMarker) {
                beginAudioRoll(event.note, event.velocity,
                    static_cast<int>(event.sourcePad), true,
                    static_cast<int>(noteIndex));
                return;
            }
        }
        ++noteClock;
        const auto& ownerControls=splitEnabled?splitClipControls[static_cast<std::size_t>(owner)]:clipControls;
        PlaybackVoice* mono=nullptr;
        const auto settings=settingsForPart(owner);
        if(!material && monoKeyInput(owner,event.sourcePad<32?event.sourcePad:-1))for(auto& v:voices)
            if(v.material.lane<0 && v.active && v.clipOwned && v.part==owner && monoKeyInput(owner,v.sourcePad)
                && (!mono || v.age>mono->age))mono=&v;
        if(settings.voiceMode==2 && mono && mono->held) {
            mono->sliceCached=false;
            mono->note=event.note;mono->sourcePad=event.sourcePad<32?event.sourcePad:-1;
            mono->velocity=event.velocity;mono->clipNoteIndex=static_cast<int>(noteIndex);mono->age=noteClock;
            const auto values=mono->midiValue;const auto wind=mono->windValue;const auto bore=mono->boreValue;
            initializeMidiVoice(*mono,&clip,event.startMs);mono->midiValue=values;mono->windValue=wind;mono->boreValue=bore;return;
        }
        PlaybackVoice& voice = mono?*mono:allocateClipVoice(owner);
        const bool reusingActiveVoice = voice.active;
        if (reusingActiveVoice) beginVoiceStealTransition(voice);
        if (voice.active && !voice.clipOwned) clearPadMappingForVoice(voice);
        voice.sequence={};voice.sliceCached=false;voice.sliceAudition=false;
        voice.material = {};
        voice.engineSlot=event.engineSlot<8?event.engineSlot:-1;
        voice.assignedAlgorithm=event.engineAlgorithm<Engine::kPlaybackAlgorithmCount?event.engineAlgorithm:-1;
        if (material) {
            auto& source = voice.material;
            source.lane = event.materialLane;
            source.clip = activeClip;
            source.project = projectSerial;
            source.revision = wavesetSourceRevisions[event.materialLane];
            source.legato = event.materialLegato;
            source.cursor.focus = materialCell;
            source.cursor.pressure = event.initialPressure;
            source.cursor.random = 0x4b12a61du + std::uint32_t(materialCell);
            voice.assignedAlgorithm = materialAlgorithm;
        }
        voice.entryVariation=event.engineVariation;voice.pressureTarget=event.initialPressure;voice.pressureState=0;voice.pressureBrakeHeld=false;
        voice.note = event.note;
        voice.sourcePad = event.sourcePad < 32u
            ? static_cast<int>(event.sourcePad) : -1;
        voice.velocity = event.velocity;
        voice.variantLane = voiceVariationLane(chooseVariationLane(voice.velocity,owner),voice);
        voice.age = noteClock;
        voice.laneOffset = clampValue(ownerControls.manualLane / (splitEnabled&&!sharedDual?1.0f:3.0f), 0.0f, 1.0f);
        voice.cutLanePressure = 0.0f;
        voice.recordedStackPhase = 0.0f;
        voice.recordedStackPhaseValid = false;
        voice.liveStackPhase = 0.0f;
        voice.liveStackPhaseValid = false;
        if (!reusingActiveVoice) {
            voice.stochasticListenLevel = 0;
            voice.stealPending = false;
            voice.stealFadeRemaining = 0u;
            voice.gainState = clipOutputGain;
            voice.panState=voicePanTarget(voice);voice.pressureToneState={};voice.pressureToneMix=0;voice.pressureToneCoefficient=1;
            voice.envelopeSustain = clampValue(
                ownerControls.ampSustain, 0.0f, 1.0f);
        }
        if (voice.sourcePad >= 0 && voice.sourcePad < 32) {
            float value = 0.0f;
            if (sampleClipCurve(clip,
                    kClipPressureLaneOffset
                        + static_cast<std::size_t>(voice.sourcePad),
                    event.startMs, true, value)) {
                voice.pressureTarget=clampValue(value,0.0f,1.0f);
                voice.laneOffset = clampValue(value, 0.0f, 1.0f);
                voice.cutLanePressure = voice.laneOffset;
            }
            if (sampleClipCurve(clip,
                    kClipStackPositionLaneOffset
                        + static_cast<std::size_t>(voice.sourcePad),
                    event.startMs, false, value)) {
                voice.recordedStackPhase = clampValue(value, 0.0f, 1.0f);
                voice.recordedStackPhaseValid = true;
            }
        }
        if(voice.sourcePad<0) {
            float value=0;
            if(sampleClipCurve(clip,kClipNotePressureOffset+(splitEnabled?owner:0)*128u+event.note,event.startMs,true,value))
                voice.pressureTarget=voice.laneOffset=voice.cutLanePressure=clampValue(value,0.0f,1.0f);
        }
        voice.active = true;
        voice.held = true;
        voice.clipOwned = true;
        voice.clipNoteIndex = static_cast<int>(noteIndex);
        voice.pulsarSeed = recordedPulsarSeed(clip, event, owner, pulsarClipCycle);
        initializeMidiVoice(voice,&clip,event.startMs);
        if (!reusingActiveVoice) {
            beginVoiceAttack(voice);
            voice.engine.retrigger(false);
        }
        triggerControlLfos(voice.part);
        if (settingsForPart(voice.part).stackHold) restoreLiveStackPosition(voice);
    }

    void releaseClipVoice(std::size_t noteIndex)
    {
        const int clipNoteIndex = static_cast<int>(noteIndex);
        for (auto& roll : rolls) {
            if (!roll.active || !roll.clipOwned
                || roll.clipNoteIndex != clipNoteIndex) continue;
            roll.held = false;
            roll.target = 0.0f;
            roll.clipNoteIndex = -1;
        }
        for (auto& voice : voices) {
            if (!voice.active || !voice.clipOwned
                || voice.clipNoteIndex != clipNoteIndex) continue;
            const auto protectedIndex=std::size_t(&voice-voices.data());
            if(composerReleaseAges[protectedIndex]==voice.age)continue;
            const auto settings=settingsForPart(voice.part);
            const auto* clip=activeClipSlot();int prior=-1;std::uint32_t newest=0xffffffffu;
            const bool material = voice.material.lane >= 0;
            const bool legato = material ? voice.material.legato : monoKeyInput(voice.part,voice.sourcePad);
            if(legato && voice.bankAsset<0 && clip && noteIndex<clip->clipNoteCount) {
                const auto duration=std::max(kClipMinimumDurationMs,clip->clipDurationMs);
                const auto& released=clip->clipNotes[noteIndex];
                const auto end=static_cast<std::uint32_t>((static_cast<std::uint64_t>(released.startMs)+released.durationMs)%duration);
                for(std::size_t i=0;i<clip->clipNoteCount;++i) {
                    if(i==noteIndex)continue;
                    const auto& candidate=clip->clipNotes[i];
                    const int owner=splitEnabled?(candidate.part?candidate.part-1:partForInput(candidate.sourcePad<32?candidate.sourcePad:-1)):0;
                    const auto elapsed=(end+duration-candidate.startMs)%duration;
                    const bool sameVoice = material
                        ? candidate.materialLegato && candidate.materialLane == voice.material.lane
                            && candidate.engineAlgorithm == released.engineAlgorithm
                        : candidate.materialLane >= kLaneCount && owner==voice.part
                            && monoKeyInput(owner,candidate.sourcePad<32?candidate.sourcePad:-1);
                    if(sameVoice && elapsed>0 && elapsed<candidate.durationMs && elapsed<newest) {
                        newest=elapsed;prior=static_cast<int>(i);
                    }
                }
            }
            if(prior>=0) {
                if(!material && settings.voiceMode==1)beginVoiceStealTransition(voice);
                voice.sliceCached=false;
                const auto& key=clip->clipNotes[prior];voice.note=key.note;
                if (material) {
                    voice.material.cursor.focus = s3g_thru_material::gridIndex(key.sourcePad);
                    voice.material.cursor.pressure = key.initialPressure;
                }
                if(settings.voiceMode==1)voice.pulsarSeed=recordedPulsarSeed(*clip,key,voice.part,pulsarClipCycle);
                voice.sourcePad=key.sourcePad<32?key.sourcePad:-1;voice.velocity=key.velocity;voice.clipNoteIndex=prior;
                const auto values=voice.midiValue;const auto wind=voice.windValue;const auto bore=voice.boreValue;
                initializeMidiVoice(voice,clip,clipPositionMs);voice.midiValue=values;voice.windValue=wind;voice.boreValue=bore;
            } else {
                voice.held = false;
                if(voice.bankAsset<0 || bankSlots[voice.bankSlot].play==0)beginVoiceRelease(voice);
                voice.clipNoteIndex = -1;
            }
        }
    }

    static bool clipEventCrossed(std::uint32_t eventTime,
                                 double from, double to,
                                 bool includeFrom = false)
    {
        return (includeFrom ? static_cast<double>(eventTime) >= from
                            : static_cast<double>(eventTime) > from)
            && static_cast<double>(eventTime) <= to;
    }

    void processClipEvents(const ClipSlot& clip, double from, double to,
                           bool includeFrom = false)
    {
        const std::uint32_t duration = std::max<std::uint32_t>(
            kClipMinimumDurationMs, clip.clipDurationMs);
        // Reuse the release pass to build the gate display for all lanes.
        // Legato may reuse one audio voice for several overlapping pad gates.
        const bool material = materialMode && clip.materialMode;
        if (material) materialClipPads = {};
        // Releases precede attacks at the same loop position, so a note that
        // fills the complete loop retriggers cleanly at the seam.
        for (std::size_t index = 0u; index < clip.clipNoteCount; ++index) {
            const ClipNote& note = clip.clipNotes[index];
            if (material && note.materialLane < kLaneCount && note.sourcePad < 32) {
                double elapsed = to - note.startMs;
                if (elapsed < 0 && pulsarClipCycle > 0) elapsed += duration;
                if (elapsed >= 0 && elapsed < std::min(note.durationMs, duration))
                    materialClipPads[note.materialLane] |= std::uint32_t{1} << note.sourcePad;
            }
            const std::uint32_t end = static_cast<std::uint32_t>(
                (static_cast<std::uint64_t>(note.startMs)
                    + std::min(note.durationMs, duration)) % duration);
            if (clipEventCrossed(end, from, to, includeFrom)) {
                releaseClipVoice(index);
            }
        }
        // New overdub notes are appended until the pass is committed, so the
        // attack array is temporarily unsorted. Preserve correct live
        // overdub playback with a linear fallback; committed clips use the
        // bounded sorted lookup below.
        if (clipRecording && !clipReplacing) {
            for (std::size_t index = 0u; index < clip.clipNoteCount; ++index) {
                if (clipEventCrossed(clip.clipNotes[index].startMs,
                                     from, to, includeFrom)) {
                    triggerClipVoice(clip, index);
                }
            }
            return;
        }
        const auto begin = clip.clipNotes.begin();
        const auto end = begin + clip.clipNoteCount;
        const auto first = includeFrom
            ? std::lower_bound(begin, end, from,
                [](const ClipNote& note, double time) {
                    return static_cast<double>(note.startMs) < time;
                })
            : std::upper_bound(begin, end, from,
                [](double time, const ClipNote& note) {
                    return time < static_cast<double>(note.startMs);
                });
        const auto last = std::upper_bound(first, end, to,
            [](double time, const ClipNote& note) {
                return time < static_cast<double>(note.startMs);
            });
        for (auto event = first; event != last; ++event) {
            triggerClipVoice(clip,
                static_cast<std::size_t>(event - begin));
        }
    }

    void applyClipCurves(const ClipSlot& clip, double position)
    {
        if(layersLive.active)applyLayersCurves(clip,position);
        if (materialMode) materialAutomatedParameters.reset();
        clipControls = controls;
        clipControls.laneScanPaused = false;
        for(int p=0;p<4;++p)splitClipControls[p]=liveControlsForPart(p);
        for(auto& part:splitClipControls)part.laneScanPaused=false;
        clipOutputGain = outputGain;
        for(auto& values:performanceRecorded) values.fill(0);
        if (clip.clipPointCount == 0u || clip.clipDurationMs == 0u) return;
        float algorithm = 0.0f;
        if (sampleClipCurve(clip, static_cast<std::size_t>(LockParameter::algorithm),
                            position, true, algorithm))
            applyLockedValue(clipControls, clipOutputGain,
                static_cast<std::size_t>(LockParameter::algorithm), algorithm);
        // Resolve each part's engine before its dependent discrete curves.
        for (std::size_t part = 0; part < 4; ++part) {
            const auto parameter = static_cast<std::size_t>(LockParameter::algorithm);
            if (sampleClipCurve(clip,kClipPartParameterOffset + part*kLockParameterCount + parameter,
                                position,false,algorithm))
                applyLockedValue(splitClipControls[part],clipOutputGain,parameter,algorithm);
        }
        for (std::size_t lane = 0u; lane < kClipCurveLaneCount; ++lane) {
            if(lane==kClipTimingOffset||clip.clipPointCounts[lane]==0||composerTouched.test(lane))continue;
            float value = 0.0f;
            if(lane>=kClipBoreOffset) {
                const auto group=(lane-kClipBoreOffset)/s3g_thru_bore::fields,field=(lane-kClipBoreOffset)%s3g_thru_bore::fields;
                if((splitEnabled||group/4==0)&&!boreOverrides.test(lane-kClipBoreOffset)&&sampleClipCurve(clip,lane,position,!s3g_thru_bore::discrete(int(field)),value))
                    s3g_thru_bore::set((splitEnabled?splitClipControls[group/4]:clipControls).bore.patches[group%4],int(field),value);
                continue;
            }
            if(lane>=kClipBoreExpressionOffset) {
                const auto offset=lane-kClipBoreExpressionOffset;
                const int part=int(offset/s3g_thru_bore::gestureFields),field=int(offset%s3g_thru_bore::gestureFields);
                if(windModeAllows(part)&&sampleClipCurve(clip,lane,position,true,value))
                    for(auto& voice:voices)
                        if(voice.active&&voice.held&&voice.clipOwned&&voice.midiExternal&&voice.part==part)
                            voice.boreTarget[field]=value;
                continue;
            }
            if(lane>=kClipWindOffset){
                const int part=int((lane-kClipWindOffset)/windFieldCount);
                const int field=int((lane-kClipWindOffset)%windFieldCount);
                if(windModeAllows(part)&&sampleClipCurve(clip,lane,position,field!=windSmooth,value))
                    for(auto& voice:voices)
                        if(voice.active&&voice.held&&voice.clipOwned&&voice.midiExternal&&voice.part==part)
                            voice.windTarget[field]=value;
                continue;
            }
            if(lane>=kClipSourceOffset){
                const auto part=(lane-kClipSourceOffset)/s3g_thru_source::fields,field=(lane-kClipSourceOffset)%s3g_thru_source::fields;
                if((splitEnabled||part==0)&&!sourceMotionOverrides.test(part*s3g_thru_source::fields+field)&&sampleClipCurve(clip,lane,position,!s3g_thru_source::discrete(int(field)),value))
                    s3g_thru_source::set((splitEnabled?splitClipControls[part]:clipControls).sourceMotion,int(field),value);
                continue;
            }
            if(lane>=kClipResonDensityOffset){
                const auto part=lane-kClipResonDensityOffset;
                if((splitEnabled||part==0)&&!resonDensityOverrides[part]&&sampleClipCurve(clip,lane,position,true,value))
                    (splitEnabled?splitClipControls[part]:clipControls).reson.density=std::clamp(value,0.f,100.f);
                continue;
            }
            if(lane>=kClipLowformOffset){
                const auto group=(lane-kClipLowformOffset)/s3g_thru_lowform::fields,field=(lane-kClipLowformOffset)%s3g_thru_lowform::fields;
                if((splitEnabled||group/4==0)&&!lowformOverrides.test(group*s3g_thru_lowform::fields+field)&&sampleClipCurve(clip,lane,position,!s3g_thru_lowform::discrete(int(field)),value)){
                  auto& c=splitEnabled?splitClipControls[group/4]:clipControls;s3g_thru_lowform::set(c.lowform.patches[group%4],int(field),value);
                }continue;
            }
            if(lane>=kClipPartialsOffset){
                const auto group=(lane-kClipPartialsOffset)/s3g_thru_partials::fields,field=(lane-kClipPartialsOffset)%s3g_thru_partials::fields;
                if((splitEnabled||group/4==0)&&!partialsOverrides.test(group*s3g_thru_partials::fields+field)&&sampleClipCurve(clip,lane,position,!s3g_thru_partials::discrete(int(field)),value)){
                  auto& c=splitEnabled?splitClipControls[group/4]:clipControls;s3g_thru_partials::set(c.partials.patches[group%4],int(field),value);
                }continue;
            }
            if(lane>=kClipResonOffset){
                const auto group=(lane-kClipResonOffset)/s3g_thru_reson::fields,field=(lane-kClipResonOffset)%s3g_thru_reson::fields;
                if((splitEnabled||group/4==0)&&!resonOverrides.test(group*s3g_thru_reson::fields+field)&&sampleClipCurve(clip,lane,position,!s3g_thru_reson::discrete(int(field)),value)){
                  auto& c=splitEnabled?splitClipControls[group/4]:clipControls;s3g_thru_reson::set(c.reson.patches[group%4],int(field),value);
                }continue;
            }
            if(lane>=kClipNoiseOffset){
                const auto group=(lane-kClipNoiseOffset)/s3g_thru_noise::fields,field=(lane-kClipNoiseOffset)%s3g_thru_noise::fields;
                if((splitEnabled||group/4==0)&&!noiseOverrides.test(group*s3g_thru_noise::fields+field)&&sampleClipCurve(clip,lane,position,!s3g_thru_noise::discrete(int(field)),value)){
                  auto& c=splitEnabled?splitClipControls[group/4]:clipControls;s3g_thru_noise::set(c.noise.patches[group%4],int(field),value);
                }continue;
            }
            if(lane>=kClipFmOffset){
                const auto group=(lane-kClipFmOffset)/s3g_thru_fm::fields,field=(lane-kClipFmOffset)%s3g_thru_fm::fields;
                if((splitEnabled||group/4==0)&&!fmOverrides.test(group*s3g_thru_fm::fields+field)&&sampleClipCurve(clip,lane,position,!s3g_thru_fm::discrete(int(field)),value)){
                  auto& c=splitEnabled?splitClipControls[group/4]:clipControls;s3g_thru_fm::set(c.fm.patches[group%4],int(field),value);
                }continue;
            }
            if(lane>=kClipScannedOffset){
                const auto group=(lane-kClipScannedOffset)/s3g_thru_scanned::fields,field=(lane-kClipScannedOffset)%s3g_thru_scanned::fields;
                if((splitEnabled||group/4==0)&&!scannedOverrides.test(group*s3g_thru_scanned::fields+field)&&sampleClipCurve(clip,lane,position,!s3g_thru_scanned::discrete(int(field)),value)){
                  auto& c=splitEnabled?splitClipControls[group/4]:clipControls;s3g_thru_scanned::set(c.scanned.patches[group%4],int(field),value);
                }continue;
            }
            if(lane>=kClipTableOffset){
                const auto group=(lane-kClipTableOffset)/s3g_thru_table::fields,field=(lane-kClipTableOffset)%s3g_thru_table::fields;
                if((splitEnabled||group/4==0)&&!tableOverrides.test(group*s3g_thru_table::fields+field)
                    &&sampleClipCurve(clip,lane,position,!s3g_thru_table::discrete(int(field)),value)){
                    auto& c=splitEnabled?splitClipControls[group/4]:clipControls;
                    s3g_thru_table::set(c.table.patches[group%4],int(field),value);
                }continue;
            }
            if(lane>=kClipLayersOffset)continue;
            if (lane >= kClipPartParameterOffset && lane < kClipPartHoldOffset) {
                const std::size_t part=(lane-kClipPartParameterOffset)/kLockParameterCount;
                const std::size_t parameter=(lane-kClipPartParameterOffset)%kLockParameterCount;
                const bool interpolate = splitParameterInterpolates(parameter)
                    && !(parameter == static_cast<std::size_t>(LockParameter::manualLane)
                        && splitClipControls[part].algorithm == Engine::PlaybackAlgorithm::cutups);
                if(sampleClipCurve(clip,lane,position,interpolate,value))
                    applyLockedValue(splitClipControls[part],clipOutputGain,parameter,value);
                continue;
            }
            if(lane>=kClipMidiExpressionOffset) {
                const auto part=(lane-kClipMidiExpressionOffset)/4u,field=(lane-kClipMidiExpressionOffset)%4u;
                if(field<3&&sampleClipCurve(clip,lane,position,true,value))for(auto& voice:voices)
                    if(voice.active&&voice.clipOwned&&voice.sourcePad<0&&voice.part==static_cast<int>(part))voice.midiTarget[field]=value;
                continue;
            }
            if(lane>=kClipNotePressureOffset) {
                if(sampleClipCurve(clip,lane,position,true,value))for(auto& voice:voices)
                    if(voice.active&&voice.clipOwned&&voice.sourcePad<0&&static_cast<std::size_t>(voice.note)==(lane-kClipNotePressureOffset)%128u&&(!splitEnabled||voice.part==static_cast<int>((lane-kClipNotePressureOffset)/128u))) {
                        voice.pressureTarget=clampValue(value,0.0f,1.0f);voice.laneOffset=voice.cutLanePressure=voice.pressureTarget;
                    }
                continue;
            }
            if(lane>=kClipStackPathOffset) {
                const auto owner=(lane-kClipStackPathOffset)/50u,parameter=(lane-kClipStackPathOffset)%50u;
                if(parameter<25u && sampleClipCurve(clip,lane,position,false,value)) {
                    if(owner==0 && !splitEnabled)clipControls.stackPath.setValue(parameter,value);
                    else if(owner>0)splitClipControls[owner-1].stackPath.setValue(parameter,value);
                }
                continue;
            }
            if(lane>=kClipPerformanceOffset) {
                if(sampleClipCurve(clip,lane,position,false,value))
                    performanceRecorded[(lane-kClipPerformanceOffset)/9u][(lane-kClipPerformanceOffset)%9u]=value;
                continue;
            }
            if(lane>=kClipPartHoldOffset) {
                if(sampleClipCurve(clip,lane,position,false,value)) splitClipControls[lane-kClipPartHoldOffset].laneScanPaused=value>=.5f;
                continue;
            }
            bool interpolate = lane < kClipStackPositionLaneOffset
                && lane != static_cast<std::size_t>(LockParameter::effectOrder)
                && lane != static_cast<std::size_t>(LockParameter::effectReverbAlgorithm)
                && lane != static_cast<std::size_t>(LockParameter::cutLaneAdvance)
                && lane != static_cast<std::size_t>(LockParameter::splitCurve)
                && lane != static_cast<std::size_t>(LockParameter::formantFreeze)
                && lane != static_cast<std::size_t>(LockParameter::formantFreezePosition)
                && lane != static_cast<std::size_t>(LockParameter::stochasticSourceHold)
                && lane != static_cast<std::size_t>(LockParameter::stochasticHoldPosition)
                && lane != static_cast<std::size_t>(LockParameter::pulsarSourceHold)
                && lane != static_cast<std::size_t>(LockParameter::pulsarHoldPosition)
                && !(lane == static_cast<std::size_t>(LockParameter::manualLane)
                    && clipControls.algorithm == Engine::PlaybackAlgorithm::cutups);
            const auto discreteIndex=lane<kLockParameterCount?lane:lane>=kClipPartParameterOffset&&lane<kClipPartParameterOffset+4*kLockParameterCount?(lane-kClipPartParameterOffset)%kLockParameterCount:kLockParameterCount;
            if(discreteIndex<kLockParameterCount&&kComposerDiscreteLocks[discreteIndex])interpolate=false;
            if (!sampleClipCurve(clip, lane, position, interpolate, value)) {
                continue;
            }
            if (lane < kLockParameterCount) {
                if (materialMode) materialAutomatedParameters.set(lane);
                applyLockedValue(clipControls, clipOutputGain, lane, value);
            } else if (lane < kClipStackPositionLaneOffset) {
                const int pad = static_cast<int>(
                    lane - kClipPressureLaneOffset);
                for (auto& voice : voices) {
                    if (voice.active && voice.clipOwned
                        && voice.sourcePad == pad) {
                        if (voice.material.lane >= 0)
                            voice.material.cursor.pressure = clampValue(value,0.0f,1.0f);
                        else {
                            voice.pressureTarget=clampValue(value,0.0f,1.0f);
                            voice.laneOffset = clampValue(value, 0.0f, 1.0f);
                            voice.cutLanePressure = voice.laneOffset;
                        }
                    }
                }
            } else if (lane < kClipStackHoldLane) {
                const int pad = static_cast<int>(
                    lane - kClipStackPositionLaneOffset);
                for (auto& voice : voices) {
                    if (voice.active && voice.clipOwned
                        && voice.sourcePad == pad) {
                        voice.recordedStackPhase = clampValue(
                            value, 0.0f, 1.0f);
                        voice.recordedStackPhaseValid = true;
                    }
                }
            } else if (lane == kClipStackHoldLane) {
                clipControls.laneScanPaused = value >= 0.5f;
            }
        }
    }

    void setClipRecordMode(ClipRecordMode mode)
    {
        if (clipRecording || mode == clipRecordMode) return;
        clipRecordMode = mode;
        markPersistentStateDirty();
    }

    void beginClipRecording()
    {
        if (materialFolderLoadPending()) { setError("Wait for the Material folder"); return; }
        cancelSequenceGenerate();
        ClipSlot* clip = activeClipSlot();
        if (!clip || (clipPreparationInFlight() && !partCaptureRecording)) {
            setError("Wait for the queued clip to finish preparing");
            return;
        }
        const bool overdub = clipRecordMode == ClipRecordMode::overdub
            && clip->clipRecorded
            && clip->clipDurationMs >= kClipMinimumDurationMs;
        if (overdub && clip->takeCount >= kClipTakeLimit) {
            setError("Performance take limit reached");
            return;
        }
        clearError();
        if (!overdub) pushClipUndo(activeClip);
        else captureCurrentStackPaths(*clip);
        chainEnabled = false;
        chainNextSlot = -1;
        clipReplacing = !overdub;
        clipRecordingTake = overdub ? clip->takeCount : 0u;
        composerCloseTouches();
        if (!overdub) {
            clip->touchCount=0;clip->touchLanes.reset();
            splitMixerOverrides.fill(false);
            clip->clipNoteCount = 0u;
            clip->clipPointCount = 0u;
            clip->takeCount = 0u;
            clip->noteCapacityReached = false;
            clip->pointCapacityReached = false;
            clip->clipPointStarts.fill(0u);
            clip->clipPointCounts.fill(0u);
            clip->clipDurationMs = 0u;
            clip->clipRecorded = false;
            captureSplitClip(*clip);
            clipPlaying = false;
            clipPositionMs = 0.0;
            clipAbsolutePositionMs = 0.0;
            pulsarClipCycle = 0;
            releaseClipVoices();
        } else if (!clipPlaying) {
            clipPlaying = true;
            if(!clipRecording){layersOverrides.reset();tableOverrides.reset();scannedOverrides.reset();fmOverrides.reset();noiseOverrides.reset();resonOverrides.reset();resonDensityOverrides.reset();lowformOverrides.reset();boreOverrides.reset();partialsOverrides.reset();sourceMotionOverrides.reset();}
            clipNeedsStart = true;
        }
        clipOpenNoteIndices.fill(-1);
        clipLastPressureTimes.fill(0xffffffffu);
        clipLastPressureValues.fill(-1.0f);
        clipLastPointIndices.fill(-1);
        // Each overdub owns its gesture points. Do not seed thinning from a
        // previous take or a new pass could mutate data that Undo Take must
        // preserve.
        clipRecordStartNoteCount = clip->clipNoteCount;
        clipRecordStartPointCount = clip->clipPointCount;
        clipRecordStartSample = renderClockSamples.load(
            std::memory_order_relaxed);
        if(sequenceMode()&&overdub)refreshSequencePlayback();
        invalidateSequenceRecipePlayback();
        clipRecording = true;
        beginTimingRecording();
        capturePerformanceInitialState();
        seedControlLfoRecording();
        seedTableRecording();
        seedMidiRecording();
        seedLayersRecording();seedSequenceRecording();
        if(splitEnabled) {
            for(int part=0;part<partCount();++part) captureClipPoint(ClipPointType::partHold,0u,part,
                settingsForPart(part).stackHold?1.0f:0.0f);
        } else if (clipReplacing || stackScanPaused) {
            captureClipPoint(ClipPointType::stackHold, 0u, -1,
                             stackScanPaused ? 1.0f : 0.0f);
        }
        if (materialMode) captureHeldMaterial();
        // A performance may already be underway when Record is pressed. Seed
        // those held free-play voices at the record origin/current overdub
        // phase so their later note-offs close valid captured notes.
        for (const auto& voice : voices) {
            if (!voice.active || !voice.held || voice.sliceAudition || voice.material.lane >= 0) continue;
            if (!voice.clipOwned) {
                if(!monoKeyInput(voice.part,voice.sourcePad) || voice.bankAsset>=0)
                    captureClipNoteOn(voice.note, voice.velocity, voice.sourcePad, voice.part);
                if (voice.sourcePad >= 0 && voice.sourcePad < 32) {
                    captureClipPoint(ClipPointType::pressure, 0u,
                                     voice.sourcePad, settingsForPart(voice.part).pressure==1||settingsForPart(voice.part).pressure==4?voice.laneOffset:voice.pressureTarget);
                } else {
                    captureClipPoint(ClipPointType::notePressure,voice.note,splitEnabled?voice.part:0,settingsForPart(voice.part).pressure==1||settingsForPart(voice.part).pressure==4?voice.laneOffset:voice.pressureTarget);
                }
            }
            if (settingsForPart(voice.part).stackHold) captureClipStackPosition(voice);
        }
        for(int owner=0;owner<(splitEnabled?partCount():1);++owner)
            if(settingsForPart(owner).voiceMode) {
            std::array<const HeldKey*,288> ordered {};std::size_t count=0;
            for(const auto& key:heldKeys[owner])if(key.note>=0 && monoKeyInput(owner,key.pad))ordered[count++]=&key;
            std::sort(ordered.begin(),ordered.begin()+count,[](const HeldKey* a,const HeldKey* b){return a->age<b->age;});
            for(std::size_t i=0;i<count;++i) {
                const auto& key=*ordered[i];
                const int captureKey=clipCaptureKey(key.note,key.pad,owner);
                if(captureKey>=0 && clipOpenNoteIndices[captureKey]<0)captureClipNoteOn(key.note,key.velocity,key.pad,owner);
            }
        }
        for (const auto& roll : rolls) {
            if (!roll.active || !roll.held || roll.clipOwned
                || roll.sourcePad < 0 || roll.sourcePad >= 32) continue;
            captureClipNoteOn(roll.note, 100, roll.sourcePad);
            captureClipPoint(ClipPointType::rollPosition, 0u,
                roll.sourcePad,
                static_cast<float>(roll.capturedSourceCount));
            captureClipPoint(ClipPointType::rollLanePosition, 0u,
                roll.sourcePad, 1.0f);
        }
        composerRecordSession=composerRecordConfigured;
        clipFinishPending = false;
        clip->occupied = true;
        activeClipOccupied = true;
        markPersistentStateDirty();
    }

    void finishClipRecording()
    {
        ClipSlot* clip = activeClipSlot();
        if (!clipRecording || !clip) return;
        composerCloseTouches();++composerPerformanceRevision;
        const auto composerRecordedVoices=composerVoiceIds();
        for (std::size_t key = 0u; key < clipOpenNoteIndices.size(); ++key) {
            const int index = clipOpenNoteIndices[key];
            if (index < 0 || index >= static_cast<int>(clip->clipNoteCount)) continue;
            const double elapsed = std::max(1.0,
                clipCaptureAbsoluteMs() - clipOpenNoteStarts[key]);
            clip->clipNotes[static_cast<std::size_t>(index)].durationMs =
                static_cast<std::uint32_t>(clampValue(
                    elapsed, 1.0, static_cast<double>(kClipMaximumDurationMs)));
        }
        clipOpenNoteIndices.fill(-1);
        if (clipReplacing
            || clip->clipDurationMs < kClipMinimumDurationMs) {
            clip->clipDurationMs = static_cast<std::uint32_t>(clampValue(
                clipCaptureAbsoluteMs(),
                static_cast<double>(kClipMinimumDurationMs),
                static_cast<double>(kClipMaximumDurationMs)));
            clip->recordedTempoBpm = timingRecordReferenceBpm;
            clip->recordedBeats = static_cast<float>(
                static_cast<double>(clip->clipDurationMs)
                * static_cast<double>(timingRecordReferenceBpm) / 60000.0);
        }
        const std::uint32_t duration = clip->clipDurationMs;
        for (std::size_t index = 0u; index < clip->clipNoteCount; ++index) {
            ClipNote& note = clip->clipNotes[index];
            note.startMs %= duration;
            note.durationMs = clampValue(note.durationMs, 1u, duration);
        }
        for (std::size_t index = 0u; index < clip->clipPointCount; ++index) {
            clip->clipPoints[index].timeMs %= duration;
        }
        std::sort(clip->clipNotes.begin(),
                  clip->clipNotes.begin() + clip->clipNoteCount,
                  [](const ClipNote& left, const ClipNote& right) {
                      return left.startMs < right.startMs;
                  });
        composerRemapVoices(composerRecordedVoices);
        rebuildClipPointIndex(*clip);
        invalidateSequenceRecipePlayback();
        clip->clipRecorded = true;
        const bool passHasContent = clip->clipNoteCount > clipRecordStartNoteCount
            || clip->clipPointCount > clipRecordStartPointCount;
        if (clipReplacing) {
            clip->takeCount = 1u;
        } else if (passHasContent) {
            clip->takeCount = static_cast<std::uint8_t>(clipRecordingTake + 1u);
        }
        clip->occupied = true;
        clipRecording = false;
        layersOverrides.reset();tableOverrides.reset();scannedOverrides.reset();fmOverrides.reset();noiseOverrides.reset();resonOverrides.reset();resonDensityOverrides.reset();lowformOverrides.reset();boreOverrides.reset();partialsOverrides.reset();sourceMotionOverrides.reset();
        sequenceOverrides={};sequenceRecipeOverrides={};
        clipFinishPending = false;
        clipPlaying = true;
        if (clipReplacing) {
            clipPositionMs = 0.0;
            clipAbsolutePositionMs = 0.0;
            pulsarClipCycle = 0;
            if(!clipRecording){layersOverrides.reset();tableOverrides.reset();scannedOverrides.reset();fmOverrides.reset();noiseOverrides.reset();resonOverrides.reset();resonDensityOverrides.reset();lowformOverrides.reset();boreOverrides.reset();partialsOverrides.reset();sourceMotionOverrides.reset();}
            clipNeedsStart = true;
        }
        markPersistentStateDirty();
    }

    void toggleClipRecording()
    {
        if (clipRecording) finishClipRecording();
        else beginClipRecording();
    }

    void clearClipSlot(int index)
    {
        if (index < 0 || index >= static_cast<int>(clipSlots.size())
            || clipRecording || bankJob.load(std::memory_order_acquire)) return;
        pushClipUndo(index);
        ClipSlot& clip = clipSlots[static_cast<std::size_t>(index)];
        clip.clipNoteCount = 0u;
        clip.clipPointCount = 0u;
        clip.touchCount=0;clip.touchLanes.reset();
        clip.clipPointStarts.fill(0u);
        clip.clipPointCounts.fill(0u);
        clip.clipDurationMs = 0u;
        clip.clipRecorded = false;
        clip.takeCount = 0u;
        initializeSequenceClip(clip);
        if(index==activeClip&&sequenceMode()){sequenceLive=sequencePlayback=clip.sequence;resetSequenceClock();}
        clip.noteCapacityReached = false;
        clip.pointCapacityReached = false;
        if (index == queuedClip) {
            queuedClip = -1;
            chainNextSlot = -1;
        }
        bool ownsSamples = false;
        for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
            if (clip.laneSourceKinds[lane] != LaneSourceKind::empty) {
                ownsSamples = true;
                break;
            }
        }
        clip.occupied = ownsSamples;
        if (index == activeClip) {
            activeClipOccupied = clip.occupied;
            clipPositionMs = 0.0;
            clipAbsolutePositionMs = 0.0;
            pulsarClipCycle = 0;
            clipPlaying = false;
            releaseClipVoices();
        }
        markPersistentStateDirty();
    }

    // Clear performance events without touching authored sequence content,
    // sample assignments, clip span or the running sequence clocks.
    void clearRecordedPerformance()
    {
        auto* clip=activeClipSlot();if(!clip)return;
        if(clipRecording||audioRecording()||bankJob.load(std::memory_order_acquire)){
            setError("Finish recording before clearing performance");return;
        }
        if(patternBusy()||clipPreparationInFlight()){
            setError("Finish clip transition before clearing performance");return;
        }
        clearError();
        if(!clip->clipNoteCount&&!clip->clipPointCount&&clip->takeCount<=1&&(!clip->clipRecorded||sequenceMode()))return;
        cancelSequenceGenerate();pushClipUndo(activeClip);
        clip->touchCount=0;clip->touchLanes.reset();
        clip->clipNoteCount=clip->clipPointCount=0;
        clip->clipPointStarts.fill(0);clip->clipPointCounts.fill(0);
        clip->noteCapacityReached=clip->pointCapacityReached=false;
        clipOpenNoteIndices.fill(-1);clipLastPointIndices.fill(-1);
        clipLastPressureTimes.fill(0xffffffffu);clipLastPressureValues.fill(-1.f);
        for(auto& voice:voices)if(voice.clipOwned&&!voice.sequence.active){
            voice.held=false;beginVoiceRelease(voice);voice.clipNoteIndex=-1;
        }
        releaseClipRolls();
        for(auto& values:performanceRecorded)values.fill(0);
        layersRecorded=layersLive;layersOverrides.reset();tableOverrides.reset();scannedOverrides.reset();fmOverrides.reset();noiseOverrides.reset();resonOverrides.reset();resonDensityOverrides.reset();lowformOverrides.reset();boreOverrides.reset();partialsOverrides.reset();sourceMotionOverrides.reset();
        sequenceOverrides={};sequenceRecipeOverrides={};
        sequencePlayback=sequenceLive;invalidateSequenceRecipePlayback();syncSequenceRatePhases();
        if(sequenceMode()){
            clip->clipRecorded=true;clip->takeCount=1;
            if(clip->clipDurationMs<kClipMinimumDurationMs){
                clip->recordedTempoBpm=tempoBpm;clip->recordedBeats=4;
                clip->clipDurationMs=std::uint32_t(std::lround(240000.f/tempoBpm));
                clip->timingMode=ClipTimingMode::beatSync;
            }
        } else {
            clip->clipRecorded=false;clip->takeCount=0;
            clipPlaying=clipLaunchPending=clipNeedsStart=false;
            clipPositionMs=clipAbsolutePositionMs=0;
        }
        applyClipCurves(*clip,clipPositionMs);
        captureActiveClip(false);++sequenceRevision;markPersistentStateDirty();
    }

    void clearActiveClip() { clearClipSlot(activeClip); }

    int nextEnabledChainSlot(int after) const
    {
        for (std::size_t offset=1;offset<=playingChain().entries.size();++offset) {
            const int slot=(after+static_cast<int>(offset))%static_cast<int>(playingChain().entries.size());
            if(!playingChain().loop && slot<=after)return -1;
            if(playingChain().entries[static_cast<std::size_t>(slot)].enabled)return slot;
        }
        return -1;
    }
    int firstEnabledChainSlot() const
    {
        for(std::size_t slot=0;slot<playingChain().entries.size();++slot)
            if(playingChain().entries[slot].enabled)return static_cast<int>(slot);
        return -1;
    }
    void prepareNextChainClip()
    {
        if(patternBusy())return;
        if(chainLaunchBank>=0){prepareChainLaunch();return;}
        if(!chainEnabled)return;
        const int first=firstEnabledChainSlot();if(first<0)return;
        if(chainPosition<0 || chainPosition>=static_cast<int>(playingChain().entries.size())
            || !playingChain().entries[static_cast<std::size_t>(chainPosition)].enabled) {
            chainPosition=first;chainRepeat=0;
        }
        if(!chainLaunchingFirst)chainNextSlot=nextEnabledChainSlot(chainPosition);
        if(chainNextSlot<0)return;
        queuedClip=playingChain().entries[static_cast<std::size_t>(chainNextSlot)].clip;
        ChainFadeSettings fade;const auto* settings=resolveChainFade(chainNextSlot,fade,chainPlayBank);
        if(wantsPatternFade(settings))stopPreviewWithFade();
        const auto state=static_cast<ClipPrepareState>(clipPrepareState.load(std::memory_order_acquire));
        if(state==ClipPrepareState::ready && preparedClip.load(std::memory_order_relaxed)==queuedClip)return;
        if((state==ClipPrepareState::requested||state==ClipPrepareState::loading)
            && clipPrepareRequest.load(std::memory_order_relaxed)==queuedClip)return;
        requestClipPreparation(queuedClip);
    }
    void advanceClipChain()
    {
        if(patternBusy())return;
        if(chainLaunchBank>=0){launchQueuedChain();return;}
        if(!chainEnabled)return;
        const int first=firstEnabledChainSlot();if(first<0)return;
        if(chainPosition<0 || chainPosition>=static_cast<int>(playingChain().entries.size())
            || !playingChain().entries[static_cast<std::size_t>(chainPosition)].enabled) {
            chainPosition=first;chainRepeat=0;
        }
        if(chainNextSlot<0)prepareNextChainClip();
        const auto& current=playingChain().entries[static_cast<std::size_t>(chainPosition)];
        if(!chainLaunchingFirst) {
            if(current.repeats==0 && !chainAdvanceRequested)return;
            if(chainRepeat<16)++chainRepeat;
            if(!chainAdvanceRequested && chainRepeat<current.repeats)return;
        }
        if(chainNextSlot<0)prepareNextChainClip();
        if(chainNextSlot<0) {
            if(!playingChain().loop) {
                chainAdvanceRequested=false;queuedClip=-1;
                if(playingChain().stop)setClipPlaying(false); // Keep this chain armed for Play to restart it.
                else chainEnabled=false;
                markPersistentStateDirty();
            }
            return;
        }
        const int row=chainNextSlot,target=playingChain().entries[static_cast<std::size_t>(row)].clip;
        queuedClip=target;
        if(clipPrepareState.load(std::memory_order_acquire)!=static_cast<int>(ClipPrepareState::ready)
            || preparedClip.load(std::memory_order_relaxed)!=target) {requestClipPreparation(target);return;}
        ChainFadeSettings fade;const auto* settings=resolveChainFade(row,fade,chainPlayBank);
        if(!activatePreparedClip(settings))return;
        chainPosition=row;chainNextSlot=-1;chainRepeat=0;chainAdvanceRequested=false;chainLaunchingFirst=false;
        prepareNextChainClip();
    }

    void serviceClipBeforeBlock()
    {
        if(!patternRenderOnly)servicePatternReturn();
        if(chainLaunchBank>=0 && !patternBusy())prepareChainLaunch();
        auto prepareState = static_cast<ClipPrepareState>(
            clipPrepareState.load(std::memory_order_acquire));
        if (queuedClip >= 0
            && prepareState == ClipPrepareState::ready
            && preparedClip.load(std::memory_order_relaxed)
                != queuedClip) {
            preparedClip.store(-1, std::memory_order_relaxed);
            clipPrepareState.store(static_cast<int>(ClipPrepareState::idle),
                                      std::memory_order_release);
            prepareState = ClipPrepareState::idle;
        }
        // A disabled/reselected chain can leave a completed prefetch with no
        // owner. Retire its publication only after the loader has finished.
        if(queuedClip<0 && (prepareState==ClipPrepareState::ready || prepareState==ClipPrepareState::error)) {
            preparedClip.store(-1,std::memory_order_relaxed);
            clipPrepareState.store(static_cast<int>(ClipPrepareState::idle),std::memory_order_release);
            prepareState=ClipPrepareState::idle;
        }
        if (queuedClip >= 0
            && prepareState == ClipPrepareState::idle) {
            requestClipPreparation(queuedClip);
            prepareState = ClipPrepareState::requested;
        }
        if (!clipPlaying && !chainEnabled && chainLaunchBank<0 && queuedClip >= 0
            && prepareState == ClipPrepareState::ready
            && preparedClip.load(std::memory_order_relaxed)
                == queuedClip) {
            activatePreparedClip();
        } else if (queuedClip >= 0
                   && prepareState == ClipPrepareState::error) {
            setError("Queued clip sample preparation failed");
        }
        if(!clipPlaying && chainLaunchBank>=0){launchQueuedChain();return;}
        if (!clipPlaying) return;
        ClipSlot* clip = activeClipSlot();
        if (!clip || !clip->clipRecorded
            || clip->clipDurationMs < kClipMinimumDurationMs) {
            if (queuedClip >= 0
                && prepareState == ClipPrepareState::ready
                && preparedClip.load(std::memory_order_relaxed)
                    == queuedClip) {
                if(chainLaunchBank>=0)launchQueuedChain();
                else if(chainEnabled && (chainLaunchingFirst||chainAdvanceRequested))advanceClipChain();
                else if(!chainEnabled)activatePreparedClip();
                clipPositionMs = 0.0;
                clipAbsolutePositionMs = 0.0;
                pulsarClipCycle = 0;
                if(!clipRecording){layersOverrides.reset();tableOverrides.reset();scannedOverrides.reset();fmOverrides.reset();noiseOverrides.reset();resonOverrides.reset();resonDensityOverrides.reset();lowformOverrides.reset();boreOverrides.reset();partialsOverrides.reset();sourceMotionOverrides.reset();}
                clipNeedsStart = true;
            }
            return;
        }
        resolveSharedTiming();
        applyClipCurves(*clip, clipPositionMs);
        if (clipNeedsStart) {
            if (materialMode && !materialMapsReadyForPlayback()) return;
            processClipEvents(*clip, 0.0, 0.0, true);
            clipNeedsStart = false;
        }
    }

    void serviceClipAfterBlock(std::size_t frames)
    {
        renderClockSamples.fetch_add(frames, std::memory_order_relaxed);
        advanceSequenceClock(frames);
        const double previousBeat = transportBeats;
        if(!midiSyncSource||!midiClockStopped)transportBeats += static_cast<double>(frames)
            / static_cast<double>(std::max(1.0f, sampleRate))
            * static_cast<double>(playbackTempoBpm()) / 60.0;
        if (clipLaunchPending) {
            const double quantum = launchQuantize == LaunchQuantize::bar
                ? 4.0 : 1.0;
            if (std::floor(previousBeat / quantum)
                < std::floor(transportBeats / quantum)) {
                clipLaunchPending = false;
                startClipPlaybackNow();
                return;
            }
        }
        if (clipRecording && clipReplacing
            && (captureElapsedMs() >= static_cast<double>(kClipMaximumDurationMs)||clipCaptureAbsoluteMs()>=kClipMaximumDurationMs)) {
            clipFinishPending = true;
        }
        if(clipRecording&&clipReplacing){const double rate=timingRecordBeatSync?playbackTempoBpm()/std::max(1.f,timingRecordReferenceBpm):1.;clipAbsolutePositionMs+=double(frames)*1000./sampleRate*rate;}
        if (!clipPlaying || (materialMode && clipNeedsStart)) return;
        ClipSlot* clip = activeClipSlot();
        if (!clip || !clip->clipRecorded || clip->clipDurationMs < kClipMinimumDurationMs) {
            if(chainLaunchBank>=0 || (chainEnabled && (chainLaunchingFirst || chainAdvanceRequested)))advanceClipChain();
            return;
        }
        const double duration = static_cast<double>(clip->clipDurationMs);
        double rate = clampValue(
            static_cast<double>(clip->clipRate), 0.25, 4.0);
        if (clip->timingMode == ClipTimingMode::beatSync
            && clip->recordedTempoBpm > 0.0f) {
            rate *= static_cast<double>(playbackTempoBpm())
                / static_cast<double>(clip->recordedTempoBpm);
        }
        const double advance = static_cast<double>(frames) * 1000.0
            / static_cast<double>(std::max(1.0f, sampleRate)) * rate;
        const double previous = clipPositionMs;
        // Advance in physical time, then resolve the authored/grooved timeline.
        // Keeping clipPositionMs musical also keeps gestures and note releases
        // aligned, with no edits to stored points or the audio playback rate.
        double next = clipSwingTime(*clip, previous, false) + advance;
        if (next < duration) {
            next = clipSwingTime(*clip, next, true);
            clipAbsolutePositionMs += next - previous;
            processClipEvents(*clip, previous, next);
            clipPositionMs = next;
            return;
        }
        const double remainder=clipSwingTime(*clip,std::fmod(next,duration),true);
        clipAbsolutePositionMs += std::floor(next / duration) * duration - previous + remainder;
        processClipEvents(*clip, previous, duration);
        patternBoundaryPosition=remainder;
        const int beforeClip = activeClip;
        const auto beforeLaunch=clipLaunchSerial;
        if (chainLaunchBank>=0 || (chainEnabled && firstEnabledChainSlot() >= 0)) {
            advanceClipChain();
        } else if (queuedClip >= 0) {
            const auto prepareState = static_cast<ClipPrepareState>(
                clipPrepareState.load(std::memory_order_acquire));
            if (prepareState == ClipPrepareState::ready
                && preparedClip.load(std::memory_order_relaxed)
                    == queuedClip) {
                activatePreparedClip();
            } else if (prepareState == ClipPrepareState::idle
                       || prepareState == ClipPrepareState::error) {
                requestClipPreparation(queuedClip);
            }
        }
        patternBoundaryPosition=-1;
        if(!clipPlaying)return; // STOP must not process the next loop's note-ons.
        if (activeClip != beforeClip || beforeLaunch!=clipLaunchSerial) {
            releaseClipVoices();
            clipPositionMs = 0.0;
            clipAbsolutePositionMs = 0.0;
            pulsarClipCycle = 0;
            if(!clipRecording){layersOverrides.reset();tableOverrides.reset();scannedOverrides.reset();fmOverrides.reset();noiseOverrides.reset();resonOverrides.reset();resonDensityOverrides.reset();lowformOverrides.reset();boreOverrides.reset();partialsOverrides.reset();sourceMotionOverrides.reset();}
            clipNeedsStart = true;
            return;
        }
        ++pulsarClipCycle;
        next = remainder;
        clipPositionMs = next;
        processClipEvents(*clip, 0.0, next, true);
    }

    void startClipPlaybackNow()
    {
        if(namingBusy()){setError("Finish file naming first");return;}
        resetSequenceClock();resetControlLfos(true);sequenceOverrides={};sequenceRecipeOverrides={};
        splitMixerOverrides.fill(false);
        clipPlaying = true;
        releaseClipVoices();
        clipPositionMs = 0.0;
        clipAbsolutePositionMs = 0.0;
        pulsarClipCycle = 0;
        if(!clipRecording){layersOverrides.reset();tableOverrides.reset();scannedOverrides.reset();fmOverrides.reset();noiseOverrides.reset();resonOverrides.reset();resonDensityOverrides.reset();lowformOverrides.reset();boreOverrides.reset();partialsOverrides.reset();sourceMotionOverrides.reset();}
        clipNeedsStart = true;
        if(chainLaunchBank>=0){prepareChainLaunch();return;}
        if (chainEnabled) {
            const int first = firstEnabledChainSlot();
            if (first >= 0) {
                chainPosition = first;
                chainRepeat = 0;
                const int target = playingChain().entries[static_cast<std::size_t>(first)].clip;
                if (target != activeClip) {
                    chainNextSlot = first;
                    chainLaunchingFirst=true;
                    queuedClip = target;
                    requestClipPreparation(target);
                } else {
                    chainLaunchingFirst=false;chainAdvanceRequested=false;chainNextSlot = -1;
                    prepareNextChainClip();
                }
            }
        }
    }

    void setClipPlaying(bool running)
    {
        if(running&&namingBusy()){setError("Finish file naming first");return;}
        postPatternCommand(2,running?1:0);
        if(running&&!clipPlaying)resetControlLfos(true);
        if (!running) {
            stopSequenceMidiClock();
            chainLaunchBank=chainLaunchSlot=-1;
            if (!clipPlaying && !clipLaunchPending) return;
            clipLaunchPending = false;
            clipPlaying = false;
            releaseClipVoices();stopSequenceAudition();
            clipPositionMs = 0.0;
            clipAbsolutePositionMs = 0.0;
            pulsarClipCycle = 0;
            clipNeedsStart = false;
            chainNextSlot = -1;chainAdvanceRequested=false;chainLaunchingFirst=false;
            if(chainEnabled)queuedClip=-1;
            return;
        }
        if (clipPlaying || clipLaunchPending) return;
        if (launchQuantize == LaunchQuantize::off) {
            startClipPlaybackNow();
        } else {
            clipLaunchPending = true;
            releaseClipVoices();
            clipPositionMs = 0.0;
            clipAbsolutePositionMs = 0.0;
            pulsarClipCycle = 0;
            clipNeedsStart = false;
        }
    }

    bool workingClipHasContent() const
    {
        const ClipSlot* clip = activeClipSlot();
        bool synth=listUsesAlgorithm(int(Engine::PlaybackAlgorithm::table))||listUsesAlgorithm(int(Engine::PlaybackAlgorithm::scanned))||listUsesAlgorithm(int(Engine::PlaybackAlgorithm::fm))||listUsesAlgorithm(int(Engine::PlaybackAlgorithm::noise))||listUsesAlgorithm(int(Engine::PlaybackAlgorithm::reson))||listUsesAlgorithm(int(Engine::PlaybackAlgorithm::lowform))||listUsesAlgorithm(int(Engine::PlaybackAlgorithm::bore))||listUsesAlgorithm(int(Engine::PlaybackAlgorithm::partials));
        for(int part=0;part<(splitEnabled?partCount():1);++part)
            synth|=Engine::sourceFree(liveControlsForPart(part).algorithm);
        for(int part=0;part<(splitEnabled?partCount():1);++part)synth|=liveControlsForPart(part).sourceMotion.v[8]!=0;
        return synth || (clip && clip->clipRecorded
            && clip->clipDurationMs >= kClipMinimumDurationMs);
    }

    void markPersistentStateDirty()
    {
        if(composerOwned.load(std::memory_order_acquire))return;
        composerUndoReady.store(false,std::memory_order_release);
        persistentStateDirty = true;
        ++persistentRevision;
        lastPersistentEditFrame = renderClockSamples.load(std::memory_order_relaxed);
    }

    // Page clipboards are session tools, not project or MIDI identities.
    bool pageActionApplying = false, undoPageCompValid = false, undoPageCompValue = true;
    std::vector<int> pageClipboardIds;
    std::vector<float> pageClipboardValues;
    std::string pageClipboardGroup;
    int pageClipboardEngine = -1;
    bool pageLaneReady = false, pagePathReady = false, pageGeneratorReady = false;
    s3g_thru_sequence::Generator pageGeneratorClipboard;
    s3g_thru_sequence::Lane pageLaneClipboard;
    s3g_thru_sequence::SoundLocks pageLaneSounds;
    s3g_daisy::ThruStackPath pagePathClipboard;
    std::string pageActionContext() const {
        return std::to_string(performanceMode())+","+std::to_string(activeClip)+","+
            std::to_string(splitFocus)+","+std::to_string(selectedLane)+","+
            std::to_string(int(controls.algorithm))+","+std::to_string((sequenceSoundEditing()?sequenceEditStep+32:sequenceStep))+","+
            std::to_string(sequenceChild)+","+std::to_string(voiceEngineSettings.edit)+","+std::to_string(controlLfoEdit)+","+std::to_string(layersEditCorner)+","+std::to_string(chainBankIndex)+","+std::to_string(chainEditSlot);
    }
    void pushClipUndo(int index)
    {
        if(pageActionApplying)return;
        composerUndoPerformance=false;composerHistoryUndone=false;composerHistoryClip=-1;
        undoPageCompValid=false;
        undoHasChainClip=false;
        undoIsBank=false;undoIsChain=false;undoIsSlice=false;undoIsSequenceGenerate=false;
        if (index < 0 || index >= static_cast<int>(clipSlots.size())) return;
        if (index == activeClip) captureActiveClip(false);
        undoClip = clipSlots[static_cast<std::size_t>(index)];
        undoClipIndex = index;
        undoAvailable = true;
    }

    void restoreUndo()
    {
        if (materialFolderLoadPending()) { setError("Wait for the Material folder"); return; }
        ++composerPerformanceRevision;
        if(composerUndoPerformance&&undoAvailable&&!clipRecording&&!audioRecording()){composerRestorePerformanceUndo();return;}
        if(composerPhase.load(std::memory_order_acquire)==composerIdle&&composerUndoReady.load(std::memory_order_acquire)&&composerWork){
            char command[224]{};std::snprintf(command,sizeof(command),"%s|undo-%llu|undo||%llu",composerOwner.data(),static_cast<unsigned long long>(composerClock()),static_cast<unsigned long long>(persistentRevision));setComposerParam("composer_command",command);composerOwned.store(true,std::memory_order_release);return;
        }
        if(bankJob.load(std::memory_order_acquire)){setError("Finish Bank capture/save before undo");return;}
        if(undoAvailable && undoIsSlice){restoreSliceUndo();return;}
        if(undoAvailable && undoIsBank && undoBankEdit())return;
        if(undoAvailable && undoIsChain){restoreChainUndo();return;}
        if(undoSequenceGenerate())return;
        if (pendingCaptureSaveMask != 0u && !serviceMaintenance()) {
            setError("Wait for the recording archive before undoing");
            return;
        }
        if (!undoAvailable || undoClipIndex < 0
            || undoClipIndex >= static_cast<int>(clipSlots.size())) return;
        if (clipPreparationInFlight()) {
            setError("Wait for the queued clip to finish preparing");
            return;
        }
        clipSlots[static_cast<std::size_t>(undoClipIndex)] = undoClip;
        if (activeClip == undoClipIndex) activateStoredClip(activeClip);
        if(undoPageCompValid){polyphonyCompensation=undoPageCompValue;undoPageCompValid=false;}
        undoAvailable = false;
        markPersistentStateDirty();
    }

    void undoLastClipTake()
    {
        ClipSlot* clip = activeClipSlot();
        if (!clip || clipRecording) {
            setError("Stop performance recording before undoing a take");
            return;
        }
        if (clipPreparationInFlight()) {
            setError("Wait for the queued clip to finish preparing");
            return;
        }
        if (!clip->clipRecorded || clip->takeCount <= 1u) {
            setError("No overdub take to undo");
            return;
        }
        clearError();
        const std::uint8_t removedTake = static_cast<std::uint8_t>(
            clip->takeCount - 1u);
        std::uint16_t touchWrite=0;for(int i=0;i<clip->touchCount;++i)if(clip->touchSpans[i].take!=removedTake)clip->touchSpans[touchWrite++]=clip->touchSpans[i];clip->touchCount=touchWrite;rebuildTouchLanes(*clip);
        for(std::size_t i=0;i<clip->clipPointCount;++i){const auto& point=clip->clipPoints[i];
            const auto index=point.sourcePad*192u+(point.parameter&255u);
            if(point.type==ClipPointType::layersBaseline && clipPointTake(point)==removedTake && index<LayerPatch::size){
                layersLive.set(index,point.value);clip->layers.set(index,point.value);layersOverrides.reset(index);}}
        releaseClipVoices();
        std::size_t noteWrite = 0u;
        for (std::size_t index = 0u; index < clip->clipNoteCount; ++index) {
            if (clip->clipNotes[index].take == removedTake) continue;
            if (noteWrite != index) {
                clip->clipNotes[noteWrite] = clip->clipNotes[index];
            }
            ++noteWrite;
        }
        std::array<std::array<bool,25u>,5u> removedPathValues {};
        std::array<std::array<float,25u>,5u> priorPathValues;
        for(auto& values:priorPathValues)values.fill(std::numeric_limits<float>::quiet_NaN());
        std::size_t pointWrite = 0u;
        for (std::size_t index = 0u; index < clip->clipPointCount; ++index) {
            const auto& point=clip->clipPoints[index];
            if (clipPointTake(point) == removedTake) {
                if(point.type==ClipPointType::stackPath && point.sourcePad<5u) {
                    const auto parameter=point.parameter&255u;
                    if(parameter<25u)removedPathValues[point.sourcePad][parameter]=true;
                    else if(parameter<50u)priorPathValues[point.sourcePad][parameter-25u]=point.value;
                }
                continue;
            }
            if (pointWrite != index) {
                clip->clipPoints[pointWrite] = clip->clipPoints[index];
            }
            ++pointWrite;
        }
        clip->clipNoteCount = static_cast<std::uint16_t>(noteWrite);
        clip->clipPointCount = static_cast<std::uint16_t>(pointWrite);
        --clip->takeCount;
        clip->noteCapacityReached = false;
        clip->pointCapacityReached = false;
        rebuildClipPointIndex(*clip);
        invalidateSequenceRecipePlayback();
        undoStackPathPoints(*clip,removedPathValues,priorPathValues);
        markPersistentStateDirty();
    }

    void captureActiveClip(bool forceOccupied)
    {
        if(composerOwned.load(std::memory_order_acquire))return;
        if (activeClip < 0 || activeClip >= static_cast<int>(clipSlots.size())) {
            return;
        }
        ClipSlot& clip = clipSlots[static_cast<std::size_t>(activeClip)];
        ensurePulsarSeeds(clip, activeClip);
        captureSplitClip(clip);
        clip.layers=layersLive;
        clip.occupied = forceOccupied || activeClipOccupied
            || workingClipHasContent();
        activeClipOccupied = clip.occupied;
        clipBankInitialized = true;
    }

    void activateStoredClip(int index, bool queueSources = true)
    {
        cancelSequenceGenerate();
        markPersistentStateDirty();
        if (index < 0 || index >= static_cast<int>(clipSlots.size())) return;
        ClipSlot& target = clipSlots[static_cast<std::size_t>(index)];
        if(activeClip!=index){if(composerUndoPerformance){undoAvailable=false;}composerUndoPerformance=false;composerHistoryClip=-1;composerHistoryUndone=false;}
        const bool freshSequence=activeClip!=index;
        if(freshSequence){sequenceOverrides={};sequenceRecipeOverrides={};releaseClipVoices();}
        activeClip = index;
        ensurePulsarSeeds(target, index);
        activateBankSources(index);
        stochasticPartMeters = {};
        activeClipOccupied = target.occupied;
        for (std::size_t parameter = 0u;
             parameter < kLockParameterCount; ++parameter) {
            applyLockedValue(controls, outputGain, parameter,
                             target.baseValues[parameter]);
        }
        const bool previousSplit=splitEnabled,previousShared=sharedDual,previousQuad=quadMode;
        splitMixerOverrides.fill(false);
        restoreSplitClip(target);
        resetControlLfos(freshSequence);
        if(freshSequence)resetSequenceClock();else invalidateSequenceRecipePlayback();
        layersLive=layersRecorded=target.layers;layersOverrides.reset();tableOverrides.reset();scannedOverrides.reset();fmOverrides.reset();noiseOverrides.reset();resonOverrides.reset();resonDensityOverrides.reset();lowformOverrides.reset();boreOverrides.reset();partialsOverrides.reset();sourceMotionOverrides.reset();clearLayersTouches();if(layersLive.active)layersRack.prime(layersLive);
        if((previousSplit!=splitEnabled||previousShared!=sharedDual||previousQuad!=quadMode) && voices[0].engine.prepared())refreshPlaybackVoices();
        clipControls = controls;
        clipOutputGain = outputGain;
        clipPositionMs = 0.0;
        clipAbsolutePositionMs = 0.0;
        pulsarClipCycle = 0;
        clipNeedsStart = clipPlaying;
        if (queueSources) queueClipSources(index);
        if (queueSources) requestBankSourcesIfNeeded();
        queuedClip = -1;
    }

    void beginPreviewTransitionTail()
    {
        previewTransitionTail = lastPreviewSample;
        directPreviewTransitionTail = lastDirectPreviewSample;
        previewTransitionRemaining = sourceTransitionFrames;
    }

    void applyPreviewTransitionTail(std::size_t frames)
    {
        for (std::size_t frame = 0u; frame < frames && previewTransitionRemaining != 0u; ++frame) {
            const float phase = static_cast<float>(previewTransitionRemaining)
                / static_cast<float>(sourceTransitionFrames);
            const float gain = phase * phase * (3.0f - 2.0f * phase);
            for (std::size_t channel = 0u; channel < 2u; ++channel) {
                const float sample = previewTransitionTail[channel] * gain;
                voiceMix[channel][frame] += sample;
                const float direct = directPreviewTransitionTail[channel] * gain;
                directPreview[channel][frame] += direct;
                if (frame + 1u == frames) {
                    lastPreviewSample[channel] += sample;
                    lastDirectPreviewSample[channel] += direct;
                }
            }
            --previewTransitionRemaining;
        }
    }

    void beginSourceTransitionTail()
    {
        const float peak = std::max(std::abs(lastVoiceMixSample[0u]),
                                    std::abs(lastVoiceMixSample[1u]));
        if (peak <= 1.0e-6f) return;
        sourceTransitionTail = lastVoiceMixSample;
        sourceTransitionRemaining = sourceTransitionFrames;
    }

    void applySourceTransitionTail(std::size_t frames)
    {
        for (std::size_t frame = 0u;
             frame < frames && sourceTransitionRemaining != 0u;
             ++frame) {
            const float gain = static_cast<float>(sourceTransitionRemaining)
                / static_cast<float>(sourceTransitionFrames);
            const float shaped = gain * gain * (3.0f - 2.0f * gain);
            voiceMix[0u][frame] += sourceTransitionTail[0u] * shaped;
            voiceMix[1u][frame] += sourceTransitionTail[1u] * shaped;
            --sourceTransitionRemaining;
        }
    }

    bool activatePreparedClip(const ChainFadeSettings* fade=nullptr)
    {
        if (pendingCaptureSaveMask != 0u || bankJob.load(std::memory_order_acquire)!=0) return false;
        if (clipPrepareState.load(std::memory_order_acquire)
                != static_cast<int>(ClipPrepareState::ready)
            || preparedClip.load(std::memory_order_relaxed) < 0
            || preparedClip.load(std::memory_order_relaxed)
                >= static_cast<int>(clipSlots.size())
            || audioRecording()) return false;
        if(!composerOwned.load(std::memory_order_acquire)&&sequenceMode()&&preparedClip.load(std::memory_order_relaxed)==activeClip){preparedClip.store(-1,std::memory_order_relaxed);clipPrepareState.store(static_cast<int>(ClipPrepareState::idle),std::memory_order_release);queuedClip=-1;return true;}
        if(patternBusy())return false;
        if(wantsPatternFade(fade) && (previewActive||previewTransitionRemaining)) {stopPreviewWithFade();return false;}
        if(wantsPatternFade(fade)&&(!fadeLookahead.ready() || (renderProfileActive&&renderAudioStarted))) {
            // Do not add another source render to a callback that has already
            // produced audio. Retry this boundary before the next callback's
            // first DSP block, with the original source still running.
            patternDeferredClip=preparedClip.load(std::memory_order_relaxed);
            patternDeferredSource=activeClip;
            return false;
        }
        const bool fading=beginPatternFade(preparedClip.load(std::memory_order_relaxed),fade);
        if(fading) {
            primePatternWarmup();
#ifdef S3G_THRU_FADE_TESTING
            if(patternHandoffTestReady)patternHandoffTestReady(*this);
#endif
        }
        if(!fading)beginSourceTransitionTail();
        closeSliceEditor();
        allNotesOff();
        if(fading) {
            // The outgoing context owns every old envelope. Silent envelopes
            // in this bank would otherwise attenuate the destination's bus.
            for(auto& voice:voices) {
                releaseBankVoice(voice);
                voice.active=false;voice.held=false;voice.clipOwned=false;voice.stealPending=false;
                voice.envelope=0;voice.envelopeStage=AmpEnvelopeStage::idle;
                voice.note=-1;voice.sourcePad=-1;voice.clipNoteIndex=-1;
            }
            polyphonyGain=1;splitPolyGain.fill(1);
        }
        for (auto& revision : wavesetSourceRevisions) ++revision;
        storage.swap(preparedClipStorage);
        if (!engine.rebindStorage(storage.get() + planeCapacityFrames * 0u,
                                  storage.get() + planeCapacityFrames * 1u,
                                  storage.get() + planeCapacityFrames * 2u,
                                  storage.get() + planeCapacityFrames * 3u,
                                  planeCapacityFrames)) {
            storage.swap(preparedClipStorage);
            clipPrepareState.store(
                static_cast<int>(ClipPrepareState::error),
                std::memory_order_release);
            setError("Prepared clip bank could not be activated");
            return false;
        }
        for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
            if (preparedLaneFrames[lane] != 0u) {
                engine.adoptLane(lane, preparedLaneFrames[lane],
                                 preparedLaneRates[lane]);
                activeRegions[lane] = preparedRegions[lane];
                fileSliceMaps[lane] = preparedFileSlices[lane];
                engine.setLaneRegions(lane,
                    activeRegions[lane].boundaries.data(),
                    std::max<std::size_t>(1u, activeRegions[lane].count));
                ++laneRegionRevisions[lane];
            } else {
                fileSliceMaps[lane] = {};
                activeRegions[lane] = {};
            }
            waveMinimum[lane] = preparedWaveMinimum[lane];
            waveMaximum[lane] = preparedWaveMaximum[lane];
            currentLaneSourceKinds[lane] = preparedLaneKinds[lane];
            std::snprintf(currentLaneSourcePaths[lane].data(),
                          currentLaneSourcePaths[lane].size(), "%s",
                          preparedLanePaths[lane].data());
            std::snprintf(laneSourceLabels[lane].data(),
                          laneSourceLabels[lane].size(), "%s",
                          preparedLaneLabels[lane][0] != '\0'
                              ? preparedLaneLabels[lane].data()
                              : (preparedLaneFrames[lane] != 0u
                                  ? "SAMPLE" : "EMPTY"));
        }
        // A layout change is rebound by activateStoredClip after restoring
        // the destination's ownership masks. Do not bind all eight voices to
        // the previous layout first and immediately repeat that work.
        const auto& destinationClip=clipSlots[static_cast<std::size_t>(preparedClip.load(std::memory_order_relaxed))];
        const bool rebindOnRecall=splitEnabled!=destinationClip.splitEnabled
            || sharedDual!=destinationClip.sharedDual || quadMode!=destinationClip.quadMode;
        std::size_t reboundVoice=0;
        if(!rebindOnRecall)for (auto& voice : voices) {
            voice.part=partForVoiceSlot(reboundVoice);
            ++reboundVoice;
            voice.engine.rebindStorage(
                storage.get() + planeCapacityFrames * 0u,
                storage.get() + planeCapacityFrames * 1u,
                storage.get() + planeCapacityFrames * 2u,
                storage.get() + planeCapacityFrames * 3u,
                planeCapacityFrames);
            for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
                if (preparedLaneFrames[lane] != 0u && voiceOwnsLane(voice, lane)) {
                    voice.engine.adoptLane(lane, preparedLaneFrames[lane],
                                           preparedLaneRates[lane]);
                    voice.engine.setLaneRegions(lane,
                        preparedRegions[lane].boundaries.data(),
                        std::max<std::size_t>(1u, preparedRegions[lane].count));
                    voice.regionRevisions[lane] = laneRegionRevisions[lane];
                }
            }
            voice.engine.stopPlayback();
        }
        pendingClearMask = 0u;
        waveDirtyMask = 0u;
        waveTextDirty = true;
        const int target = preparedClip.load(std::memory_order_relaxed);
        preparedClip.store(-1, std::memory_order_relaxed);
        clipPrepareState.store(static_cast<int>(ClipPrepareState::idle),
                                  std::memory_order_release);
        activateStoredClip(target, false);++clipLaunchSerial;
        if (materialMode) for (std::size_t lane=0;lane<kLaneCount;++lane)
            if (engine.laneLoaded(lane)) materialMaps[lane] = {preparedMaterial[lane],
                wavesetSourceRevisions[lane], activeClip, projectSerial, true, false,
                materialPrograms[lane].layout, nextMaterialMapToken()};
        for(std::size_t lane=0;lane<kLaneCount;++lane)
            if(preparedWavesetBanks[lane])preparedWavesetBanks[lane]->revision=wavesetSourceRevisions[lane];
        wavesetWorker.exchangePreparedBanks(preparedWavesetBanks);
        for(std::size_t lane=0;lane<kLaneCount;++lane)if(preparedSpectralBanks[lane])preparedSpectralBanks[lane]->revision=wavesetSourceRevisions[lane];
        spectralWorker.exchangePreparedBanks(preparedSpectralBanks);
        for(std::size_t lane=0;lane<kLaneCount;++lane){const auto* bank=spectralWorker.bank(lane);engine.setPreparedSpectralBank(lane,bank);for(auto& voice:voices)voice.engine.setPreparedSpectralBank(lane,bank);}

        for(std::size_t lane=0;lane<kLaneCount;++lane) {
            const auto* bank=wavesetWorker.bank(lane);engine.setPreparedWavesetBank(lane,bank);
            for(auto& voice:voices)voice.engine.setPreparedWavesetBank(lane,bank);
        }
        return true;
    }

    void copyCurrentSourcesToClip(ClipSlot& target)
    {
        for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
            if(const auto* source=activeClipSlot();source&&source!=&target)target.sliceLanes[lane]=source->sliceLanes[lane];
            target.laneSourceKinds[lane] = currentLaneSourceKinds[lane];
            std::snprintf(target.laneSourcePaths[lane].data(),
                          target.laneSourcePaths[lane].size(), "%s",
                          currentLaneSourcePaths[lane].data());
            std::snprintf(target.laneSourceLabels[lane].data(),
                          target.laneSourceLabels[lane].size(), "%s",
                          laneSourceLabels[lane].data());
        }
    }

    void loadClip(int index)
    {
        if(!patternRenderOnly && wantsPatternFade() && index!=activeClip && index>=0 && index<static_cast<int>(clipSlots.size())) {
            captureActiveClip(false);queuedClip=index;requestClipPreparation(index);return;
        }
        if (index < 0 || index >= static_cast<int>(clipSlots.size())) return;
        captureActiveClip(false);
        ClipSlot& target = clipSlots[static_cast<std::size_t>(index)];
        if (!target.occupied) {
            target = ClipSlot {};
            for (std::size_t parameter = 0u;
                 parameter < kLockParameterCount; ++parameter) {
                target.baseValues[parameter] = lockedValue(
                    controls, outputGain, parameter);
            }
            ensurePulsarSeeds(target, index);
            captureSplitClip(target);initializeSequenceClip(target);
            copyCurrentSourcesToClip(target);
            target.occupied = true;
        }
        activateStoredClip(index);
        markPersistentStateDirty();
    }

    void initializeClipIfNeeded(int index)
    {
        if (index < 0 || index >= static_cast<int>(clipSlots.size())) return;
        ClipSlot& target = clipSlots[static_cast<std::size_t>(index)];
        if (target.occupied) return;
        target = ClipSlot {};
        for (std::size_t parameter = 0u;
             parameter < kLockParameterCount; ++parameter) {
            target.baseValues[parameter] = lockedValue(
                controls, outputGain, parameter);
        }
        ensurePulsarSeeds(target, index);
        captureSplitClip(target);initializeSequenceClip(target);
        copyCurrentSourcesToClip(target);
        target.occupied = true;
        markPersistentStateDirty();
    }

    void selectClip(int index)
    {
        if(namingBusy()){setError("Finish file naming first");return;}
        if(liveCaptureJob.load(std::memory_order_acquire)){setError("Finish Live Memory save before changing clips");return;}
        if (index < 0 || index >= static_cast<int>(clipSlots.size())) return;
        if(bankJob.load(std::memory_order_acquire)){setError("Finish Bank capture/save before changing clips");return;}
        if (clipRecording) {
            setError("Stop performance recording before changing clips");
            return;
        }
        if(chainLaunchBank>=0)cancelChainLaunch();
        if(chainEnabled)setChainEnabled(false);
        if (index == activeClip) {queuedClip=-1;return;}
        if (pendingCaptureSaveMask != 0u && !serviceMaintenance()) {
            queuedClip = index;
            return;
        }
        captureActiveClip(false);
        queuedClip = index;
        requestClipPreparation(index);
    }

    bool clipPreparationBusy(int index) const
    {
        const auto state = static_cast<ClipPrepareState>(
            clipPrepareState.load(std::memory_order_acquire));
        return index == clipPrepareRequest.load(std::memory_order_relaxed)
            && (state == ClipPrepareState::requested
                || state == ClipPrepareState::loading);
    }

    void copyActiveClip(int destination)
    {
        if (destination < 0
            || destination >= static_cast<int>(clipSlots.size())) return;
        if (clipPreparationInFlight()) {
            setError("Queued clip is still preparing");
            return;
        }
        captureActiveClip(true);
        pushClipUndo(destination);
        clipSlots[static_cast<std::size_t>(destination)] =
            clipSlots[static_cast<std::size_t>(activeClip)];
        clipSlots[static_cast<std::size_t>(destination)].occupied = true;
        markPersistentStateDirty();
    }

    void resetClip(int index)
    {
        if (index < 0 || index >= static_cast<int>(clipSlots.size())) return;
        if (clipRecording || audioRecording()) {
            setError("Stop recording before clearing a clip");
            return;
        }
        if (clipPreparationInFlight()) {
            setError("Queued clip is still preparing");
            return;
        }
        if(bankJob.load(std::memory_order_acquire)){
            setError("Finish Bank capture/save before clearing a clip");return;
        }
        clearError();
        if(index==activeClip)cancelSequenceGenerate();
        pushClipUndo(index);
        clipSlots[static_cast<std::size_t>(index)] = ClipSlot {};
        if (queuedClip == index) queuedClip = -1;
        if (activeClip == index) {
            // Reset both authored and sounding Sequence state. Otherwise the
            // next capture/save copies the old live trigs back into this slot.
            if(sequenceMode()){
                stopSequenceAudition();clearSequenceTrigs(sequenceLive);
                sequenceOverrides={};sequenceRecipeOverrides={};sequencePads=0;sequencePadConsumed.fill(true);
                sequenceEditStep=-1;sequenceStep=sequenceChild=0;
                sequenceSteps.fill(0);sequenceChildren.fill(0);
                sequenceUndoLane=sequenceUndoStep=-1;
                resetSequenceClock();
                captureSplitClip(clipSlots[static_cast<std::size_t>(index)]);
                ++sequenceRevision;
            }
            activeClipOccupied = false;
            clipLaunchPending=false;
            clipPlaying = false;
            clipPositionMs = 0.0;
            clipAbsolutePositionMs = 0.0;
            pulsarClipCycle = 0;
            clipNeedsStart = false;
            releaseClipVoices();
            queueClipSources(index);
        }
        markPersistentStateDirty();
    }

    std::uint64_t occupiedClipMask() const
    {
        std::uint64_t mask = 0u;
        for (std::size_t index = 0u; index < clipSlots.size(); ++index) {
            if (clipSlots[index].occupied) mask |= std::uint64_t { 1u } << index;
        }
        return mask;
    }

    void setChainEntry(int slot, int clip, int repeats,const char* undoKey="entry")
    {
        if (slot < 0 || slot >= static_cast<int>(clipChain().size())) return;
        auto& entry = clipChain()[static_cast<std::size_t>(slot)];
        if(entry.enabled && entry.clip==clampValue(clip,0,static_cast<int>(kClipSlotCount)-1)
            && entry.repeats==clampValue(repeats,0,16))return;
        pushChainUndo(undoKey,slot);
        entry.clip = static_cast<std::uint8_t>(clampValue(
            clip, 0, static_cast<int>(kClipSlotCount) - 1));
        entry.repeats = static_cast<std::uint8_t>(clampValue(repeats, 0, 16));
        entry.enabled = true;
        invalidateChainPrefetch();markPersistentStateDirty();
    }

    void clearChainEntry(int slot)
    {
        if (slot < 0 || slot >= static_cast<int>(clipChain().size())) return;
        pushChainUndo("clear",slot,true);
        clipChain()[static_cast<std::size_t>(slot)] = ClipChainEntry {};
        if (chainBankIndex==chainPlayBank && chainPosition == slot) chainRepeat = 0;
        invalidateChainPrefetch();markPersistentStateDirty();
    }

    void insertChainEntry(int slot, int clip)
    {
        if (slot < 0 || slot >= static_cast<int>(clipChain().size())) return;
        pushChainUndo("insert",slot,true);
        for (std::size_t index = clipChain().size() - 1u;
             index > static_cast<std::size_t>(slot); --index) {
            clipChain()[index] = clipChain()[index - 1u];
        }
        if(chainBankIndex==chainPlayBank && chainPosition>=slot && chainPosition<63)++chainPosition;
        clipChain()[static_cast<std::size_t>(slot)]=ClipChainEntry{};
        auto& added=clipChain()[static_cast<std::size_t>(slot)];added.enabled=true;added.clip=static_cast<std::uint8_t>(clampValue(clip,0,static_cast<int>(kClipSlotCount)-1));
        invalidateChainPrefetch();markPersistentStateDirty();
        chainEditSlot = slot;
    }

    void deleteChainEntry(int slot)
    {
        if (slot < 0 || slot >= static_cast<int>(clipChain().size())) return;
        pushChainUndo("delete",slot,true);
        for (std::size_t index = static_cast<std::size_t>(slot);
             index + 1u < clipChain().size(); ++index) {
            clipChain()[index] = clipChain()[index + 1u];
        }
        clipChain().back() = ClipChainEntry {};
        if (chainBankIndex==chainPlayBank && chainPosition > slot) --chainPosition;
        else if (chainBankIndex==chainPlayBank && chainPosition == slot) chainRepeat = 0;
        chainEditSlot = std::min(chainEditSlot,
            static_cast<int>(clipChain().size()) - 1);
        invalidateChainPrefetch();markPersistentStateDirty();
    }

    void moveChainEntry(int source, int destination)
    {
        if (source < 0 || destination < 0
            || source >= static_cast<int>(clipChain().size())
            || destination >= static_cast<int>(clipChain().size())
            || source == destination) return;
        pushChainUndo("move",source,true);
        const ClipChainEntry moved = clipChain()[static_cast<std::size_t>(source)];
        if (source < destination) {
            for (int index = source; index < destination; ++index) {
                clipChain()[static_cast<std::size_t>(index)] =
                    clipChain()[static_cast<std::size_t>(index + 1)];
            }
        } else {
            for (int index = source; index > destination; --index) {
                clipChain()[static_cast<std::size_t>(index)] =
                    clipChain()[static_cast<std::size_t>(index - 1)];
            }
        }
        clipChain()[static_cast<std::size_t>(destination)] = moved;
        if(chainBankIndex==chainPlayBank && chainPosition==source)chainPosition=destination;
        else if(chainBankIndex==chainPlayBank && source<destination && chainPosition>source && chainPosition<=destination)--chainPosition;
        else if(chainBankIndex==chainPlayBank && source>destination && chainPosition>=destination && chainPosition<source)++chainPosition;
        chainEditSlot = destination;
        invalidateChainPrefetch();markPersistentStateDirty();
    }

    int formatClipChain(char* buffer, int bufferLength) const
    {
        if (!buffer || bufferLength < 1) return -1;
        int position = 0;
        for (std::size_t slot = 0u; slot < clipChain().size(); ++slot) {
            const auto& entry = clipChain()[slot];
            const int written = std::snprintf(
                buffer + position, static_cast<std::size_t>(bufferLength - position),
                slot == 0u ? "%u:%u:%u" : ",%u:%u:%u",
                entry.enabled ? 1u : 0u, static_cast<unsigned>(entry.clip),
                static_cast<unsigned>(entry.repeats));
            if (written < 0 || written >= bufferLength - position) return -1;
            position += written;
        }
        return position;
    }

    const PlaybackVoice* displayVoice() const
    {
        const PlaybackVoice* newest = nullptr;
        for (const auto& voice : voices) {
            if (voice.active && voice.held && (!splitEnabled || voice.part==splitFocus)
                && (!newest || voice.age > newest->age)) newest = &voice;
        }
        return newest;
    }

    int heldVoiceCount() const
    {
        int count = 0;
        for (const auto& voice : voices) {
            if (voice.active && voice.held) ++count;
        }
        return count;
    }

    int formatVoicePositions(char* buffer, int bufferLength, bool lanePosition) const
    {
        if (!buffer || bufferLength < 1) return -1;
        int position = 0;
        for (std::size_t index = 0u; index < voices.size(); ++index) {
            const auto& voice = voices[index];
            int value = -1;
            if (voice.active && (voice.held || splitEnabled)) {
                const float normalized = voice.bankAsset>=0
                    ? (lanePosition?0.0f:bankVoicePosition(voice))
                    : lanePosition?voice.engine.normalizedLanePosition():voice.engine.normalizedPosition();
                value = static_cast<int>(std::lrintf(normalized * 1000.0f));
            }
            const int written = std::snprintf(
                buffer + position, static_cast<std::size_t>(bufferLength - position),
                index == 0u ? "%d" : ",%d", value);
            if (written < 0 || written >= bufferLength - position) return -1;
            position += written;
        }
        return position;
    }

    int formatCutupsState(char* buffer, int bufferLength) const
    {
        if (!buffer || bufferLength < 1) return -1;
        int position = 0;
        for (std::size_t index = 0u; index < voices.size(); ++index) {
            const auto& voice = voices[index];
            if (!voice.active || voice.envelope <= 0.00001f) continue;
            const auto state = voice.engine.cutupsDisplayState();
            if (state.lane < 0 && state.outgoingLane < 0) continue;
            const int written = std::snprintf(buffer + position,
                static_cast<std::size_t>(bufferLength - position),
                "%s%zu,%d,%d,%d,%d,%d,%d", position ? ";" : "", index,
                state.lane, static_cast<int>(std::lrintf(state.position * 1000.0f)),
                state.outgoingLane,
                static_cast<int>(std::lrintf(state.outgoingPosition * 1000.0f)),
                static_cast<int>(std::lrintf(state.gain * voice.envelope * 1000.0f)),
                static_cast<int>(std::lrintf(state.outgoingGain * voice.envelope * 1000.0f)));
            if (written < 0 || written >= bufferLength - position) return -1;
            position += written;
        }
        buffer[position] = '\0';
        return position;
    }

    float waveformLaneWeight(std::size_t lane, const PlaybackVoice* focused) const
    {
        if(splitEnabled||voiceEngineSettings.enabled||std::any_of(voices.begin(),voices.end(),[](const auto& v){return v.active&&v.assignedAlgorithm>=0;})) {
            float sum=0;
            for(const auto& voice:voices)if(voice.active) {
                sum+=voice.engine.laneWeight(lane)*voice.envelope;
            }
            return clampValue(sum,0.0f,1.0f);
        }
        if (controls.algorithm != Engine::PlaybackAlgorithm::cutups)
            return focused ? focused->engine.laneWeight(lane) : 0.0f;
        float gain = 0.0f;
        for (const auto& voice : voices) {
            if (!voice.active) continue;
            const auto state = voice.engine.cutupsDisplayState();
            if (state.lane == static_cast<int>(lane)) gain += state.gain * voice.envelope;
            if (state.outgoingLane == static_cast<int>(lane))
                gain += state.outgoingGain * voice.envelope;
        }
        return clampValue(gain, 0.0f, 1.0f);
    }

    int formatWavesetState(char* buffer, int bufferLength) const
    {
        if (!buffer || bufferLength < 1) return -1;
        const PlaybackVoice* focused = displayVoice();
        int position = 0;
        bool first = true;
        for (std::size_t index = 0u; index < voices.size(); ++index) {
            const auto& voice = voices[index];
            if (!voice.active || (!voice.held && !splitEnabled)) continue;
            const Engine::WavesetDisplayState state
                = voice.engine.wavesetDisplayState();
            if (!state.active) continue;
            const auto encodedPosition = [](float value) {
                return value < 0.0f ? -1 : static_cast<int>(std::lrintf(
                    clampValue(value, 0.0f, 1.0f) * 1000.0f));
            };
            const unsigned flags = (state.orderPending ? 1u : 0u)
                | (state.overlap ? 2u : 0u)
                | (state.multipleSources ? 4u : 0u)
                | (state.primaryReversed ? 8u : 0u)
                | (&voice == focused ? 16u : 0u);
            const int written = std::snprintf(buffer + position,
                static_cast<std::size_t>(bufferLength - position),
                "%s%zu,%zu,%zu,%zu,%zu,%u,%u,%u,%d,%d,%d,%d,%d,%u",
                first ? "" : ";", index, state.groupSize,
                state.cycleOffset, state.repeatIndex, state.repeats,
                static_cast<unsigned>(state.direction),
                static_cast<unsigned>(state.requestedDirection),
                static_cast<unsigned>(state.process),
                static_cast<int>(std::lrintf(state.oscillatorPhase * 1000.0f)),
                encodedPosition(state.groupPosition),
                encodedPosition(state.secondaryGroupPosition),
                encodedPosition(state.sourcePosition),
                encodedPosition(state.secondarySourcePosition), flags);
            if (written < 0 || written >= bufferLength - position) return -1;
            position += written;
            first = false;
        }
        if (first) buffer[0] = '\0';
        return position;
    }

    int formatVoicePads(char* buffer, int bufferLength) const
    {
        if (!buffer || bufferLength < 1) return -1;
        int position = 0;
        for (std::size_t index = 0u; index < voices.size(); ++index) {
            const auto& voice = voices[index];
            const int pad = voice.active && voice.held ? displayedNotePad(voice.sourcePad,voice.part,voice.clipOwned,voice.note) : -1;
            const int written = std::snprintf(
                buffer + position, static_cast<std::size_t>(bufferLength - position),
                index == 0u ? "%d" : ",%d", pad);
            if (written < 0 || written >= bufferLength - position) return -1;
            position += written;
        }
        return position;
    }

    int formatVoiceNotes(char* buffer, int bufferLength) const
    {
        if (!buffer || bufferLength < 1) return -1;
        int position = 0;
        for (std::size_t index = 0u; index < voices.size(); ++index) {
            const auto& voice = voices[index];
            const int note = voice.active && voice.held ? voice.note : -1;
            const int written = std::snprintf(
                buffer + position,
                static_cast<std::size_t>(bufferLength - position),
                index == 0u ? "%d" : ",%d", note);
            if (written < 0 || written >= bufferLength - position) return -1;
            position += written;
        }
        return position;
    }

    int formatRollPads(char* buffer, int bufferLength) const
    {
        if (!buffer || bufferLength < 1) return -1;
        int position = 0;
        for (std::size_t index = 0u; index < rolls.size(); ++index) {
            const auto& roll = rolls[index];
            const int pad = roll.active && roll.held ? displayedNotePad(roll.sourcePad,roll.part,roll.clipOwned,roll.note) : -1;
            const int written = std::snprintf(
                buffer + position,
                static_cast<std::size_t>(bufferLength - position),
                index == 0u ? "%d" : ",%d", pad);
            if (written < 0 || written >= bufferLength - position) return -1;
            position += written;
        }
        return position;
    }

    int formatRollNotes(char* buffer, int bufferLength) const
    {
        if (!buffer || bufferLength < 1) return -1;
        int position = 0;
        for (std::size_t index = 0u; index < rolls.size(); ++index) {
            const auto& roll = rolls[index];
            const int note = roll.active && roll.held ? roll.note : -1;
            const int written = std::snprintf(
                buffer + position,
                static_cast<std::size_t>(bufferLength - position),
                index == 0u ? "%d" : ",%d", note);
            if (written < 0 || written >= bufferLength - position) return -1;
            position += written;
        }
        return position;
    }

    int formatRollState(char* buffer, int bufferLength) const
    {
        if (!buffer || bufferLength < 1) return -1;
        int active = 0;
        int capturedSources = 0;
        std::size_t frames = 0u;
        std::uint32_t newestAge = 0u;
        for (const auto& roll : rolls) {
            if (!roll.active || !roll.held) continue;
            ++active;
            if (roll.age >= newestAge) {
                newestAge = roll.age;
                capturedSources = roll.capturedSourceCount;
                frames = roll.frameCount;
            }
        }
        return std::snprintf(buffer, static_cast<std::size_t>(bufferLength),
            "%d,%d,%zu", active, capturedSources, frames);
    }

    int formatRegionState(char* buffer, int bufferLength) const
    {
        if (!buffer || bufferLength < 1 || selectedLane >= kLaneCount) return -1;
        RegionMap map = activeRegions[selectedLane];
        if(controls.algorithm==Engine::PlaybackAlgorithm::slices) {
            int kind=0;const auto slices=sliceMapForLane(selectedLane,controls,kind);
            map.count=slices.count;map.boundaries=slices.points;
            if(kind==0&&map.count) {
                const auto window=sliceSourceWindow(controls);
                for(std::size_t i=0;i<=map.count;++i)map.boundaries[i]=window[0]+map.boundaries[i]*(window[1]-window[0]);
            }
        }
        int position = std::snprintf(buffer, static_cast<std::size_t>(bufferLength),
                                     "%zu", map.count);
        if (position < 0 || position >= bufferLength) return -1;
        for (std::size_t index = 0u; index <= map.count; ++index) {
            const int written = std::snprintf(
                buffer + position, static_cast<std::size_t>(bufferLength - position),
                ",%d", static_cast<int>(std::lround(
                    clampValue(map.boundaries[index], 0.0f, 1.0f) * 1000.0f)));
            if (written < 0 || written >= bufferLength - position) return -1;
            position += written;
        }
        return position;
    }

    int formatCueState(char* buffer, int bufferLength) const
    {
        if (!buffer || bufferLength < 1 || activeClip < 0
            || activeClip >= static_cast<int>(clipSlots.size())) return -1;
        const auto& cues = clipSlots[static_cast<std::size_t>(activeClip)].cues;
        int position = 0;
        for (std::size_t index = 0u; index < cues.size(); ++index) {
            const int value = cues[index] < 0.0f ? -1
                : static_cast<int>(std::lround(cues[index] * 1000.0f));
            const int written = std::snprintf(
                buffer + position, static_cast<std::size_t>(bufferLength - position),
                index == 0u ? "%d" : ",%d", value);
            if (written < 0 || written >= bufferLength - position) return -1;
            position += written;
        }
        return position;
    }

    void applyMidiCc(int cc, int value)
    {
        value = clampValue(value, 0, 127);
        const int newEngine=static_cast<int>(controls.algorithm)-9;
        const bool newPageCc=newEngine>=0&&newEngine<4&&((cc>=40&&cc<=45)||cc==28||cc==29);
        constexpr int offsets[]{0,6,11,20},counts[]{6,5,8,8};const int knob=cc>=40?cc-40:cc-22;
        int newParameter=-1;
        if(newPageCc){if(newEngine==1&&knob==5)newParameter=int(LockParameter::morphMode);else if(knob<counts[newEngine])newParameter=kVersion19LockParameterCount+offsets[newEngine]+knob;}
        int lockParameter = cc >= 20 && cc <= 45
            ? cc - 20 : (cc >= 69 && cc <= 110 ? cc - 43 : -1);
        if(newPageCc)lockParameter=newParameter;
        if (cc >= 59 && cc <= 64) lockParameter = 68 + cc - 59;
        if (cc == 118) lockParameter = 74;
        else if (cc == 119) lockParameter = 75;
        else if (cc == 121) lockParameter = 76;
        else if (cc == 122) lockParameter = 77;
        else if (cc == 124) lockParameter = 78;
        else if (cc == 125) lockParameter = 79;
        else if (cc == 126) lockParameter = 80;
        if(cc==11)lockParameter=static_cast<int>(LockParameter::splitCurve);
        if(cc>=12 && cc<=18)lockParameter=static_cast<int>(LockParameter::splitBlend)+cc-12;
        if(isQuad()&&(cc==13||cc==15||cc==17))lockParameter=static_cast<int>(cc==13?partLevelParameter(midiPart):cc==15?partDelayParameter(midiPart):partReverbParameter(midiPart));
        if (cc == 19) lockParameter = static_cast<int>(LockParameter::cutLaneAdvance);
        replaceSequenceLockAutomation(lockParameter,value>=64);
        if(newPageCc){
            constexpr float minimum[]{0.0f,0.0f,50.0f,-24.0f,-100.0f,0.0f,0.0f,0.0f,-100.0f,0.0f,-24.0f,0.0f,0.25f,20.0f,0.0f,0.0f,2.0f,0.0f,1.0f,0.0f,-24.f,-24.f,5.f,0.f,0.f,-100.f,0.f,0.f};
            constexpr float maximum[]{4.0f,2000.0f,20000.0f,24.0f,100.0f,100.0f,100.0f,100.0f,100.0f,2000.0f,24.0f,3.0f,24.0f,2000.0f,100.0f,24.0f,8.0f,100.0f,9999.0f,1.0f,24.f,24.f,200.f,100.f,1.f,100.f,100.f,100.f};
            if(newEngine==1&&knob==5){newParameter=static_cast<int>(LockParameter::morphMode);applyLockedValue(controls,outputGain,newParameter,value>=64?1.0f:0.0f);}
            else if(knob<counts[newEngine]){const int index=offsets[newEngine]+knob;newParameter=kVersion19LockParameterCount+index;if(newParameter==static_cast<int>(LockParameter::formantFreeze))setFormantFreeze(value>=64);else applyLockedValue(controls,outputGain,newParameter,midiRange(value,minimum[index],maximum[index]));}
        }else
        switch (cc) {
            case 20: controls.locus = midiRange(value, 0.0f, 1.0f); break;
            case 21: controls.field = midiRange(value, 0.02f, 1.0f); break;
            case 22: controls.speed = midiRange(value, 0.05f, 4.0f); break;
            case 11: controls.splitCurve=value>=64?1:0; break;
            case 12: controls.splitBlend=midiUnit(value); break;
            case 13: if(isQuad())applyLockedValue(controls,outputGain,partLevelParameter(midiPart),midiRange(value,0,2));else controls.splitLevelA=midiRange(value,0,2); break;
            case 14: controls.splitLevelB=midiRange(value,0,2); break;
            case 15: if(isQuad())applyLockedValue(controls,outputGain,partDelayParameter(midiPart),midiUnit(value));else controls.splitDelayA=midiUnit(value); break;
            case 16: controls.splitDelayB=midiUnit(value); break;
            case 17: if(isQuad())applyLockedValue(controls,outputGain,partReverbParameter(midiPart),midiUnit(value));else controls.splitReverbA=midiUnit(value); break;
            case 18: controls.splitReverbB=midiUnit(value); break;
            case 19: controls.cutLaneAdvance = static_cast<Engine::CutLaneAdvance>(midiChoice(value, 7)); break;
            case 23: setManualStackStart(midiRange(value,0.0f,splitEnabled&&!sharedDual?1.0f:3.0f)); break;
            case 24: controls.laneCycles = midiRange(value, 0.125f, 16.0f); break;
            case 25: {
                const auto algorithm = static_cast<Engine::PlaybackAlgorithm>(
                    midiChoice(value, static_cast<int>(Engine::kPlaybackAlgorithmCount)));
                if (allowAlgorithmChange(algorithm)) controls.algorithm = algorithm;
                break;
            }
            case 26: controls.join = midiUnit(value); break;
            case 27: outputGain = midiRange(value, 0.0f, 2.0f); break;
            case 28: controls.motion = static_cast<Engine::MotionMode>(
                midiChoice(value, static_cast<int>(Engine::kMotionModeCount))); break;
            case 29: controls.motionSound = static_cast<Engine::MotionSound>(
                midiChoice(value, static_cast<int>(Engine::kMotionSoundCount))); break;
            case 30: controls.motionSoundRateHz = midiRange(value, 0.25f, 20.0f); break;
            case 31: controls.lanes = static_cast<Engine::LanesMode>(
                midiChoice(value, static_cast<int>(Engine::kLanesModeCount))); break;
            case 32: controls.lanePath = static_cast<Engine::LanePath>(
                midiChoice(value, static_cast<int>(Engine::kLanePathCount))); break;
            case 33: controls.lanesStretch = value >= 64; break;
            case 34: controls.lanesStretchRatio = midiRange(value, 0.25f, 4.0f); break;
            case 35: controls.laneGains[0u] = midiRange(value, 0.0f, 2.0f); break;
            case 36: controls.laneGains[1u] = midiRange(value, 0.0f, 2.0f); break;
            case 37: controls.laneGains[2u] = midiRange(value, 0.0f, 2.0f); break;
            case 38: controls.laneGains[3u] = midiRange(value, 0.0f, 2.0f); break;
            case 39: controls.grains = static_cast<Engine::GrainMode>(
                midiChoice(value, static_cast<int>(Engine::kGrainModeCount))); break;
            case 40: controls.grainSizeMs = midiRange(value, 8.0f, 1000.0f); break;
            case 41: controls.grainDensityHz = midiRange(value, 1.0f, 96.0f); break;
            case 42: controls.grainPitch = midiRange(value, 0.25f, 4.0f); break;
            case 43: controls.grainWindow = static_cast<Engine::GrainWindow>(
                midiChoice(value, static_cast<int>(Engine::kGrainWindowCount))); break;
            case 44: controls.grainStereoSpread = midiUnit(value); break;
            case 45: controls.cutups = static_cast<Engine::CutupsMode>(
                midiChoice(value, static_cast<int>(Engine::kCutupsModeCount))); break;
            case 46: pressureMode = value >= 64 ? 1 : 0; break;
            case 47: rootNote = static_cast<int>(std::lround(midiRange(value, 24.0f, 96.0f))); break;
            case 48:
                if (!audioRecording()) {
                    const auto lane = static_cast<std::size_t>(midiChoice(value, static_cast<int>(kLaneCount)));
                    if (materialMode) selectMaterialLane(lane);
                    else selectedLane = lane;
                }
                break;
            case 49:
                if (!audioRecording() && !partCapturePublishing) recordSource = value >= 64 ? 1 : 0;
                break;
            case 50: recordGain = midiRange(value, 0.0f, 4.0f); break;
            case 51: monitorLevel = midiUnit(value); break;
            case 52:
                if (value >= 64) startRecording();
                else finishRecording();
                break;
            case 53:
                if (value >= 64) clearSelectedLane();
                break;
            case 54: setTimingBpm(midiRange(value, 1.0f, 999.0f)); break;
            case 55: setTimingSwing(midiRange(value, 50.0f, 75.0f) / 100.0f); break;
            case 56: setClipPlaying(value >= 64); break;
            case 57: if (value >= 64) restoreUndo(); break;
            case 58: if (value >= 64) clearChainEntry(chainEditSlot); break;
            case 59: controls.motionRateBasis =
                value >= 64 ? Engine::MotionRateBasis::hertz
                    : Engine::MotionRateBasis::normal; break;
            case 60: controls.motionPathRate = midiRange(value, 0.01f, 80.0f); break;
            case 61: controls.motionStep = midiUnit(value); break;
            case 62: controls.motionSeed = 1.0f
                + static_cast<float>(midiChoice(value, 9999)); break;
            case 63: controls.segmentTrigger = static_cast<Engine::SegmentTrigger>(
                midiChoice(value, static_cast<int>(Engine::kSegmentTriggerCount))); break;
            case 64: controls.segmentOverlap = value >= 64
                ? Engine::SegmentOverlap::layer
                : Engine::SegmentOverlap::cut; break;
            case 65: setChainEnabled(value>=64); break;
            case 66: chainEditSlot = midiChoice(
                value, static_cast<int>(kLegacyChainLength)); break;
            case 67: setChainEntry(chainEditSlot, midiChoice(
                value, static_cast<int>(kClipSlotCount)),
                clipChain()[static_cast<std::size_t>(chainEditSlot)].repeats); break;
            case 68: setChainEntry(chainEditSlot,
                clipChain()[static_cast<std::size_t>(chainEditSlot)].clip,
                1 + midiChoice(value, 16)); break;
            case 69: controls.motionTravel = midiUnit(value); break;
            case 70: controls.motionJitter = midiUnit(value); break;
            case 71: controls.packetDuty = midiRange(value, 0.02f, 0.98f); break;
            case 72: controls.motorRateHz = midiRange(value, 0.05f, 20.0f); break;
            case 73: controls.motorSymmetry = midiRange(value, 0.05f, 0.95f); break;
            case 74: controls.motorShape = static_cast<Engine::MotorShape>(
                midiChoice(value, static_cast<int>(Engine::kMotorShapeCount))); break;
            case 75: controls.laneBlend = static_cast<Engine::LaneBlendMode>(
                midiChoice(value, static_cast<int>(Engine::kLaneBlendModeCount))); break;
            case 76: controls.lanePathShape = static_cast<Engine::LanePathShape>(
                midiChoice(value, static_cast<int>(Engine::kLanePathShapeCount))); break;
            case 77: controls.lanePathOffset = midiUnit(value); break;
            case 78: controls.lanePathSkew = midiRange(value, 0.02f, 0.98f); break;
            case 79: controls.lanePathCurve = midiRange(value, -1.0f, 1.0f); break;
            case 80: controls.laneSlewMs = midiRange(value, 0.0f, 500.0f); break;
            case 81: controls.grainSpray = midiUnit(value); break;
            case 82: controls.grainBias = static_cast<Engine::GrainBias>(
                midiChoice(value, static_cast<int>(Engine::kGrainBiasCount))); break;
            case 83: controls.grainPitchSpray = midiRange(value, 0.0f, 24.0f); break;
            case 84: controls.grainReverseChance = midiUnit(value); break;
            case 85: controls.grainSizeVariation = midiUnit(value); break;
            case 86: controls.grainLevelVariation = midiUnit(value); break;
            case 87: controls.grainTiming = static_cast<Engine::GrainTiming>(
                midiChoice(value, static_cast<int>(Engine::kGrainTimingCount))); break;
            case 88: controls.grainTimingScatter = midiUnit(value); break;
            case 89: controls.grainEnvelopeSkew = midiRange(value, -1.0f, 1.0f); break;
            case 90: controls.grainProcess = static_cast<Engine::GrainProcess>(
                midiChoice(value, static_cast<int>(Engine::kGrainProcessCount))); break;
            case 91: controls.grainProcessAmount = midiUnit(value); break;
            case 92: controls.grainRegionCount = 1.0f + static_cast<float>(
                midiChoice(value, 64)); break;
            case 93: controls.grainAdvance = static_cast<Engine::GrainAdvance>(
                midiChoice(value, static_cast<int>(Engine::kGrainAdvanceCount))); break;
            case 94: controls.cutClock = static_cast<Engine::CutClock>(
                midiChoice(value, static_cast<int>(Engine::kCutClockCount))); break;
            case 95: controls.cutDivision = static_cast<Engine::CutDivision>(
                midiChoice(value, static_cast<int>(Engine::kCutDivisionCount))); break;
            case 96: controls.cutRateHz = midiRange(value, 0.25f, 64.0f); break;
            case 97: controls.cutTimeVariation = midiUnit(value); break;
            case 98: controls.cutGate = midiRange(value, 0.05f, 1.0f); break;
            case 99: controls.cutJoinMs = midiRange(value, 0.0f, 100.0f); break;
            case 100: controls.cutRegionCount = 1.0f + static_cast<float>(
                midiChoice(value, 64)); break;
            case 101: controls.cutRepeats = 1.0f + static_cast<float>(
                midiChoice(value, 16)); break;
            case 102: controls.cutReverseChance = midiUnit(value); break;
            case 103: controls.cutPitchVariation = midiRange(value, 0.0f, 24.0f); break;
            case 104: controls.cutLevelVariation = midiUnit(value); break;
            case 105: controls.cutLaneOrder = static_cast<Engine::CutLaneOrder>(
                midiChoice(value, static_cast<int>(Engine::kCutLaneOrderCount))); break;
            case 106: controls.cutPolyPath = static_cast<Engine::CutPolyPath>(
                midiChoice(value, static_cast<int>(Engine::kCutPolyPathCount))); break;
            case 107: controls.cutRegionMode = static_cast<Engine::RegionMode>(
                midiChoice(value, static_cast<int>(Engine::kRegionModeCount))); break;
            case 108: controls.sampleMode = static_cast<Engine::SampleMode>(
                midiChoice(value, static_cast<int>(Engine::kSampleModeCount))); break;
            case 109: controls.sampleRegionMode = static_cast<Engine::RegionMode>(
                midiChoice(value, static_cast<int>(Engine::kRegionModeCount))); break;
            case 110: controls.sampleRegionCount = 1.0f + static_cast<float>(
                midiChoice(value, 128)); break;
            case 111: padMode = static_cast<PadMode>(midiChoice(value, 4)); break;
            case 112: laneVariation = static_cast<LaneVariation>(
                midiChoice(value, 5)); break;
            case 113: previewLevel = midiUnit(value); break;
            case 114: {
                ClipSlot* clip = activeClipSlot();
                if (clip) clip->clipRate = 0.25f
                    + midiUnit(value) * 3.75f;
                break;
            }
            case 115: setClipRecordMode(value >= 64
                ? ClipRecordMode::overdub : ClipRecordMode::replace); break;
            case 116: if (value >= 64) toggleClipRecording(); break;
            case 117: if (value >= 64) clearActiveClip(); break;
            case 118: controls.segmentLayerLimit = 1.0f
                + static_cast<float>(midiChoice(value, 4)); break;
            case 119: controls.segmentRateHz = midiRange(value, 0.25f, 80.0f); break;
            case 121: controls.segmentRepeats = 1.0f
                + static_cast<float>(midiChoice(value, 16)); break;
            case 122: controls.segmentStep = midiUnit(value); break;
            case 124: controls.segmentPitchScatter = midiRange(value, 0.0f, 12.0f); break;
            case 125: controls.segmentLevelVariation = midiUnit(value); break;
            case 126: controls.segmentIntervalCurve = midiRange(value, -1.0f, 1.0f); break;
            default: break;
        }
        if (cc >= 11 && cc <= 126 && cc != 52) markPersistentStateDirty();
        if (lockParameter >= 0) touchSplitMixerParameter(static_cast<std::size_t>(lockParameter));
        if (clipRecording && lockParameter >= 0
            && lockParameter < static_cast<int>(kLockParameterCount)) {
            captureClipParameter(lockParameter);
        }
    }

    void serviceWavesetAnalysis()
    {
        const std::uint32_t available = engine.loadedLaneMask()
            & ~recordingLaneMask & ~pendingClearMask;
        using Worker = s3g_daisy::ThruWavesetWorker;
        auto state = wavesetWorker.state();
        if (state == Worker::complete) {
            const auto lane = wavesetWorker.lane();
            const bool current = (available & (1u << lane)) != 0u
                && wavesetWorker.revision() == wavesetSourceRevisions[lane];
            (void)wavesetWorker.accept(current);
        }
        // Only block-boundary publication changes pointers. Readers cache
        // their measured group/endpoints; outgoing transitions own no map.
        std::uint32_t readyMask = 0u;
        for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
            const auto* bank = wavesetWorker.bank(lane);
            if ((available & (1u << lane)) == 0u || !bank
                || bank->revision != wavesetSourceRevisions[lane]) bank = nullptr;
            engine.setPreparedWavesetBank(lane, bank);
            if (bank) readyMask |= 1u << lane;
            for (auto& voice : voices) voice.engine.setPreparedWavesetBank(lane, bank);
        }
        wavesetReadyMask.store(readyMask, std::memory_order_release);
        wavesetPendingMask.store(engine.loadedLaneMask() & ~readyMask,
            std::memory_order_release);
        if (state == Worker::complete) {
            wavesetWorker.releaseResult();
            state = Worker::idle;
        }
        if (state == Worker::copying) {
            const auto lane = wavesetWorker.lane();
            if ((available & (1u << lane)) == 0u
                || wavesetWorker.revision() != wavesetSourceRevisions[lane]) {
                wavesetWorker.cancelCopy();
                state = Worker::idle;
            }
        }
        if (state == Worker::idle) {
            for (std::size_t offset = 0u; offset < kLaneCount; ++offset) {
                const auto lane = (wavesetNextLane + offset) % kLaneCount;
                const auto* bank = wavesetWorker.bank(lane);
                if ((available & (1u << lane)) == 0u
                    || (bank && bank->revision == wavesetSourceRevisions[lane])) continue;
                wavesetWorker.begin(lane, wavesetSourceRevisions[lane],
                    engine.laneFrames(lane), engine.laneSampleRate(lane));
                wavesetNextLane = (lane + 1u) % kLaneCount;
                break;
            }
        }
        // 32 KiB maximum stereo copy at 44.1 kHz, independent of polyphony.
        if (wavesetWorker.state() == Worker::copying) {
            const auto lane = wavesetWorker.lane();
            wavesetWorker.copy(engine.laneData(lane, 0u),
                engine.laneData(lane, 1u), 4096u);
        }
    }

    void serviceVoiceLaneSync()
    {
        const std::uint32_t desiredMask = engine.loadedLaneMask()
            & ~pendingClearMask & ~recordingLaneMask;
        for (auto& voice : voices) {
            for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
                const bool desired = (desiredMask & (1u << lane)) != 0u && voiceOwnsLane(voice,lane);
                if (desired == voice.engine.laneLoaded(lane)) continue;
                if (desired) {
                    voice.engine.beginLaneAdoption(
                        lane, engine.laneFrames(lane), engine.laneSampleRate(lane));
                } else {
                    voice.engine.beginLaneRemoval(lane);
                }
                break;
            }
            for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
                if (!voice.engine.laneLoaded(lane)
                    || voice.regionRevisions[lane] == laneRegionRevisions[lane]) {
                    continue;
                }
                const RegionMap& map = activeRegions[lane];
                voice.engine.setLaneRegions(lane, map.boundaries.data(),
                    std::max<std::size_t>(1u, map.count));
                voice.regionRevisions[lane] = laneRegionRevisions[lane];
            }
        }
    }

    void completedRecordingLane(std::size_t lane, bool = true)
    {
        closeSliceEditor();
        if(lane<kLaneCount){fileSliceMaps[lane]={};if(auto* clip=activeClipSlot())clip->sliceLanes[lane]={};}
        recordingLaneMask = 0u;
        if (lane < kLaneCount && engine.laneFrames(lane) != 0u) {
            pendingRegionAnalysisMask |= 1u << lane;
            maintenanceRequested = true;
            pendingClearMask &= ~(1u << lane);
            markWaveformDirty(lane);
            currentLaneSourceKinds[lane] = LaneSourceKind::capture;
            if (activeClip >= 0
                && activeClip < static_cast<int>(clipSlots.size())) {
                ClipSlot& clip = clipSlots[static_cast<std::size_t>(activeClip)];
                std::uint64_t captureId = 0u;
                const char* kind = recordSource>=2 ? "part" : recordSource == 1 ? "resample" : "input";
                if (!allocateCapturePath(
                        activeClip, lane, kind,
                        clip.laneSourcePaths[lane].data(),
                        clip.laneSourcePaths[lane].size(), &captureId)) {
                    std::snprintf(laneSourceLabels[lane].data(),
                                  laneSourceLabels[lane].size(), "UNSAVED TAKE");
                    setError("A unique recording archive path could not be created");
                    return;
                }
                currentLaneSourcePaths[lane] = clip.laneSourcePaths[lane];
                clip.laneSourceKinds[lane] = LaneSourceKind::capture;
                std::snprintf(clip.laneSourceLabels[lane].data(),
                              clip.laneSourceLabels[lane].size(), "TAKE %010llu",
                              static_cast<unsigned long long>(captureId));
                laneSourceLabels[lane] = clip.laneSourceLabels[lane];
                clip.occupied = true;
                pendingCaptureClips[lane] = activeClip;
                pendingCaptureSaveMask |= 1u << lane;
                markPersistentStateDirty();
            }
        }
    }

    void startRecording()
    {
        if (materialFolderLoadPending()) { setError("Wait for the Material folder"); return; }
        cancelSequenceGenerate();
        if(bankJob.load(std::memory_order_acquire)){setError("Finish Bank capture/save first");return;}
        if (audioRecording()) return;
        if(partCapturePublishing) {setError("Wait for capture publication");return;}
        const auto prepareState = static_cast<ClipPrepareState>(
            clipPrepareState.load(std::memory_order_acquire));
        if (prepareState == ClipPrepareState::requested
            || prepareState == ClipPrepareState::loading) {
            setError("Wait for the queued clip to finish preparing");
            return;
        }
        if (pendingCaptureSaveMask != 0u && !serviceMaintenance()) {
            recordStartPending = true;
            pendingRecordLane = selectedLane;
            return;
        }
        clearError();
        closeSliceEditor();
        pendingRegionAnalysisMask &= ~(1u << selectedLane);
        if(recordSource>=2) {beginPartCapture();return;}
        recordingLaneMask = 1u << selectedLane;
        if (!engine.beginLaneRecording(selectedLane, 0u)) {
            recordingLaneMask = 0u;
            setError("Lane recording could not start");
            return;
        }
        pushClipUndo(activeClip);
    }

    void finishRecording()
    {
        recordStartPending = false;
        if(partCaptureRecording) {finishPartCapture();return;}
        if (!audioRecording()) return;
        const bool adopted = engine.endRecording();
        const std::size_t lane = engine.lastRecordedLane();
        completedRecordingLane(lane);
        if ((lane >= kLaneCount || engine.laneFrames(lane) == 0u) && !adopted) {
            setError("Recording was too short or empty");
        }
    }

    void clearSelectedLane()
    {
        if (materialFolderLoadPending()) { setError("Wait for the Material folder"); return; }
        if (pendingCaptureSaveMask != 0u && !serviceMaintenance()) {
            setError("Wait for the recording archive before clearing");
            return;
        }
        if (!engine.laneLoaded(selectedLane)) return;
        if (clipPreparationInFlight()) {
            setError("Wait for the queued clip to finish preparing");
            return;
        }
        pushClipUndo(activeClip);
        if (!engine.beginLaneRemoval(selectedLane)) {
            setError("Lane is busy and could not be cleared");
            return;
        }
        closeSliceEditor();
        fileSliceMaps[selectedLane]={};
        if(auto* clip=activeClipSlot())clip->sliceLanes[selectedLane]={};
        pendingClearMask |= 1u << selectedLane;
        pendingRegionAnalysisMask &= ~(1u << selectedLane);
        std::snprintf(laneSourceLabels[selectedLane].data(),
                      laneSourceLabels[selectedLane].size(), "EMPTY");
        currentLaneSourcePaths[selectedLane][0] = '\0';
        currentLaneSourceKinds[selectedLane] = LaneSourceKind::empty;
        activeRegions[selectedLane] = {};
        ++laneRegionRevisions[selectedLane];
        if (activeClip >= 0
            && activeClip < static_cast<int>(clipSlots.size())) {
            ClipSlot& clip = clipSlots[static_cast<std::size_t>(activeClip)];
            clip.laneSourcePaths[selectedLane][0] = '\0';
            clip.laneSourceKinds[selectedLane] = LaneSourceKind::empty;
            std::snprintf(clip.laneSourceLabels[selectedLane].data(),
                          clip.laneSourceLabels[selectedLane].size(), "EMPTY");
        }
        markPersistentStateDirty();
        clearWaveform(selectedLane);
    }

    void refreshPlaybackVoices()
    {
        beginSourceTransitionTail();
        allNotesOff();
        std::size_t voiceIndex=0;
        for (auto& voice : voices) {
            releaseBankVoice(voice);voice.sequence={};voice.active=false;voice.held=false;
            voice.part=partForVoiceSlot(voiceIndex);
            ++voiceIndex;
            voice.engine.rebindStorage(
                storage.get() + planeCapacityFrames * 0u,
                storage.get() + planeCapacityFrames * 1u,
                storage.get() + planeCapacityFrames * 2u,
                storage.get() + planeCapacityFrames * 3u,
                planeCapacityFrames);
            for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
                if (engine.laneLoaded(lane) && voiceOwnsLane(voice, lane)) {
                    voice.engine.adoptLane(lane, engine.laneFrames(lane),
                                           engine.laneSampleRate(lane));
                    voice.engine.setLaneRegions(lane,
                        activeRegions[lane].boundaries.data(),
                        std::max<std::size_t>(1u, activeRegions[lane].count));
                    voice.regionRevisions[lane] = laneRegionRevisions[lane];
                }
            }
            voice.engine.stopPlayback();
        }
    }

    bool beginSampleEdit()
    {
        if (audioRecording()) {
            setError("Stop recording before editing");
            return false;
        }
        if (!engine.laneLoaded(selectedLane)) {
            setError("Selected lane is empty");
            return false;
        }
        if (clipPreparationInFlight()) {
            setError("Wait for the queued clip to finish preparing");
            return false;
        }
        if (pendingCaptureSaveMask != 0u && !serviceMaintenance()) {
            setError("Save the current take before editing");
            return false;
        }
        clearError();
        pushClipUndo(activeClip);
        closeSliceEditor();
        allNotesOff();
        return true;
    }

    void finishSampleEdit(const char* label, const char* captureKind)
    {
        if (activeClip < 0
            || activeClip >= static_cast<int>(clipSlots.size())) return;
        ClipSlot& clip = clipSlots[static_cast<std::size_t>(activeClip)];
        clip.sliceLanes[selectedLane].file=fileSliceMaps[selectedLane];
        if (!allocateCapturePath(
                activeClip, selectedLane, captureKind ? captureKind : "edit",
                clip.laneSourcePaths[selectedLane].data(),
                clip.laneSourcePaths[selectedLane].size())) {
            setError("A unique sample-edit archive path could not be created");
            return;
        }
        clip.laneSourceKinds[selectedLane] = LaneSourceKind::capture;
        std::snprintf(clip.laneSourceLabels[selectedLane].data(),
                      clip.laneSourceLabels[selectedLane].size(), "%s",
                      label ? label : "EDIT");
        clip.occupied = true;
        currentLaneSourceKinds[selectedLane] = LaneSourceKind::capture;
        currentLaneSourcePaths[selectedLane] =
            clip.laneSourcePaths[selectedLane];
        laneSourceLabels[selectedLane] = clip.laneSourceLabels[selectedLane];
        pendingCaptureClips[selectedLane] = activeClip;
        pendingCaptureSaveMask |= 1u << selectedLane;
        markWaveformDirty(selectedLane);
        pendingRegionAnalysisMask |= 1u << selectedLane;
        maintenanceRequested = true;
        refreshPlaybackVoices();
        markPersistentStateDirty();
    }

    void reverseSelectedLane()
    {
        if (!beginSampleEdit()) return;
        const std::size_t frames = engine.laneFrames(selectedLane);
        for (std::size_t channel = 0u; channel < 2u; ++channel) {
            float* data = engine.writableLane(selectedLane, channel);
            std::reverse(data, data + frames);
        }
        if(auto* clip=activeClipSlot()) {
            auto& data=clip->sliceLanes[selectedLane];data.edited=s3g_thru::reverseSliceMap(data.edited);
            fileSliceMaps[selectedLane]=s3g_thru::reverseSliceMap(fileSliceMaps[selectedLane]);data.file=fileSliceMaps[selectedLane];
        }
        finishSampleEdit("REVERSED", "reverse");
    }

    void normalizeSelectedLane()
    {
        if (!beginSampleEdit()) return;
        const std::size_t frames = engine.laneFrames(selectedLane);
        float peak = 0.0f;
        for (std::size_t channel = 0u; channel < 2u; ++channel) {
            const float* data = engine.laneData(selectedLane, channel);
            for (std::size_t frame = 0u; frame < frames; ++frame) {
                peak = std::max(peak, std::fabs(data[frame]));
            }
        }
        if (peak > 0.000001f) {
            const float scale = std::min(16.0f, kOutputCeiling / peak);
            for (std::size_t channel = 0u; channel < 2u; ++channel) {
                float* data = engine.writableLane(selectedLane, channel);
                for (std::size_t frame = 0u; frame < frames; ++frame) {
                    data[frame] = clampValue(data[frame] * scale, -1.0f, 1.0f);
                }
            }
        }
        finishSampleEdit("NORMALIZED", "normalize");
    }

    void fadeSelectedLane()
    {
        if (!beginSampleEdit()) return;
        const std::size_t frames = engine.laneFrames(selectedLane);
        const std::size_t fadeFrames = std::min<std::size_t>(
            frames / 2u, static_cast<std::size_t>(sampleRate * 0.005f));
        for (std::size_t channel = 0u; channel < 2u; ++channel) {
            float* data = engine.writableLane(selectedLane, channel);
            for (std::size_t frame = 0u; frame < fadeFrames; ++frame) {
                const float gain = static_cast<float>(frame)
                    / static_cast<float>(std::max<std::size_t>(1u, fadeFrames));
                data[frame] *= gain;
                data[frames - 1u - frame] *= gain;
            }
        }
        finishSampleEdit("FADED", "fade");
    }

    void trimSelectedLane()
    {
        if (!beginSampleEdit()) return;
        const std::size_t frames = engine.laneFrames(selectedLane);
        const float start = clampValue(sampleTrimStart, 0.0f, 0.99f);
        const float end = clampValue(sampleTrimEnd,
                                     start + 0.01f, 1.0f);
        const std::size_t first = std::min(frames - 1u,
            static_cast<std::size_t>(std::floor(start * frames)));
        const std::size_t last = std::min(frames,
            std::max(first + 1u,
                static_cast<std::size_t>(std::ceil(end * frames))));
        const std::size_t trimmedFrames = last - first;
        for (std::size_t channel = 0u; channel < 2u; ++channel) {
            float* data = engine.writableLane(selectedLane, channel);
            std::memmove(data, data + first, trimmedFrames * sizeof(float));
        }
        if(auto* clip=activeClipSlot()) {
            auto& data=clip->sliceLanes[selectedLane];const float low=static_cast<float>(first)/frames,high=static_cast<float>(last)/frames;
            data.edited=s3g_thru::trimSliceMap(data.edited,low,high);
            fileSliceMaps[selectedLane]=s3g_thru::trimSliceMap(fileSliceMaps[selectedLane],low,high);data.file=fileSliceMaps[selectedLane];
        }
        engine.adoptLane(selectedLane, trimmedFrames,
                         engine.laneSampleRate(selectedLane));
        sampleTrimStart = 0.0f;
        sampleTrimEnd = 1.0f;
        finishSampleEdit("TRIMMED", "trim");
    }

    void markWaveformDirty(std::size_t lane)
    {
        if (lane >= kLaneCount) return;
        ++wavesetSourceRevisions[lane];
        waveDirtyMask |= 1u << lane;
    }

    void clearWaveform(std::size_t lane)
    {
        if (lane >= kLaneCount) return;
        ++wavesetSourceRevisions[lane];
        waveDirtyMask &= ~(1u << lane);
        waveMinimum[lane].fill(0);
        waveMaximum[lane].fill(0);
        waveTextDirty = true;
    }

    void rebuildWaveText()
    {
        static constexpr char hex[] = "0123456789abcdef";
        std::size_t position = 0u;
        for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
            if (lane != 0u) waveText[position++] = '|';
            for (std::size_t bin = 0u; bin < kWaveBins; ++bin) {
                const int low = clampValue(static_cast<int>(waveMinimum[lane][bin]) + 7, 0, 14);
                const int high = clampValue(static_cast<int>(waveMaximum[lane][bin]) + 7, 0, 14);
                waveText[position++] = hex[low];
                waveText[position++] = hex[high];
            }
        }
        waveText[position] = '\0';
        waveTextDirty = false;
        composerPanelWaveVersion.fetch_add(1,std::memory_order_relaxed);
    }

    void render(int16_t* interleaved, int frames, float* rawStereo = nullptr)
    {
        if ((!interleaved && !rawStereo) || frames <= 0) return;
        if(projectApplying){serviceProjectApply();if(interleaved)std::fill_n(interleaved,frames*2,0);if(rawStereo)std::fill_n(rawStereo,frames*2,0);return;}
        renderProfileActive=true;renderAudioStarted=false;
        beginRenderProfile();
        captureMidiInbox();
        // These jobs have a per-host-callback copy/analysis budget. A trig can
        // split this block many times; it must not multiply that budget.
        if(!patternRenderOnly){
            serviceLiveCapture();serviceSynth();serviceSampleLoad();serviceClipSourceQueue();serviceBackgroundWork();
            serviceWavesetAnalysis();serviceSpectralAnalysis();
        }
        if(projectApplying){if(interleaved)std::fill_n(interleaved,frames*2,0);if(rawStereo)std::fill_n(rawStereo,frames*2,0);renderProfileActive=false;return;}
        markRenderProfile(0);
        if(!patternRenderOnly)serviceDeferredPatternLaunch();
        const int16_t* audioInput = nullptr;
        if (!patternRenderOnly && g_host && g_host->mapped_memory) {
            audioInput = reinterpret_cast<const int16_t*>(
                g_host->mapped_memory + g_host->audio_in_offset);
        }

        int rendered = 0;
        while (rendered < frames) {
            std::size_t count = std::min<std::size_t>(
                kBlockFrames, static_cast<std::size_t>(frames - rendered));
            for (std::size_t frame = 0u; frame < count; ++frame) {
                const std::size_t sourceFrame = static_cast<std::size_t>(rendered) + frame;
                const float left = audioInput
                    ? static_cast<float>(audioInput[sourceFrame * 2u]) / 32768.0f : 0.0f;
                const float right = audioInput
                    ? static_cast<float>(audioInput[sourceFrame * 2u + 1u]) / 32768.0f : 0.0f;
                input[0u][frame] = left * recordGain;
                input[1u][frame] = right * recordGain;
                monitorInput[0u][frame] = input[0u][frame];
                monitorInput[1u][frame] = input[1u][frame];
                input[2u][frame] = 0.0f;
                input[3u][frame] = 0.0f;
                voiceMix[0u][frame] = 0.0f;
                voiceMix[1u][frame] = 0.0f;
                voiceEnvelopePower[frame] = 0.0f;
            }

            if(!patternRenderOnly){servicePatternReturn();count=patternReturnRenderFrames(count);}
            if(!patternRenderOnly && patternWarmup && !patternLookaheadFrames) {
                markRenderProfile(1);
                renderAudioStarted=true;
                rendered+=static_cast<int>(renderPatternWarmup(interleaved,rawStereo,rendered,count));continue;
            }
            servicePadHoldDeadlines();
            serviceMidiClock();
            resolveSharedTiming();
            serviceClipBeforeBlock();
            if(!patternRenderOnly && patternWarmup && !patternLookaheadFrames) {
                markRenderProfile(1);
                renderAudioStarted=true;
                rendered+=static_cast<int>(renderPatternWarmup(interleaved,rawStereo,rendered,count));continue;
            }
            renderAudioStarted=true;
            count=serviceSequenceBeforeBlock(count);
            serviceVoiceLaneSync();
            advancePerformanceControls(count);
            // All voices and the post-engine chain consume one coherent
            // control snapshot for this audio block. Rapid UI/MIDI updates
            // become the next target instead of reaching different voices at
            // different points in the same block.
            const Engine::Controls liveControlSnapshot = controls;
            const Engine::Controls clipControlSnapshot = clipControls;
            const std::array<Engine::Controls,4u> partSnapshots {liveControlsForPart(0),liveControlsForPart(1),liveControlsForPart(2),liveControlsForPart(3)};
            if (splitEnabled) for (int part=0;part<partCount();++part) {
                for (auto& channel : splitBus[static_cast<std::size_t>(part)]) channel.fill(0);
                splitEnvelopePower[part].fill(0);
            }
            for(auto& part:stochasticListenBus)for(auto& channel:part)channel.fill(0);
            for(auto& part:tableScopeBus)for(auto& lane:part)lane.fill(0);
            for(auto& part:resonBus)for(auto& channel:part)channel.fill(0);
            markRenderProfile(1);
            prepareLiveInput(count);
            advanceControlLfos(count);
            bool completedVoice = false;
            for (auto& voice : voices) {
                // Inactive voices have no envelope or playback state to
                // advance. Processing all eight dormant engines multiplied
                // baseline DSP load and could miss Move's block deadline. A
                // lane transition is the one maintenance task that must run
                // to completion even while its voice is dormant.
                if (!voice.active && !voice.engine.laneTransitionActive()) {
                    continue;
                }
                const bool stealingVoice = voice.stealPending;
                if(!stealingVoice)advanceVoiceExpression(voice,count);
                Engine::Controls effective = stealingVoice
                    ? voice.stealControls
                    : effectiveControls(voice,splitEnabled ? partSnapshots[static_cast<std::size_t>(voice.part)] : liveControlSnapshot,
                        splitEnabled ? splitClipControls[static_cast<std::size_t>(voice.part)] : clipControlSnapshot);
                if(!stealingVoice&&voice.active
                    &&(effective.algorithm==Engine::PlaybackAlgorithm::bore||voice.borePressureRelease)) {
                    serviceBoreEnvelope(voice,effective);
                    if(voice.held&&voice.borePressureRelease&&voice.envelopeStage==AmpEnvelopeStage::idle) {
                        voice.engine.advanceSilentLaneTransition(count);
                        voice.stochasticListenLevel=0.f;
                        continue;
                    }
                }
                auto& material = stealingVoice ? voice.materialTail : voice.material;
                const bool materialReady = attachMaterialSource(material, effective, !stealingVoice && voice.held);
                if (!stealingVoice && material.lane < 0) prepareSliceVoice(voice,effective);
                if (!materialReady && !stealingVoice) beginSourceTransitionTail();
                prepareEventRegionViews(effective);
                prepareLiveVoice(voice,effective);
                const bool spentReson = voice.bankAsset < 0 && effective.algorithm == Engine::PlaybackAlgorithm::reson
                    && voice.engine.resonNoteFinished();
                // Silent synthesis may sleep, but lane adoption/removal still
                // needs the engine's bounded maintenance fade to advance.
                if (!materialReady) {
                    voice.engine.advanceSilentLaneTransition(count);
                    for (auto& channel : voice.output) channel.fill(0);
                } else if (spentReson && !voice.engine.laneTransitionActive()) {
                    for (auto& channel : voice.output) channel.fill(0);
                } else if(voice.bankAsset>=0)renderBankVoice(voice,count,effective);
                else voice.engine.process(silentInputPointers.data(),voice.outputPointers.data(),count,effective);
                if (!voice.active) continue;
                const bool materialFinished = !stealingVoice && material.lane >= 0
                    && (!materialReady || (effective.algorithm == Engine::PlaybackAlgorithm::sample
                        && voice.engine.sampleReaderDone()));
                const bool resonFinished = voice.bankAsset < 0 && effective.algorithm == Engine::PlaybackAlgorithm::reson
                    && voice.engine.resonNoteFinished();
                if (!stealingVoice && settingsForPart(voice.part).stackHold && !voice.clipOwned && voice.engine.cutupsHasLaneSelection()) {
                    const float held = voice.engine.normalizedLaneScanPhase();
                    if (!voice.liveStackPhaseValid || held != voice.liveStackPhase) {
                        storeLiveStackPosition(voice, held);
                        if (clipRecording && voice.held) captureClipStackPosition(voice);
                    }
                }
                const float voiceGain = stealingVoice
                    ? voice.stealOutputGain
                    : controlLfoOutputGain(voice.part,voice.clipOwned?clipOutputGain:outputGain)*voice.midiGain*windOutputGain(voice);
                const float panTarget=stealingVoice?voice.stealPan:voicePanTarget(voice);
                const float tone=stealingVoice?voice.stealTone:voiceToneAmount(voice);
                const float toneCoefficient=tone>0?1-std::exp(-6.28318530718f*(20000.f*std::pow(.04f,tone))/sampleRate):1;
                float listenEnergy = 0;
                for (std::size_t frame = 0u; frame < count; ++frame) {
                    voice.gainState += (voiceGain - voice.gainState)
                        * gainControlSlew;
                    const float envelope = advanceVoiceEnvelope(
                        voice, effective);
                    float stealGain = 1.0f;
                    if (stealingVoice) {
                        const float phase = static_cast<float>(
                            voice.stealFadeRemaining)
                            / static_cast<float>(voiceStealFadeFrames);
                        stealGain = phase * phase * (3.0f - 2.0f * phase);
                        if (voice.stealFadeRemaining != 0u) {
                            --voice.stealFadeRemaining;
                        }
                    }
                    const float audibleEnvelope = envelope * stealGain;
                    auto& target = splitEnabled ? splitBus[static_cast<std::size_t>(voice.part)] : voiceMix;
                    float left=voice.output[0u][frame],right=voice.output[1u][frame];
                    if(tone>0||voice.pressureToneMix>0) {
                        voice.pressureToneMix+=(tone-voice.pressureToneMix)*gainControlSlew;
                        voice.pressureToneCoefficient+=(toneCoefficient-voice.pressureToneCoefficient)*gainControlSlew;
                        voice.pressureToneState[0]+=voice.pressureToneCoefficient*(left-voice.pressureToneState[0]);
                        voice.pressureToneState[1]+=voice.pressureToneCoefficient*(right-voice.pressureToneState[1]);
                        left+=(voice.pressureToneState[0]-left)*voice.pressureToneMix;right+=(voice.pressureToneState[1]-right)*voice.pressureToneMix;
                        if(tone==0&&voice.pressureToneMix<1e-6f){voice.pressureToneMix=0;voice.pressureToneCoefficient=1;}
                    } else voice.pressureToneState={left,right};
                    voice.panState+=(panTarget-voice.panState)*gainControlSlew;
                    const float pan=clampValue(voice.panState,-1.0f,1.0f);
                    if (material.lane >= 0) {
                        left *= s3g_thru_sequence::stereoBalanceGain(pan,0);
                        right *= s3g_thru_sequence::stereoBalanceGain(pan,1);
                    } else if(pan>=0){right=right*(1-.5f*pan)+left*.5f*pan;left*=1-pan;}
                    else {left=left*(1+.5f*pan)-right*.5f*pan;right*=1+pan;}
                    const float listenLeft = left * audibleEnvelope, listenRight = right * audibleEnvelope;
                    auto& listenBus = stochasticListenBus[voice.part];
                    listenBus[0][frame] += listenLeft;listenBus[1][frame] += listenRight;
                    listenEnergy += .5f * (listenLeft*listenLeft + listenRight*listenRight);
                    if(effective.algorithm==Engine::PlaybackAlgorithm::table||effective.algorithm==Engine::PlaybackAlgorithm::fm||effective.algorithm==Engine::PlaybackAlgorithm::noise||effective.algorithm==Engine::PlaybackAlgorithm::reson||effective.algorithm==Engine::PlaybackAlgorithm::lowform||effective.algorithm==Engine::PlaybackAlgorithm::partials||effective.algorithm==Engine::PlaybackAlgorithm::bore)for(int lane=0;lane<4;++lane)
                        tableScopeBus[voice.part][lane][frame]+=voice.engine.tableScopeSample(lane,frame)*audibleEnvelope*voice.gainState;
                    target[0u][frame] += left * audibleEnvelope * voice.gainState;
                    target[1u][frame] += right * audibleEnvelope * voice.gainState;
                    if(voice.bankAsset<0 && effective.algorithm==Engine::PlaybackAlgorithm::reson){
                        // Single/Layers always share one part bus, including
                        // voice slots initially tagged for later split use.
                        auto& densityTarget=resonBus[splitEnabled?voice.part:0];
                        densityTarget[0][frame]+=left*audibleEnvelope*voice.gainState;
                        densityTarget[1][frame]+=right*audibleEnvelope*voice.gainState;
                    }
                    // A terminal HIT is silent even if its key is still held.
                    // Keep key/list ownership, without attenuating other notes.
                    if (!resonFinished && !materialFinished) {
                        if (splitEnabled) splitEnvelopePower[voice.part][frame] += audibleEnvelope * audibleEnvelope;
                        else voiceEnvelopePower[frame] += audibleEnvelope * audibleEnvelope;
                    }
                }
                voice.stochasticListenLevel = std::sqrt(listenEnergy / count);
                if (voice.stealPending
                    && voice.stealFadeRemaining == 0u) {
                    completeVoiceStealTransition(voice);
                }
                if (resonFinished && !stealingVoice && (!voice.held || voice.clipOwned || voice.sequence.active || voice.sliceAudition)) {
                    // Keep live held-key/list ownership until key-up. Finished
                    // released/recorded HITs can retire after their final block;
                    // shared insert/reverb/delay tails continue independently.
                    voice.held = false;
                    voice.envelopeStage = AmpEnvelopeStage::idle;
                    completedVoice = true;
                }
                if (materialFinished) {
                    if (!voice.clipOwned && voice.material.legato) clearMaterialTouches();
                    if (!voice.clipOwned) {
                        clearPadMappingForVoice(voice);
                        if (voice.sourcePad >= 0) heldKeys[0][128 + voice.sourcePad] = {};
                    }
                    voice.held = false;
                    voice.envelopeStage = AmpEnvelopeStage::idle;
                    completedVoice = true;
                }
                if (!voice.stealPending && !voice.held
                    && voice.envelopeStage == AmpEnvelopeStage::idle) {
                    voice.envelope = 0.0f;
                    voice.envelopeStageStart = 0.0f;
                    voice.envelopeStageFrames = 0u;
                    voice.envelopeDurationSet = false;
                    releaseBankVoice(voice);
                    voice.active = false;
                    voice.note = -1;
                    voice.sourcePad = -1;
                    voice.clipOwned = false;
                    voice.clipNoteIndex = -1;
                    voice.engine.stopPlayback();
                }
            }

            if (completedVoice) updateActiveNote();
            captureTableScopes(count);
            markRenderProfile(2);
            for(int part=0;part<4;++part) {
                float energy=0;const auto& bus=stochasticListenBus[part];
                for(std::size_t frame=0;frame<count;++frame)energy+=.5f*(bus[0][frame]*bus[0][frame]+bus[1][frame]*bus[1][frame]);
                stochasticPartMeters[part].observe(energy,count,sampleRate);
            }
            for (std::size_t frame = 0u; frame < count; ++frame) {
                const float power = voiceEnvelopePower[frame];
                const float target = polyphonyCompensation && power > 1.0f
                    ? 1.0f / std::sqrt(power) : 1.0f;
                const float coefficient = target < polyphonyGain
                    ? polyphonyAttackCoefficient
                    : polyphonyReleaseCoefficient;
                polyphonyGain += (target - polyphonyGain) * coefficient;
                const auto& densityControls=clipPlaying?clipControlSnapshot:liveControlSnapshot;
                const float densityGain=splitEnabled?1.f:resonDensity[0].process(resonBus[0][0][frame]*polyphonyGain,resonBus[0][1][frame]*polyphonyGain,densityControls.reson.density);
                if(!splitEnabled && densityGain!=1){
                    voiceMix[0][frame]+=resonBus[0][0][frame]*(densityGain-1);
                    voiceMix[1][frame]+=resonBus[0][1][frame]*(densityGain-1);
                }
                voiceMix[0u][frame] *= polyphonyGain;
                voiceMix[1u][frame] *= polyphonyGain;
            }

            if (splitEnabled) processSplitBuses(count,partSnapshots,clipControlSnapshot);
            rememberLiveParts(count);

            // Keep the underlying playheads running while a Roll is heard.
            // The history therefore captures their combined stereo output,
            // and releasing a Roll returns to their continuously advancing
            // positions instead of resuming a frozen engine state.
            if (!splitEnabled) {
                rememberRollHistory(count);
                processAudioRolls(count);
            }

            lastPreviewSample.fill(0.0f);
            lastDirectPreviewSample.fill(0.0f);
            for (auto& channel : directPreview) std::fill_n(channel.begin(),count,0.0f);
            mixSynth(count);
            if (previewActive && sampleStageFrames != 0u) {
                const auto previewEnd=previewEndFrame?std::min(previewEndFrame,sampleStageFrames):sampleStageFrames;
                const auto edge=previewEdgeFrames?previewEdgeFrames:previewFadeFrames;
                const std::size_t available = previewFrame < previewEnd
                    ? previewEnd - previewFrame : 0u;
                const std::size_t previewFrames = std::min(count, available);
                const float* previewLeft = sampleStage.get();
                const float* previewRight = sampleStage.get() + laneCapacityFrames;
                std::size_t previewConsumed = 0u;
                for (std::size_t frame = 0u; frame < previewFrames; ++frame) {
                    previewLevelState += (previewLevel - previewLevelState)
                        * gainControlSlew;
                    float fade = 1.0f;
                    if (previewFadeInRemaining != 0u) {
                        const float phase = 1.0f
                            - static_cast<float>(previewFadeInRemaining)
                                / static_cast<float>(edge);
                        fade = std::min(fade,
                            phase * phase * (3.0f - 2.0f * phase));
                        --previewFadeInRemaining;
                    }
                    const std::size_t sourceRemaining
                        = previewEnd - (previewFrame + frame);
                    if (sourceRemaining <= edge) {
                        const float phase = static_cast<float>(sourceRemaining-1u)
                            / static_cast<float>(edge);
                        fade = std::min(fade,
                            phase * phase * (3.0f - 2.0f * phase));
                    }
                    if (previewFadeOutRemaining != 0u) {
                        const float phase
                            = static_cast<float>(previewFadeOutRemaining-1u)
                                / static_cast<float>(edge);
                        fade = std::min(fade,
                            phase * phase * (3.0f - 2.0f * phase));
                        --previewFadeOutRemaining;
                    }
                    const auto previewPart=static_cast<std::size_t>(sharedDual?splitFocus:isQuad()?sampleRequestLane:sampleRequestLane/2);
                    const float partTarget=splitEnabled?splitFrameGain[previewPart][frame]:1.0f;
                    if(splitEnabled&&sharedDual) {
                        previewPartGainState+=(partTarget-previewPartGainState)*gainControlSlew;
                        if(std::abs(partTarget-previewPartGainState)<.0001f)previewPartGainState=partTarget;
                    } else previewPartGainState=partTarget;
                    const float partGain=previewPartGainState;
                    const float routeStep=1.0f/(sampleRate*.012f);
                    previewRouteState=clampValue(previewRouteState+(previewRoute?routeStep:-routeStep),0.0f,1.0f);
                    const float rawLeft = previewLeft[previewFrame+frame]*previewLevelState*fade;
                    const float rawRight = previewRight[previewFrame+frame]*previewLevelState*fade;
                    const float left = rawLeft*partGain*(1-previewRouteState);
                    const float right = rawRight*partGain*(1-previewRouteState);
                    directPreview[0][frame] += rawLeft*previewRouteState;
                    directPreview[1][frame] += rawRight*previewRouteState;
                    if(frame+1u==count)lastDirectPreviewSample={directPreview[0][frame],directPreview[1][frame]};
                    voiceMix[0u][frame] += left;
                    voiceMix[1u][frame] += right;
                    if (frame + 1u == count) lastPreviewSample = {left, right};
                    previewConsumed = frame + 1u;
                    if (previewStopRequested
                        && previewFadeOutRemaining == 0u) {
                        previewActive = false;
                        break;
                    }
                }
                previewFrame += previewConsumed;
                if (previewFrame >= previewEnd || !previewActive) {
                    previewActive = false;
                    previewStopRequested = false;
                    previewFadeOutRemaining = 0u;
                    sampleRequestPreview = false;
                    if (sampleLoadState.load(std::memory_order_acquire)
                        == static_cast<int>(SampleLoadState::previewing)) {
                        sampleLoadState.store(
                            static_cast<int>(SampleLoadState::complete),
                            std::memory_order_release);
                    }
                }
            }

            applyPreviewTransitionTail(count);
            applySourceTransitionTail(count);
            lastVoiceMixSample[0u] = voiceMix[0u][count - 1u];
            lastVoiceMixSample[1u] = voiceMix[1u][count - 1u];

            if(!splitEnabled)processSingleOutputMixer(count);
            markRenderProfile(3);
            Engine::Controls effectControlSnapshot = clipPlaying
                ? clipControlSnapshot : liveControlSnapshot;
            applyPerformanceSends(effectControlSnapshot);
            if(!splitEnabled)applyControlLfoControls(effectControlSnapshot,0,s3g_thru_lfo::Domain::insert);
            applyControlLfoControls(effectControlSnapshot,4,s3g_thru_lfo::Domain::shared);
            if(layersLive.active)layersRack.process(count,voiceMix,clipPlaying?layersRecorded:layersLive,{playbackTempoBpm(),transportBeats,clipPositionMs,clipLaunchSerial,clipPlaying,true},controlLfoLayerOffset());
            else processEffects(count, effectControlSnapshot);
            for(std::size_t frame=0;frame<count;++frame)
                for(std::size_t ch=0;ch<2;++ch)voiceMix[ch][frame]+=directPreview[ch][frame];

            if(!patternRenderOnly){
                const bool delayed=fadeLookahead.enabled()||!fadeLookahead.ready();
                if(delayed)processLiveLookahead(count);
                mixPatternFade(count);
                // While Off, retain actual audible history for a later enable,
                // including a just-returned source rather than the spare bus.
                if(!delayed)processLiveLookahead(count);
            }

            markRenderProfile(4);
            if(bankMode && !patternRenderOnly)recordBankBus(count);

            if (audioRecording() && recordSource == 1) {
                for (std::size_t frame = 0u; frame < count; ++frame) {
                    input[0u][frame] = voiceMix[0u][frame];
                    input[1u][frame] = voiceMix[1u][frame];
                }
            }
            const bool wasRecording = engine.recording();
            Engine::Controls bankControls = liveControlSnapshot;
            bankControls.mix = 1.0f;
            bankControls.recordInputGain = 1.0f;
            bankControls.lanePhaseOffset = 0.0f;
            engine.stopPlayback();
            engine.process(inputPointers.data(), outputPointers.data(), count, bankControls);
            if (wasRecording && !engine.recording()) {
                const std::size_t lane = engine.lastRecordedLane();
                // The engine can reach its recording capacity in this real-time
                // callback. Defer the bounded transient scan to maintenance.
                completedRecordingLane(lane, false);
            }
            renderPartCapture(count,bankControls);
            serviceVoiceLaneSync();

            float minimumLimiterGain = 1.0f;
            for (std::size_t frame = 0u; frame < count; ++frame) {
                monitorGainState += (monitorLevel - monitorGainState)
                    * gainControlSlew;
                float programLeft = 0.0f;
                float programRight = 0.0f;
                if(rawStereo) {
                    const auto offset=(static_cast<std::size_t>(rendered)+frame)*2u;
                    rawStereo[offset]=voiceMix[0][frame];rawStereo[offset+1]=voiceMix[1][frame];
                    continue;
                }
                processProgramBus(
                    voiceMix[0u][frame], voiceMix[1u][frame],
                    programLeft, programRight);
                const float inputLeft = programLeft
                    + monitorInput[0u][frame] * monitorGainState;
                const float inputRight = programRight
                    + monitorInput[1u][frame] * monitorGainState;
                float outputLeft = 0.0f;
                float outputRight = 0.0f;
                processOutputLimiter(
                    inputLeft, inputRight, outputLeft, outputRight);
                minimumLimiterGain = std::min(
                    minimumLimiterGain, limiterGain);
                const std::size_t outputFrame =
                    (static_cast<std::size_t>(rendered) + frame) * 2u;
                interleaved[outputFrame] = toInt16(
                    outputLeft, ditherState[0u]);
                interleaved[outputFrame + 1u] = toInt16(
                    outputRight, ditherState[1u]);
            }
            updateLimiterTelemetry(minimumLimiterGain);
            markRenderProfile(5);
            serviceClipAfterBlock(count);
            rendered += static_cast<int>(count);
            markRenderProfile(1);
        }
        finishRenderProfile();
        renderProfileActive=false;
    }

    bool persistencePath(const char* leaf, char* path, std::size_t pathSize) const
    {
        if (!persistenceEnabled || !leaf || !path || pathSize == 0u) return false;
        const std::size_t directoryLength = std::strlen(moduleDirectory.data());
        const std::size_t leafLength = std::strlen(leaf);
        if (directoryLength == 0u
            || directoryLength + 1u + leafLength + 1u > pathSize) return false;
        std::memcpy(path, moduleDirectory.data(), directoryLength);
        path[directoryLength] = '/';
        std::memcpy(path + directoryLength + 1u, leaf, leafLength);
        path[directoryLength + 1u + leafLength] = '\0';
        return true;
    }

    bool allocateCapturePath(int clipIndex, std::size_t lane,
                             const char* kind, char* path,
                             std::size_t pathSize,
                             std::uint64_t* allocatedId = nullptr)
    {
        if (!persistenceEnabled || clipIndex < 0
            || clipIndex >= static_cast<int>(kClipSlotCount)
            || lane >= kLaneCount || !kind || !path || pathSize == 0u) {
            return false;
        }
        if (nextCaptureId == ~std::uint64_t {0u}) return false;
        const std::uint64_t id = std::max<std::uint64_t>(1u, nextCaptureId++);
        std::array<char, 96u> leaf {};
        const int length = std::snprintf(
            leaf.data(), leaf.size(),
            "captures/t%010llu-c%02d-l%u-%s.wav",
            static_cast<unsigned long long>(id), clipIndex + 1,
            static_cast<unsigned>(lane + 1u), kind);
        if (length <= 0 || static_cast<std::size_t>(length) >= leaf.size()
            || !persistencePath(leaf.data(), path, pathSize)) {
            return false;
        }
        if (allocatedId) *allocatedId = id;
        return true;
    }

    void reserveCaptureIds()
    {
        std::array<char, kPersistencePathSize> directory {};
        if (!persistencePath("captures", directory.data(), directory.size())) return;
        DIR* entries = opendir(directory.data());
        if (!entries) return;
        while (const dirent* entry = readdir(entries)) {
            unsigned long long id = 0u;
            if (std::sscanf(entry->d_name, "t%llu-", &id) == 1
                && id < ~std::uint64_t {0u})
                nextCaptureId = std::max(nextCaptureId, static_cast<std::uint64_t>(id) + 1u);
        }
        closedir(entries);
    }

    int serializeState(char* buffer, int bufferLength,
        std::uint64_t generation = kAnyPersistenceGeneration) const
    {
        if(composerOwned.load(std::memory_order_acquire)&&composerWork&&composerWork->captured)return composerWork->original->state.serializeState(buffer,bufferLength,generation);
        PersistentStateSnapshot snapshot; snapshot.capture(*this);
        return snapshot.serializeState(buffer,bufferLength,generation);
    }

    bool writeStateFile(const PersistenceSnapshot* snapshot = nullptr, bool stageOnly = false)
    {
        std::array<char, kPersistencePathSize> path {};
        std::array<char, kPersistencePathSize> temporary {};
        // File serialization runs off audio; keep large names/state buffers
        // off pthread stacks (macOS workers have a smaller default stack).
        auto storage=std::unique_ptr<std::array<char,kStateTextSize>>(new(std::nothrow) std::array<char,kStateTextSize>{});
        if(!storage)return false;
        auto& text=*storage;
        if (!metadataPath(snapshot,"thru-state.json", path.data(), path.size())
            || !metadataPath(snapshot,"thru-state.json.tmp", temporary.data(), temporary.size())) {
            return false;
        }
        int length = snapshot
            ? std::snprintf(text.data(), text.size(), "%s", snapshot->json.data())
            : serializeState(text.data(), static_cast<int>(text.size()));
        if (length <= 0 || static_cast<std::size_t>(length) >= text.size()) return false;
        if(!s3g_thru_names::append(text.data(),text.size(),snapshot?snapshot->clips:clipSlots,snapshot?snapshot->banks:chainBanks,snapshot?snapshot->state.projectTitle:projectTitle))return false;
        length=static_cast<int>(std::strlen(text.data()));
        std::FILE* file = std::fopen(temporary.data(), "wb");
        if (!file) return false;
        const bool wrote = writeBytes(file, text.data(), static_cast<std::size_t>(length));
        const bool closed = s3g_thru_storage::closeFile(file,temporary.data(),wrote);
        if (!wrote || !closed
            || (!stageOnly && !replaceFileWithBackup(temporary.data(), path.data()))) {
            std::remove(temporary.data());
            return false;
        }
        return true;
    }

    bool writeClipFile(const PersistenceSnapshot* snapshot = nullptr, bool stageOnly = false)
    {
        std::array<char, kPersistencePathSize> path {};
        std::array<char, kPersistencePathSize> temporary {};
        if (!metadataPath(snapshot,"thru-clips.bin", path.data(), path.size())
            || !metadataPath(snapshot,"thru-clips.bin.tmp", temporary.data(),
                                temporary.size())) {
            return false;
        }
        if (!snapshot) captureActiveClip(false);
        const auto& savedClips = snapshot ? snapshot->clips : clipSlots;
        const auto& savedBanks = snapshot ? snapshot->banks : chainBanks;
        const int savedBank = snapshot ? snapshot->chainBank : chainBankIndex;
        const auto& savedChain = savedBanks[0].entries;
        std::FILE* file = std::fopen(temporary.data(), "wb");
        if (!file) return false;
        const char magic[8] { 'S', '3', 'G', 'T', 'H', 'R', '3', '\0' };
        bool ok = writeBytes(file, magic, sizeof(magic))
            && writeU32(file, kClipBankVersion)
            && writeU64(file, snapshot ? snapshot->generation : persistenceGeneration)
            && writeF32(file, snapshot ? snapshot->tempo : tempoBpm)
            && writeF32(file, snapshot ? snapshot->swing : tempoSwing)
            && writeU32(file, static_cast<std::uint32_t>(snapshot ? snapshot->quantize : launchQuantize))
            && writeU32(file, static_cast<std::uint32_t>(snapshot ? snapshot->grainLimit : grainVoiceLimit))
            && writeU32(file, static_cast<std::uint32_t>(snapshot ? snapshot->active : activeClip))
            && writeU32(file, static_cast<std::uint32_t>(snapshot ? snapshot->chainPosition : chainPosition))
            && writeU32(file, static_cast<std::uint32_t>(snapshot ? snapshot->chainEdit : chainEditSlot));
        for (std::size_t row=0;row<kLegacyChainLength;++row) {
            const auto& entry=savedChain[row];
            ok = ok && writeU32(file, entry.enabled ? 1u : 0u)
                && writeU32(file, entry.clip)
                && writeU32(file, entry.repeats);
        }
        for (const auto& clip : savedClips) {
            ok = ok && writeU32(file, clip.occupied ? 1u : 0u);
            for (std::size_t p=0;p<kVersion19LockParameterCount;++p) {
                ok = ok && writeF32(file, clip.baseValues[p]);
            }
            for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
                ok = ok && writeU32(file, static_cast<std::uint32_t>(
                                      clip.laneSourceKinds[lane]))
                    && writeBytes(file, clip.laneSourcePaths[lane].data(),
                                  clip.laneSourcePaths[lane].size())
                    && writeBytes(file, clip.laneSourceLabels[lane].data(),
                                  clip.laneSourceLabels[lane].size());
            }
            for (const float cue : clip.cues) {
                ok = ok && writeF32(file, cue);
            }
            for(const float position:clip.cueStackPositions) ok=ok && writeF32(file,position);
            ok = ok && writeU32(file, clip.clipRecorded ? 1u : 0u)
                && writeU32(file, clip.clipDurationMs)
                && writeF32(file, clip.clipRate)
                && writeF32(file, clip.recordedTempoBpm)
                && writeF32(file, clip.recordedBeats)
                && writeU32(file, static_cast<std::uint32_t>(clip.timingMode))
                && writeU32(file, clip.noteCapacityReached ? 1u : 0u)
                && writeU32(file, clip.pointCapacityReached ? 1u : 0u)
                && writeU32(file, clip.takeCount)
                && writeU32(file, clip.clipNoteCount)
                && writeU32(file, clip.clipPointCount);
            for (std::size_t index = 0u;
                 index < clip.clipNoteCount; ++index) {
                const ClipNote& note = clip.clipNotes[index];
                ok = ok && writeU32(file, note.startMs)
                    && writeU32(file, note.durationMs)
                    && writeU32(file, note.note)
                    && writeU32(file, note.velocity)
                    && writeU32(file, std::uint32_t(note.sourcePad) | (note.materialLane < kLaneCount
                        ? ((std::uint32_t(note.materialLane) + 1u) << 8u) | (note.materialLegato ? 0x10000u : 0u) : 0u))
                    && writeU32(file,static_cast<std::uint32_t>(note.take)|(static_cast<std::uint32_t>(note.part)<<8u)
                        |(note.engineSlot<8?(static_cast<std::uint32_t>(note.engineSlot+1)<<16u):0u)
                        |(note.engineAlgorithm<Engine::kPlaybackAlgorithmCount?(static_cast<std::uint32_t>(note.engineAlgorithm+1)<<24u):0u));
            }
            for (std::size_t index = 0u;
                 index < clip.clipPointCount; ++index) {
                const ClipPoint& point = clip.clipPoints[index];
                ok = ok && writeU32(file, point.timeMs)
                    && writeF32(file, point.value)
                    && writeU32(file, point.parameter & 0xffu)
                    && writeU32(file, point.sourcePad)
                    && writeU32(file, static_cast<std::uint32_t>(point.type))
                    && writeU32(file, clipPointTake(point));
            }
        }
        ok = ok && writeSplitExtension(file,savedClips) && writeStackPaths(file,savedClips) && writeChainBanks(file,savedBanks,savedBank) && writeChainPlaybackState(file,snapshot?snapshot->chainPlayBank:chainPlayBank) && writeNewEngineParameters(file,savedClips) && writeVoiceEngineExtension(file,savedClips) && writeVoicePlayExtension(file,savedClips) && writeStochasticParameters(file,savedClips) && writePulsarParameters(file,savedClips) && writePriorityParameters(file,savedClips) && writeBankExtension(file,savedClips) && writeBankPadExtension(file,savedClips) && writeSliceExtension(file,savedClips) && writeLayersExtension(file,savedClips) && writeSequenceExtension(file,savedClips) && writeSequenceMixExtension(file,savedClips) && writeSequenceCycleExtension(file,savedClips) && writeSplitLanePreferences(file,savedClips) && writePulsarSeeds(file,savedClips) && writeSequenceTypes(file,savedClips) && writeSequenceDirections(file,savedClips) && writeSequenceShifts(file,savedClips) && writeSequencePaths(file,savedClips) && writeControlLfos(file,savedClips) && writePooledLfos(file,savedClips) && writeLfoAutoExtension(file,savedClips) && writeTableExtension(file,savedClips) && writeSequenceSoundLocks(file,savedClips) && writeScannedExtension(file,savedClips) && writeScannedHitExtension(file,savedClips) && writeScannedAmpExtension(file,savedClips) && writeFmExtension(file,savedClips) && writeFmExtraExtension(file,savedClips) && writeNoiseExtension(file,savedClips) && writeResonExtension(file,savedClips) && writePartialsExtension(file,savedClips) && writeLowformExtension(file,savedClips) && writeResonDensityExtension(file,savedClips);
        if(ok)ok=writeTouchExtension(file,savedClips)&&writeSourcePrograms(file,savedClips)&&writeEventRegionParameters(file,savedClips)&&writeTimingWarps(file,savedClips)&&writeMaterialModes(file,savedClips)&&writeMaterialSettings(file,savedClips)&&writeMaterialPrograms(file,savedClips)&&writeBorePrograms(file,savedClips)&&writeSequenceMidi(file,savedClips);
        const bool closed = std::fclose(file) == 0;
        ok = ok && closed && appendFileChecksum(temporary.data());
        if (!ok || (!stageOnly && !replaceFileWithBackup(temporary.data(), path.data()))) {
            std::remove(temporary.data());
            return false;
        }
        return true;
    }

    bool writeMetadataFiles(const PersistenceSnapshot* snapshot = nullptr)
    {
        if(projectLoadBlocked&&(!snapshot||!snapshot->directory[0]||std::strcmp(snapshot->directory.data(),moduleDirectory.data())==0))return false;
        if (!snapshot) {
            const auto generation = reservePersistenceGeneration();
            if (generation == 0u) return false;
            persistenceGeneration = generation;
        }
        // Finish both files before rotating a recoverable generation. A failed
        // write must not replace half the pair or destroy its matching backup.
        if (!writeClipFile(snapshot, true) || !writeStateFile(snapshot, true)) return false;
        std::array<char, kPersistencePathSize> clips {}, state {}, clipTemp {}, stateTemp {};
        std::array<char, kPersistencePathSize> clipBackup {}, stateBackup {};
        if (!metadataPath(snapshot,"thru-clips.bin", clips.data(), clips.size())
            || !metadataPath(snapshot,"thru-state.json", state.data(), state.size())
            || !metadataPath(snapshot,"thru-clips.bin.tmp", clipTemp.data(), clipTemp.size())
            || !metadataPath(snapshot,"thru-state.json.tmp", stateTemp.data(), stateTemp.size())
            || !metadataPath(snapshot,"thru-clips.bin.bak", clipBackup.data(), clipBackup.size())
            || !metadataPath(snapshot,"thru-state.json.bak", stateBackup.data(), stateBackup.size())) return false;
        // Repair a matching previous generation even after an interrupted
        // rotation left it split across the primary and recovery names.
        const char* cp[2]{clips.data(),clipBackup.data()};
        const char* sp[2]{state.data(),stateBackup.data()};
        std::uint64_t cg[2]{},sg[2]{};bool cv[2]{},sv[2]{};
        for(int i=0;i<2;++i){cv[i]=clipFileGeneration(cp[i],cg[i]);sv[i]=stateFileGeneration(sp[i],sg[i]);}
        int ci=-1,si=-1;std::uint64_t newest=0;
        for(int i=0;i<2;++i)for(int j=0;j<2;++j)
            if(cv[i]&&sv[j]&&cg[i]==sg[j]&&cg[i]>newest){ci=i;si=j;newest=cg[i];}
        if(ci==0&&(!s3g_thru_storage::rename(clips.data(),clipBackup.data())
            ||!s3g_thru_storage::syncParent(clips.data())))return false;
        if(si==0&&(!s3g_thru_storage::rename(state.data(),stateBackup.data())
            ||!s3g_thru_storage::syncParent(state.data())))return false;
        // Persist each namespace boundary before the next one. The previous
        // pair is durable before either new primary can become authoritative.
        const bool published=s3g_thru_storage::rename(clipTemp.data(),clips.data())
            &&s3g_thru_storage::syncParent(clips.data())
            &&s3g_thru_storage::rename(stateTemp.data(),state.data())
            &&s3g_thru_storage::syncParent(state.data());
        if(published)autoSnapshotProject(snapshot);
        return published;
    }

    bool clipFileGeneration(const char* path, std::uint64_t& generation) const
    {
        long payloadSize = 0l;
        if (!checksummedPayloadSize(path, payloadSize)
            || payloadSize < 20l) return false;
        std::FILE* file = std::fopen(path, "rb");
        if (!file) return false;
        char magic[8] {};
        std::uint32_t version = 0u;
        const bool ok = std::fread(magic, 1u, sizeof(magic), file) == sizeof(magic)
            && std::memcmp(magic, "S3GTHR3", 7u) == 0
            && readU32(file, version)
            && version >= 1u && version <= kClipBankVersion
            && readU64(file, generation) && generation != 0u;
        std::fclose(file);
        return ok;
    }

    bool readClipFileFromPath(
        const char* path,
        std::uint64_t expectedGeneration = kAnyPersistenceGeneration,PersistenceSnapshot* detached=nullptr)
    {
        long payloadSize = 0l;
        if (!checksummedPayloadSize(path, payloadSize)) return false;
        std::FILE* file = std::fopen(path, "rb");
        if (!file) return false;
        char magic[8] {};
        std::uint32_t version = 0u;
        std::uint32_t selected = 0u;
        std::uint32_t loadedChainPosition = 0u;
        std::uint32_t loadedChainEditSlot = 0u;
        std::uint32_t loadedLaunchQuantize = 0u;
        std::uint32_t loadedGrainVoiceLimit = 8u;
        std::uint64_t loadedGeneration = 0u;
        float bpm = 120.0f;
        float swing = 0.5f;
        auto loadedBanksStorage=std::unique_ptr<SavedChainBanks>(new(std::nothrow) SavedChainBanks{});
        if(!loadedBanksStorage){std::fclose(file);return false;}
        auto& loadedBanks=*loadedBanksStorage;
        std::uint32_t loadedBank=0,loadedPlayBank=0;
        auto loadedClips = std::unique_ptr<std::array<ClipSlot, kClipSlotCount>>(
            new (std::nothrow) std::array<ClipSlot, kClipSlotCount> {});
        bool ok = loadedClips
            && std::fread(magic, 1u, sizeof(magic), file) == sizeof(magic)
            && std::memcmp(magic, "S3GTHR3", 7u) == 0
            && readU32(file, version)
            && version >= 1u && version <= kClipBankVersion
            && readU64(file, loadedGeneration)
            && loadedGeneration != 0u
            && (expectedGeneration == kAnyPersistenceGeneration
                || loadedGeneration == expectedGeneration)
            && readF32(file, bpm) && readF32(file, swing)
            && readU32(file, loadedLaunchQuantize)
            && loadedLaunchQuantize <= static_cast<std::uint32_t>(LaunchQuantize::bar)
            && readU32(file, loadedGrainVoiceLimit)
            && (loadedGrainVoiceLimit == 4u || loadedGrainVoiceLimit == 8u
                || loadedGrainVoiceLimit == 16u)
            && readU32(file, selected) && selected < kClipSlotCount
            && readU32(file, loadedChainPosition)
            && readU32(file, loadedChainEditSlot);
        for (std::size_t row=0;row<kLegacyChainLength;++row) {
            auto& entry=loadedBanks[0].entries[row];
            std::uint32_t enabled = 0u;
            std::uint32_t clip = 0u;
            std::uint32_t repeats = 1u;
            ok = ok && readU32(file, enabled)
                && readU32(file, clip) && clip < kClipSlotCount
                && readU32(file, repeats);
            entry.enabled = enabled != 0u;
            entry.clip = static_cast<std::uint8_t>(clip);
            entry.repeats = static_cast<std::uint8_t>(clampValue(
                repeats, 1u, 16u));
        }
        if (loadedClips) {
            for (auto& clip : *loadedClips) {
                std::uint32_t occupied = 0u;
                ok = ok && readU32(file, occupied);
                clip.occupied = occupied != 0u;
                // Older banks used one global pad setup for every clip.
                if (version < 14u) clip.singleSettings = currentPartSettings();
                const std::size_t counts[] {0u, kLegacyLockParameterCount, kLegacyLockParameterCount,
                    kVersion3LockParameterCount, kVersion4LockParameterCount, kVersion5LockParameterCount,
                    kVersion6LockParameterCount, kVersion7LockParameterCount, kVersion8LockParameterCount,
                    kVersion9LockParameterCount, kVersion10LockParameterCount, kVersion11LockParameterCount,
                    kVersion12LockParameterCount, kVersion13LockParameterCount, kVersion14LockParameterCount,kVersion19LockParameterCount};
                const std::size_t storedBaseCount = counts[std::min<std::uint32_t>(version, 15u)];
                for (std::size_t parameter = 0u;
                     parameter < storedBaseCount; ++parameter) {
                    ok = ok && readF32(file, clip.baseValues[parameter]);
                }
                for (std::size_t parameter = storedBaseCount;
                     parameter < kLockParameterCount; ++parameter) {
                    clip.baseValues[parameter] = parameter>=kVersion21LockParameterCount?lockedValue(Engine::Controls{},outputGain,parameter):parameter==static_cast<std::size_t>(LockParameter::morphMode)?0.0f:parameter == static_cast<std::size_t>(LockParameter::cutLaneAdvance)
                        ? 1.0f : lockedValue(controls, outputGain, parameter);
                }
                for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
                    std::uint32_t kind = 0u;
                    ok = ok && readU32(file, kind)
                        && kind <= static_cast<std::uint32_t>(LaneSourceKind::empty)
                        && std::fread(clip.laneSourcePaths[lane].data(), 1u,
                            clip.laneSourcePaths[lane].size(), file)
                            == clip.laneSourcePaths[lane].size()
                        && std::fread(clip.laneSourceLabels[lane].data(), 1u,
                            clip.laneSourceLabels[lane].size(), file)
                            == clip.laneSourceLabels[lane].size();
                    clip.laneSourceKinds[lane] =
                        static_cast<LaneSourceKind>(kind);
                    clip.laneSourcePaths[lane].back() = '\0';
                    clip.laneSourceLabels[lane].back() = '\0';
                }
                for (float& cue : clip.cues) {
                    ok = ok && readF32(file, cue);
                    cue = clampValue(cue, -1.0f, 1.0f);
                }
                clip.cueStackPositions.fill(-1);
                if(version>=16u) for(float& position:clip.cueStackPositions) {
                    ok=ok && readF32(file,position);
                    position=clampValue(position,-1.0f,3.0f);
                }
                std::uint32_t recorded = 0u;
                std::uint32_t durationMs = 0u;
                std::uint32_t noteCount = 0u;
                std::uint32_t pointCount = 0u;
                std::uint32_t timingMode = 0u;
                std::uint32_t noteCapacityReached = 0u;
                std::uint32_t pointCapacityReached = 0u;
                std::uint32_t takeCount = 0u;
                ok = ok && readU32(file, recorded)
                    && readU32(file, durationMs)
                    && readF32(file, clip.clipRate)
                    && readF32(file, clip.recordedTempoBpm)
                    && readF32(file, clip.recordedBeats)
                    && readU32(file, timingMode)
                    && timingMode <= static_cast<std::uint32_t>(ClipTimingMode::beatSync)
                    && readU32(file, noteCapacityReached)
                    && readU32(file, pointCapacityReached)
                    && (version < 2u || readU32(file, takeCount))
                    && readU32(file, noteCount)
                    && readU32(file, pointCount)
                    && noteCount <= kClipNoteCapacity
                    && pointCount <= kClipPointCapacity;
                if (version < 2u) takeCount = recorded != 0u ? 1u : 0u;
                ok = ok && takeCount <= kClipTakeLimit
                    && ((recorded != 0u && takeCount >= 1u)
                        || (recorded == 0u && takeCount == 0u));
                clip.clipRecorded = recorded != 0u;
                clip.clipDurationMs = clampValue(
                    durationMs, 0u, kClipMaximumStoredDurationMs);
                if (clip.clipRecorded) {
                    clip.clipDurationMs = std::max(
                        kClipMinimumDurationMs, clip.clipDurationMs);
                }
                clip.clipRate = clampValue(clip.clipRate, 0.25f, 4.0f);
                clip.recordedTempoBpm = clampValue(
                    clip.recordedTempoBpm, 1.0f, 999.0f);
                clip.recordedBeats = std::max(0.0f, clip.recordedBeats);
                clip.timingMode = static_cast<ClipTimingMode>(timingMode);
                clip.noteCapacityReached = noteCapacityReached != 0u;
                clip.pointCapacityReached = pointCapacityReached != 0u;
                clip.takeCount = static_cast<std::uint8_t>(takeCount);
                clip.clipNoteCount = static_cast<std::uint16_t>(noteCount);
                clip.clipPointCount = static_cast<std::uint16_t>(pointCount);
                for (std::size_t index = 0u; ok && index < noteCount; ++index) {
                    ClipNote& note = clip.clipNotes[index];
                    std::uint32_t pitch = 60u;
                    std::uint32_t velocity = 100u;
                    std::uint32_t sourcePad = 255u;
                    std::uint32_t take = 0u;
                    ok = readU32(file, note.startMs)
                        && readU32(file, note.durationMs)
                        && readU32(file, pitch)
                        && readU32(file, velocity)
                        && readU32(file, sourcePad)
                        && (version < 2u || readU32(file, take))
                        && (take & 255u) < std::max(1u,takeCount) && (version<14u?take<256u:version<24u?(take>>8u)<=(version>=15u?4u:2u):((take>>8u)&255u)<=4u&&((take>>16u)&255u)<=8u&&(take>>24u)<=(version>=75u?23u:version>=60u?22u:version>=59u?21u:version>=58u?20u:version>=57u?19u:version>=55u?18u:version>=52u?17u:version>=50u?16u:version>=29u?15u:version>=26u?14u:13u)&&(!((take>>16u)&255u)||(take>>24u)));
                    if (clip.clipDurationMs != 0u) {
                        note.startMs %= clip.clipDurationMs;
                    }
                    note.durationMs = clampValue(note.durationMs, 1u,
                        std::max(1u, clip.clipDurationMs));
                    note.note = static_cast<std::uint8_t>(
                        clampValue(pitch, 0u, 127u));
                    note.velocity = static_cast<std::uint8_t>(
                        clampValue(velocity, 1u, 127u));
                    if (version >= 70u && sourcePad >= 256u) {
                        const auto lane = (sourcePad >> 8u) & 255u;
                        ok = ok && lane >= 1u && lane <= kLaneCount && (sourcePad & 255u) < 32u
                            && sourcePad < 0x20000u;
                        note.materialLane = static_cast<std::uint8_t>(lane - 1u);
                        note.materialLegato = (sourcePad & 0x10000u) != 0;
                        sourcePad &= 255u;
                    }
                    note.sourcePad = static_cast<std::uint8_t>(
                        sourcePad < 32u ? sourcePad : 255u);
                    note.take = static_cast<std::uint8_t>(take&255u);
                    note.part = version>=14u?static_cast<std::uint8_t>((take>>8u)&255u):0u;
                    note.engineSlot=version>=24u&&((take>>16u)&255u)?static_cast<std::uint8_t>(((take>>16u)&255u)-1):255u;
                    note.engineAlgorithm=version>=24u&&(take>>24u)?static_cast<std::uint8_t>((take>>24u)-1):255u;
                }
                for (std::size_t index = 0u; ok && index < pointCount; ++index) {
                    ClipPoint& point = clip.clipPoints[index];
                    std::uint32_t parameter = 0u;
                    std::uint32_t sourcePad = 255u;
                    std::uint32_t type = 0u;
                    std::uint32_t take = 0u;
                    ok = readU32(file, point.timeMs)
                        && readF32(file, point.value)
                        && readU32(file, parameter)
                        && readU32(file, sourcePad)
                        && readU32(file, type)
                        && (version < 2u || readU32(file, take))
                        && parameter < kLockParameterCount
                        && type <= static_cast<std::uint32_t>(
                            version>=75u?ClipPointType::boreParameter:version>=66u?ClipPointType::timing:version>=63u?ClipPointType::sourceParameter:version>=61u?ClipPointType::resonDensity:version>=60u?ClipPointType::lowformParameter:version>=59u?ClipPointType::partialsParameter:version>=58u?ClipPointType::resonParameter:version>=57u?ClipPointType::noiseParameter:version>=55u?ClipPointType::fmParameter:version>=52u?ClipPointType::scannedParameter:version>=50u?ClipPointType::tableParameter:version>=48u?ClipPointType::pooledLfo:version>=47u?ClipPointType::controlLfo:version>=44u?ClipPointType::sequenceRecipe:version>=38u?ClipPointType::sequenceLane:version>=37u?ClipPointType::layersBaseline:version>=35u?ClipPointType::midiExpression:version>=25u?ClipPointType::notePressure:version>=17u?ClipPointType::stackPath:version>=16u?ClipPointType::performance:ClipPointType::partHold)
                        && (type!=static_cast<std::uint32_t>(ClipPointType::boreParameter)||(sourcePad<16u&&parameter<std::uint32_t(boreFieldsForClipVersion(version))&&point.value>=s3g_thru_bore::low[parameter]&&point.value<=s3g_thru_bore::high[parameter]&&(!s3g_thru_bore::discrete(int(parameter))||point.value==std::floor(point.value))))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::timing)||(sourcePad==0u&&parameter==0u&&std::isfinite(point.value)&&point.value>=1&&point.value<=999))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::sourceParameter)||(sourcePad<4u&&parameter<std::uint32_t(s3g_thru_source::fields)&&point.value>=s3g_thru_source::low[parameter]&&point.value<=s3g_thru_source::high[parameter]&&(!s3g_thru_source::discrete(int(parameter))||point.value==std::floor(point.value))))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::resonDensity)||(sourcePad<4u&&parameter==0u&&std::isfinite(point.value)&&point.value>=0&&point.value<=100))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::pooledLfo)||(sourcePad<8u&&parameter<11u&&validPooledLfoPoint(parameter,point.value)))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::controlLfo)||(sourcePad<4u&&parameter<18u&&validControlLfoPoint(parameter,point.value)))
                        && ((type!=static_cast<std::uint32_t>(ClipPointType::layersParameter)
                             && type!=static_cast<std::uint32_t>(ClipPointType::layersBaseline))
                            || (sourcePad<6u&&parameter<192u&&sourcePad*192u+parameter<LayerPatch::size))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::sequenceLane)||(sourcePad<4u&&parameter<(version>=46u?12u:version>=44u?11u:10u)&&std::isfinite(point.value)&&(parameter!=10u||(point.value>=0&&point.value<=4&&std::floor(point.value)==point.value))&&(parameter!=11u||(point.value>=0&&point.value<=2&&std::floor(point.value)==point.value))))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::sequenceRecipe)||(sourcePad<4u&&parameter>=1u&&parameter<=(version>=45u?21u:20u)&&validSequenceRecipePoint(parameter,point.value)))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::fmParameter)||(sourcePad<16u&&parameter<std::uint32_t(version>=56u?s3g_thru_fm::fields:s3g_thru_fm::legacyFields)&&point.value>=s3g_thru_fm::low[parameter]&&point.value<=s3g_thru_fm::high[parameter]&&(!s3g_thru_fm::discrete(int(parameter))||point.value==std::floor(point.value))))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::noiseParameter)||(sourcePad<16u&&parameter<std::uint32_t(s3g_thru_noise::fields)&&point.value>=s3g_thru_noise::low[parameter]&&point.value<=s3g_thru_noise::high[parameter]&&(!s3g_thru_noise::discrete(int(parameter))||point.value==std::floor(point.value))))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::partialsParameter)||(sourcePad<16u&&parameter<std::uint32_t(s3g_thru_partials::fields)&&point.value>=s3g_thru_partials::low[parameter]&&point.value<=s3g_thru_partials::high[parameter]&&(!s3g_thru_partials::discrete(int(parameter))||point.value==std::floor(point.value))))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::resonParameter)||(sourcePad<16u&&parameter<std::uint32_t(s3g_thru_reson::fields)&&point.value>=s3g_thru_reson::low[parameter]&&point.value<=s3g_thru_reson::high[parameter]&&(!s3g_thru_reson::discrete(int(parameter))||point.value==std::floor(point.value))))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::lowformParameter)||(sourcePad<16u&&parameter<std::uint32_t(s3g_thru_lowform::fields)&&point.value>=s3g_thru_lowform::low[parameter]&&point.value<=s3g_thru_lowform::high[parameter]&&(!s3g_thru_lowform::discrete(int(parameter))||point.value==std::floor(point.value))))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::scannedParameter)||(sourcePad<16u&&parameter<std::uint32_t(version>=54u?s3g_thru_scanned::fields:version>=53u?s3g_thru_scanned::percussionFields:s3g_thru_scanned::legacyFields)&&point.value>=s3g_thru_scanned::low[parameter]&&point.value<=s3g_thru_scanned::high[parameter]&&(!s3g_thru_scanned::discrete(int(parameter))||point.value==std::floor(point.value))))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::tableParameter)||(sourcePad<16u&&parameter<s3g_thru_table::fields&&point.value>=s3g_thru_table::low[parameter]&&point.value<=s3g_thru_table::high[parameter]&&(!s3g_thru_table::discrete(int(parameter))||point.value==std::floor(point.value))))
                        && take < std::max(1u, takeCount)
                        && (type!=static_cast<std::uint32_t>(ClipPointType::notePressure)||(sourcePad<4u&&parameter<128u&&point.value>=0&&point.value<=1))
                        && (type!=static_cast<std::uint32_t>(ClipPointType::midiExpression)||(sourcePad<4u&&parameter<std::uint32_t(version>=75u?kAllMidiExpressionFields:version>=74u?kBoreExpressionStart:kMidiExpressionFields)&&point.value>=(parameter==0?-24.f:0.f)&&point.value<=(parameter==0?24.f:1.f)));
                    if (clip.clipDurationMs != 0u) {
                        point.timeMs %= clip.clipDurationMs;
                    }
                    point.parameter = clipPointDescriptor(parameter,
                        static_cast<std::uint8_t>(take));
                    point.sourcePad = static_cast<std::uint8_t>(
                        sourcePad < 32u ? sourcePad : 255u);
                    point.type = static_cast<ClipPointType>(type);
                }
                if (ok) {
                    std::sort(clip.clipNotes.begin(),
                              clip.clipNotes.begin() + clip.clipNoteCount,
                              [](const ClipNote& left, const ClipNote& right) {
                                  return left.startMs < right.startMs;
                              });
                    rebuildClipPointIndex(clip);
                }
            }
        }
        if(ok && version>=14u)ok=readSplitExtension(file,*loadedClips);
        if(ok && version>=17u)ok=readStackPaths(file,*loadedClips);
        if(ok && version>=18u)ok=readChainBanks(file,loadedBanks,loadedBank);
        if(ok && version>=19u)ok=readChainPlaybackState(file,loadedPlayBank);
        if(ok && version>=20u)ok=readNewEngineParameters(file,*loadedClips,version);
        if(ok && version>=24u)ok=readVoiceEngineExtension(file,*loadedClips,version);
        if(ok && version>=25u)ok=readVoicePlayExtension(file,*loadedClips);
        if(ok && version>=26u)ok=readStochasticParameters(file,*loadedClips,version);
        else if(ok)for(auto& clip:*loadedClips)for(int group=0;group<5;++group)for(std::size_t p=kVersion25LockParameterCount;p<kVersion28LockParameterCount;++p)(group?clip.splitValues[group-1]:clip.baseValues)[p]=lockedValue(Engine::Controls{},1.f,p);
        if(ok && version>=29u)ok=readPulsarParameters(file,*loadedClips,version);
        else if(ok)for(auto& clip:*loadedClips)for(int group=0;group<5;++group)for(std::size_t p=kVersion28LockParameterCount;p<kVersion30LockParameterCount;++p)(group?clip.splitValues[group-1]:clip.baseValues)[p]=lockedValue(Engine::Controls{},1.f,p);
        if(ok && version>=31u)ok=readPriorityParameters(file,*loadedClips);
        else if(ok)for(auto& clip:*loadedClips)for(int group=0;group<5;++group)for(std::size_t p=kVersion30LockParameterCount;p<kLockParameterCount;++p)(group?clip.splitValues[group-1]:clip.baseValues)[p]=lockedValue(Engine::Controls{},1.f,p);
        if(ok && version>=32u)ok=readBankExtension(file,*loadedClips);
        if(ok && version>=33u)ok=readBankPadExtension(file,*loadedClips,version);
        if(ok && version>=36u)ok=readSliceExtension(file,*loadedClips);
        else if(ok)for(auto& clip:*loadedClips)for(auto& lane:clip.sliceLanes)lane.preRollMs=-2;
        if(ok && version>=37u)ok=readLayersExtension(file,*loadedClips);
        if(ok && version>=38u)ok=readSequenceExtension(file,*loadedClips);
        if(ok && version>=39u)ok=readSequenceMixExtension(file,*loadedClips);
        if(ok && version>=40u)ok=readSequenceCycleExtension(file,*loadedClips);
        if(ok && version>=41u)ok=readSplitLanePreferences(file,*loadedClips);
        if(ok && version>=42u)ok=readPulsarSeeds(file,*loadedClips);
        else if(ok)for(std::size_t i=0;i<loadedClips->size();++i)ensurePulsarSeeds((*loadedClips)[i],int(i));
        if(ok&&version>=43u)ok=readSequenceTypes(file,*loadedClips);
        else if(ok)for(auto& clip:*loadedClips)migrateSequenceTypes(clip,version);
        if(ok&&version>=44u)ok=readSequenceDirections(file,*loadedClips);
        else if(ok)migrateSequenceDirections(*loadedClips);
        if(ok&&version>=45u)ok=readSequenceShifts(file,*loadedClips);
        if(ok&&version>=46u)ok=readSequencePaths(file,*loadedClips);
        if(ok&&version>=47u)ok=readControlLfos(file,*loadedClips);
        if(ok&&version>=48u)ok=readPooledLfos(file,*loadedClips);
        else if(ok)for(auto& clip:*loadedClips)migrateControlLfoPool(clip,version>=47u);
        if(ok&&version>=49u)ok=readLfoAutoExtension(file,*loadedClips);
        if(ok&&version>=50u)ok=readTableExtension(file,*loadedClips);
        if(ok&&version>=51u)ok=readSequenceSoundLocks(file,*loadedClips);
        if(ok&&version>=52u)ok=readScannedExtension(file,*loadedClips);
        if(ok&&version>=53u)ok=readScannedHitExtension(file,*loadedClips);
        if(ok&&version>=54u)ok=readScannedAmpExtension(file,*loadedClips);
        if(ok&&version>=55u)ok=readFmExtension(file,*loadedClips);
        if(ok&&version>=56u)ok=readFmExtraExtension(file,*loadedClips);
        if(ok&&version>=57u)ok=readNoiseExtension(file,*loadedClips);
        if(ok&&version>=58u)ok=readResonExtension(file,*loadedClips);
        if(ok&&version>=59u)ok=readPartialsExtension(file,*loadedClips);
        if(ok&&version>=60u)ok=readLowformExtension(file,*loadedClips);
        if(ok&&version>=61u)ok=readResonDensityExtension(file,*loadedClips);
        if(ok&&version>=62u)ok=readTouchExtension(file,*loadedClips,version);
        if(ok&&version>=63u)ok=readSourcePrograms(file,*loadedClips);
        if(ok&&version>=64u)ok=readEventRegionParameters(file,*loadedClips);
        if(ok&&version>=67u)ok=readTimingWarps(file,*loadedClips);
        if(ok&&version>=68u)ok=readMaterialModes(file,*loadedClips);
        if(ok&&version>=69u)ok=readMaterialSettings(file,*loadedClips);
        if(ok&&version>=71u)ok=readMaterialPrograms(file,*loadedClips,version);
        if(ok&&version>=75u)ok=readBorePrograms(file,*loadedClips,version);
        if(ok&&version>=80u)ok=readSequenceMidi(file,*loadedClips);
        // A legacy automatic policy preserves 1 ms for Transients and zero
        // for Equal independently, including shared lanes used by both parts.
        const bool atEnd = ok && std::ftell(file) == payloadSize;
        std::fclose(file);
        if (!atEnd || !loadedClips) return false;
        if(detached) {
            detached->clips=*loadedClips;detached->banks=loadedBanks;
            detached->chainBank=loadedBank;detached->chainPlayBank=version>=19u?loadedPlayBank:loadedBank;
            detached->tempo=bpm;detached->swing=swing;detached->quantize=static_cast<LaunchQuantize>(loadedLaunchQuantize);
            detached->grainLimit=loadedGrainVoiceLimit;detached->generation=loadedGeneration;
            detached->active=selected;detached->chainPosition=loadedChainPosition;detached->chainEdit=loadedChainEditSlot;
            return true;
        }
        bool linksRebased=false;
        if(!rebaseImportedProjectSources(*loadedClips,linksRebased))return false;
        projectRecoveredRelativePaths=linksRebased;
        if(linksRebased&&g_host&&g_host->log)
            g_host->log("s3g Thru restored portable sample paths in an imported project");
        clipSlots = *loadedClips;
        chainBanks = loadedBanks;chainBankIndex=static_cast<int>(loadedBank);
        chainPlayBank=static_cast<int>(version>=19u?loadedPlayBank:loadedBank);
        chainLaunchBank=chainLaunchSlot=-1;undoAvailable=false;
        chainNextSlot=-1;chainAdvanceRequested=false;chainLaunchingFirst=false;
        tempoBpm = clampValue(bpm, 1.0f, 999.0f);
        tempoSwing = clampValue(swing, 0.5f, 0.75f);
        launchQuantize = static_cast<LaunchQuantize>(loadedLaunchQuantize);
        grainVoiceLimit = loadedGrainVoiceLimit;
        controls.grainVoiceLimit = static_cast<float>(grainVoiceLimit);
        persistenceGeneration = loadedGeneration;
        observePersistenceGeneration(loadedGeneration);
        activeClip = static_cast<int>(selected);
        chainPosition = clampValue(static_cast<int>(loadedChainPosition),
            0, static_cast<int>(kClipChainLength) - 1);
        chainEditSlot = clampValue(static_cast<int>(loadedChainEditSlot),
            0, static_cast<int>(kClipChainLength) - 1);
        clipBankInitialized = true;
        activateStoredClip(activeClip);
        return true;
    }

    bool readClipFile(
        std::uint64_t expectedGeneration = kAnyPersistenceGeneration)
    {
        std::array<char, kPersistencePathSize> path {};
        std::array<char, kPersistencePathSize> backup {};
        if (!persistencePath("thru-clips.bin", path.data(), path.size())
            || std::snprintf(backup.data(), backup.size(), "%s.bak", path.data())
                >= static_cast<int>(backup.size())) return false;
        return readClipFileFromPath(path.data(), expectedGeneration)
            || readClipFileFromPath(backup.data(), expectedGeneration);
    }

    bool writeLaneWavFile(std::size_t lane, const char* path,
                          const char* temporaryPath, bool removeIfEmpty)
    {
        if (lane >= kLaneCount || !path || !temporaryPath) return false;
        if (!engine.laneLoaded(lane) || (pendingClearMask & (1u << lane)) != 0u) {
            if (removeIfEmpty) {
                std::remove(path);
                std::remove(temporaryPath);
                return true;
            }
            return false;
        }
        const float* left = engine.laneData(lane, 0u);
        const float* right = engine.laneData(lane, 1u);
        const std::size_t frames = engine.laneFrames(lane);
        if (!left || !right || frames == 0u || frames > laneCapacityFrames) return false;
        return writeStereoWavFile(left, right, frames, engine.laneSampleRate(lane),
            path, temporaryPath, !removeIfEmpty);
    }

    static bool writeStereoWavFile(const float* left, const float* right,
        std::size_t frames, float sourceRate, const char* path,
        const char* temporaryPath, bool preserveExisting, bool* collision = nullptr,
        const s3g_thru::SliceMap* markers = nullptr)
    {
        if (!left || !right || frames == 0u) return false;
        const std::uint64_t dataBytes64 = frames * 2u * sizeof(float);
        const auto cues = markers && s3g_thru::validSliceMap(*markers) ? markers->count : 0u;
        const std::uint32_t cueBytes = cues ? 12u + 24u * cues : 0u;
        if (dataBytes64 > 0xffffffffu - 36u - cueBytes) return false;
        const std::uint32_t dataBytes = static_cast<std::uint32_t>(dataBytes64);
        const std::uint32_t rate = static_cast<std::uint32_t>(std::lround(
            clampValue(sourceRate, 8000.0f, 192000.0f)));

        std::FILE* file = std::fopen(temporaryPath, "wb");
        if (!file) return false;
        bool ok = writeBytes(file, "RIFF", 4u)
            && writeU32(file, 36u + dataBytes + cueBytes)
            && writeBytes(file, "WAVEfmt ", 8u)
            && writeU32(file, 16u)
            && writeU16(file, 3u)
            && writeU16(file, 2u)
            && writeU32(file, rate)
            && writeU32(file, rate * 8u)
            && writeU16(file, 8u)
            && writeU16(file, 32u)
            && writeBytes(file, "data", 4u)
            && writeU32(file, dataBytes);
        std::array<float, kWavIoFrames * 2u> interleaved {};
        for (std::size_t offset = 0u; ok && offset < frames; offset += kWavIoFrames) {
            const std::size_t count = std::min(kWavIoFrames, frames - offset);
            for (std::size_t frame = 0u; frame < count; ++frame) {
                interleaved[frame * 2u] = left[offset + frame];
                interleaved[frame * 2u + 1u] = right[offset + frame];
            }
            ok = writeBytes(file, interleaved.data(), count * 2u * sizeof(float));
        }
        if (ok && cues) {
            ok = writeBytes(file, "cue ", 4u) && writeU32(file, cueBytes - 8u) && writeU32(file, cues);
            for (std::uint32_t i = 0; i < cues && ok; ++i) {
                const auto frame = static_cast<std::uint32_t>(std::llround(double(markers->points[i]) * frames));
                ok = writeU32(file, i + 1) && writeU32(file, frame) && writeBytes(file, "data", 4u)
                    && writeU32(file, 0) && writeU32(file, 0) && writeU32(file, frame);
            }
        }
        const bool closed = s3g_thru_storage::closeFile(file,temporaryPath,ok);
        // Flush sample data before publishing a name that metadata can reference.
        // link publishes a new archived take without replacing an existing one.
        const bool published = ok && closed && (preserveExisting
            ? s3g_thru_storage::link(temporaryPath,path) : s3g_thru_storage::rename(temporaryPath,path));
        if (collision) *collision = !published && ok && closed && preserveExisting && errno == EEXIST;
        if (published && preserveExisting) std::remove(temporaryPath);
        if(published&&!s3g_thru_storage::syncParent(path)) {
            // This take has never been referenced. A failed publication must
            // not be reported as Saved, nor reused as a later mutable temp.
            if(preserveExisting){std::remove(path);s3g_thru_storage::syncParent(path);}
            return false;
        }
        if (!published) {
            std::remove(temporaryPath);
            return false;
        }
        return true;
    }

    bool writeLaneFile(std::size_t lane)
    {
        if(composerSkipFallbackWrites)return true;
        char leaf[32] {};
        char temporaryLeaf[40] {};
        std::snprintf(leaf, sizeof(leaf), "thru-lane-%u.wav",
                      static_cast<unsigned>(lane + 1u));
        std::snprintf(temporaryLeaf, sizeof(temporaryLeaf), "thru-lane-%u.wav.tmp",
                      static_cast<unsigned>(lane + 1u));
        std::array<char, kPersistencePathSize> path {};
        std::array<char, kPersistencePathSize> temporary {};
        if (!persistencePath(leaf, path.data(), path.size())
            || !persistencePath(temporaryLeaf, temporary.data(), temporary.size())) {
            return false;
        }
        return writeLaneWavFile(lane, path.data(), temporary.data(), true);
    }

    bool writeClipCapture(std::size_t lane, int clipIndex)
    {
        if (lane >= kLaneCount || clipIndex < 0
            || clipIndex >= static_cast<int>(kClipSlotCount)) return false;
        ClipSlot& clip = clipSlots[static_cast<std::size_t>(clipIndex)];
        std::array<char, kPersistencePathSize> path {};
        std::array<char, kPersistencePathSize> temporary {};
        if (clip.laneSourceKinds[lane] == LaneSourceKind::capture
            && clip.laneSourcePaths[lane][0] != '\0') {
            std::snprintf(path.data(), path.size(), "%s",
                          clip.laneSourcePaths[lane].data());
        } else {
            std::uint64_t captureId = 0u;
            if (!allocateCapturePath(clipIndex, lane, "recovery",
                                     path.data(), path.size(), &captureId)) {
                return false;
            }
            std::snprintf(clip.laneSourceLabels[lane].data(),
                          clip.laneSourceLabels[lane].size(), "TAKE %010llu",
                          static_cast<unsigned long long>(captureId));
        }
        if (std::snprintf(temporary.data(), temporary.size(), "%s.tmp",
                          path.data()) >= static_cast<int>(temporary.size())) {
            return false;
        }
        if (!writeLaneWavFile(lane, path.data(), temporary.data(), false)) {
            return false;
        }
        clip.laneSourceKinds[lane] = LaneSourceKind::capture;
        std::snprintf(clip.laneSourcePaths[lane].data(),
                      clip.laneSourcePaths[lane].size(), "%s", path.data());
        if (clipIndex == activeClip) {
            currentLaneSourceKinds[lane] = LaneSourceKind::capture;
            std::snprintf(currentLaneSourcePaths[lane].data(),
                          currentLaneSourcePaths[lane].size(), "%s", path.data());
            laneSourceLabels[lane] = clip.laneSourceLabels[lane];
        }
        return true;
    }

    bool readLaneFile(std::size_t lane)
    {
        if (lane >= kLaneCount) return false;
        char leaf[32] {};
        std::snprintf(leaf, sizeof(leaf), "thru-lane-%u.wav",
                      static_cast<unsigned>(lane + 1u));
        std::array<char, kPersistencePathSize> path {};
        if (!persistencePath(leaf, path.data(), path.size())) return false;
        std::FILE* file = std::fopen(path.data(), "rb");
        if (!file) return false;

        char id[4] {};
        std::uint32_t riffSize = 0u;
        bool ok = std::fread(id, 1u, 4u, file) == 4u
            && std::memcmp(id, "RIFF", 4u) == 0
            && readU32(file, riffSize)
            && std::fread(id, 1u, 4u, file) == 4u
            && std::memcmp(id, "WAVE", 4u) == 0;
        (void)riffSize;
        std::uint16_t format = 0u;
        std::uint16_t channels = 0u;
        std::uint16_t bits = 0u;
        std::uint16_t blockAlign = 0u;
        std::uint32_t rate = 0u;
        std::uint32_t dataBytes = 0u;
        long dataOffset = -1l;
        bool haveFormat = false;
        while (ok && std::fread(id, 1u, 4u, file) == 4u) {
            std::uint32_t chunkSize = 0u;
            if (!readU32(file, chunkSize)) { ok = false; break; }
            const long chunkStart = std::ftell(file);
            if (chunkStart < 0l) { ok = false; break; }
            if (std::memcmp(id, "fmt ", 4u) == 0 && chunkSize >= 16u) {
                std::uint32_t byteRate = 0u;
                ok = readU16(file, format) && readU16(file, channels)
                    && readU32(file, rate) && readU32(file, byteRate)
                    && readU16(file, blockAlign) && readU16(file, bits);
                (void)byteRate;
                haveFormat = ok;
            } else if (std::memcmp(id, "data", 4u) == 0) {
                dataOffset = chunkStart;
                dataBytes = chunkSize;
            }
            const long next = chunkStart + static_cast<long>(chunkSize + (chunkSize & 1u));
            if (ok && std::fseek(file, next, SEEK_SET) != 0) ok = false;
            if (haveFormat && dataOffset >= 0l) break;
        }
        const std::size_t frames = blockAlign == 0u ? 0u : dataBytes / blockAlign;
        ok = ok && haveFormat && dataOffset >= 0l && format == 3u
            && channels == 2u && bits == 32u && blockAlign == 8u
            && rate >= 8000u && rate <= 192000u
            && frames != 0u && frames <= laneCapacityFrames
            && std::fseek(file, dataOffset, SEEK_SET) == 0;

        float* left = engine.writableLane(lane, 0u);
        float* right = engine.writableLane(lane, 1u);
        std::array<float, kWavIoFrames * 2u> interleaved {};
        for (std::size_t offset = 0u; ok && offset < frames; offset += kWavIoFrames) {
            const std::size_t count = std::min(kWavIoFrames, frames - offset);
            ok = std::fread(interleaved.data(), sizeof(float), count * 2u, file)
                == count * 2u;
            for (std::size_t frame = 0u; ok && frame < count; ++frame) {
                const float l = interleaved[frame * 2u];
                const float r = interleaved[frame * 2u + 1u];
                left[offset + frame] = std::isfinite(l) ? clampValue(l, -1.0f, 1.0f) : 0.0f;
                right[offset + frame] = std::isfinite(r) ? clampValue(r, -1.0f, 1.0f) : 0.0f;
            }
        }
        std::fclose(file);
        if (!ok || !engine.adoptLane(lane, frames, static_cast<float>(rate))) return false;
        RegionMap regions;
        analyzeRegions(left, right, frames, static_cast<float>(rate), regions);
        installRegionMap(lane, regions);
        analyzeWaveform(left, right, frames,
                        waveMinimum[lane], waveMaximum[lane]);
        waveDirtyMask &= ~(1u << lane);
        waveTextDirty = true;
        std::snprintf(laneSourceLabels[lane].data(), laneSourceLabels[lane].size(),
                      "SAVED");
        return true;
    }

    void reconcileRestoredClipSources()
    {
        if (activeClip < 0
            || activeClip >= static_cast<int>(clipSlots.size())) return;
        const ClipSlot& clip = clipSlots[static_cast<std::size_t>(activeClip)];
        for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
            if (!engine.laneLoaded(lane)
                || clip.laneSourcePaths[lane][0] == '\0') continue;
            currentLaneSourcePaths[lane] = clip.laneSourcePaths[lane];
            if (clip.laneSourceLabels[lane][0] != '\0') {
                laneSourceLabels[lane] = clip.laneSourceLabels[lane];
            }
        }
        queueClipSources(activeClip);
    }

    bool readStateTextFromPath(
        const char* path,
        std::array<char, kStateTextSize>& text) const
    {
        if (!path) return false;
        std::FILE* file = std::fopen(path, "rb");
        if (!file) return false;
        const std::size_t length = std::fread(
            text.data(), 1u, text.size() - 1u, file);
        const bool complete = std::feof(file) != 0;
        std::fclose(file);
        if (!complete || length == 0u) return false;
        text[length] = '\0';
        return true;
    }

    bool stateFileGeneration(const char* path, std::uint64_t& generation) const
    {
        // File serialization runs off audio; keep large names/state buffers
        // off pthread stacks (macOS workers have a smaller default stack).
        auto storage=std::unique_ptr<std::array<char,kStateTextSize>>(new(std::nothrow) std::array<char,kStateTextSize>{});
        if(!storage)return false;
        auto& text=*storage;
        float version = 0.0f;
        float complete = 0.0f;
        return readStateTextFromPath(path, text)
            && jsonNumber(text.data(), "version", version)
            && (static_cast<int>(version) == 6
                || static_cast<int>(version) == 7
                || static_cast<int>(version) == 8
                || static_cast<int>(version) == 9
                || static_cast<int>(version) == 10
                || static_cast<int>(version) == 11
                || static_cast<int>(version) == 12
                || static_cast<int>(version) == 13
                || static_cast<int>(version) == 14
                || static_cast<int>(version) == 15 || static_cast<int>(version) == 16
                || static_cast<int>(version) == 17 || static_cast<int>(version) == 18
                || static_cast<int>(version) == 19)
            && jsonNumber(text.data(), "complete", complete)
            && static_cast<int>(complete) == 1
            && jsonUnsigned64(text.data(), "generation", generation)
            && generation != 0u;
    }

    bool readStateFileFromPath(const char* path)
    {
        // File serialization runs off audio; keep large names/state buffers
        // off pthread stacks (macOS workers have a smaller default stack).
        auto storage=std::unique_ptr<std::array<char,kStateTextSize>>(new(std::nothrow) std::array<char,kStateTextSize>{});
        if(!storage)return false;
        auto& text=*storage;
        if (!readStateTextFromPath(path, text)) return false;
        return restoreState(text.data());
    }

    void loadPersistentState()
    {
        if(!persistenceEnabled||projectLoadBlocked)return;
        bool existing=false;for(const char* leaf:{"thru-state.json","thru-clips.bin","thru-state.json.bak","thru-clips.bin.bak"}){std::array<char,kPersistencePathSize> path{};struct stat st{};if(persistencePath(leaf,path.data(),path.size())&&lstat(path.data(),&st)==0){existing=true;std::uint64_t generation=0;const bool state=std::strstr(leaf,"state")!=nullptr;if(state?stateFileGeneration(path.data(),generation):clipFileGeneration(path.data(),generation))observePersistenceGeneration(generation);}}
        auto image=std::make_unique<PersistenceSnapshot>();
        if(existing){
            if(!validateNamedProject(moduleDirectory.data(),*image,false,!projectPreferRelocatedPrimary)){
                projectLoadBlocked=true;projectNote("RECOVERY NEEDED");setError("Project invalid; saved files protected");return;
            }
            if(!restoreState(image->json.data())){projectLoadBlocked=true;projectNote("RECOVERY NEEDED");return;}
            clipSlots=image->clips;chainBanks=image->banks;chainBankIndex=image->chainBank;chainPlayBank=image->chainPlayBank;chainPosition=image->chainPosition;chainEditSlot=image->chainEdit;
            tempoBpm=image->tempo;tempoSwing=image->swing;launchQuantize=image->quantize;grainVoiceLimit=image->grainLimit;persistenceGeneration=image->generation;observePersistenceGeneration(image->generation);
            if(!rebaseImportedProjectSources(clipSlots,projectRecoveredRelativePaths)){projectLoadBlocked=true;return;}
            clipBankInitialized=true;activateStoredClip(image->active);persistenceRestored=true;projectTitle=image->state.projectTitle;
        }
        for(std::size_t lane=0;lane<kLaneCount;++lane)if(readLaneFile(lane))persistenceRestored=true;
        bankSlots=clipSlots[activeClip].bankSlots;reconcileRestoredClipSources();recoverNaming();
    }

    bool savePersistentState()
    {
        finishBankCapture();
        const bool discardBrowserPreview=composerOwned.load(std::memory_order_acquire);
        stopBackgroundWork();
        composerRollbackOffline();
        // The original bank was durable before browser ownership. In-memory
        // audio can still be the audition bank when teardown stops its loader;
        // never overwrite the original fallback WAVs with that temporary audio.
        if(discardBrowserPreview)return true;
        for(int i=0;i<70&&(namingJob.load()==4||namingJob.load()==5);++i)serviceNaming();
        if(projectImportInstalled.load(std::memory_order_acquire)||projectApplying)return true;
        if (!persistenceEnabled||projectLoadBlocked) return false;
        if (audioRecording()) finishRecording();
        if(partCapturePublishing) {wavesetWorker.stop();finalizePartCaptureOffline();}
        if (clipRecording) finishClipRecording();
        // The worker is joined. Give retained Bank audio one final attempt,
        // regardless of its render-clock retry deadline, before metadata.
        const bool bankSaved=finishBankCaptureOffline();
        bool ok = !customDirty||writeCustomMidiFile(customMaps);
        if(ok)customDirty=false;
        for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
            if ((pendingCaptureSaveMask & (1u << lane)) == 0u) continue;
            const int owner = pendingCaptureClips[lane];
            const bool captureSaved = writeClipCapture(lane, owner);
            ok = captureSaved && ok;
            if (captureSaved) {
                pendingCaptureSaveMask &= ~(1u << lane);
                pendingCaptureClips[lane] = -1;
            }
        }
        ok = writeMetadataFiles() && ok;
        for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
            ok = writeLaneFile(lane) && ok;
        }
        ok=bankSaved&&ok;
        if(ok&&namingJob.load()==1){
            namingGeneration=reservePersistenceGeneration();namingJob.store(2,std::memory_order_release);processNamingJob();
            for(int i=0;i<70&&namingBusy();++i)serviceNaming();
            ok=namingSuccess&&writeMetadataFiles();
        }
        if (!ok && g_host && g_host->log) {
            g_host->log("s3g Thru could not save all persistent state");
        }
        if(ok&&!projectLoadBlocked){try{projectSnapshotFailed.store(!snapshotProject(moduleDirectory.data(),true));}catch(...){projectSnapshotWriting=false;projectSnapshotFailed.store(true);}}
        return ok && bankJob.load(std::memory_order_acquire)==0;
    }

    bool restoreState(const char* json)
    {
        if(patternBusy()) {setError("Finish pattern fade before restoring state");return false;}
        if(partCaptureRecording || partCapturePublishing) {setError("Finish part capture before restoring state");return false;}
        float value = 0.0f;
        float stateVersion = 0.0f;
        std::uint64_t loadedGeneration = 0u;
        std::uint64_t loadedNextCaptureId = 1u;
        if (!jsonNumber(json, "version", stateVersion)
            || static_cast<int>(stateVersion) < 6
            || static_cast<int>(stateVersion) > 19
            || !jsonNumber(json, "complete", value)
            || static_cast<int>(value) != 1
            || !jsonUnsigned64(json, "generation", loadedGeneration)) return false;
        if(!s3g_thru_names::read(json,clipSlots,chainBanks,projectTitle,true))return false;
        patternLookahead=1;
        if(jsonNumber(json,"pattern_fade_lookahead",value))patternLookahead=clampValue(static_cast<int>(value),0,1);
        fadeLookahead.setEnabled(patternLookahead!=0,renderClockSamples.load(std::memory_order_relaxed)==0);
        patternFadeMs=0;patternCurve=0;patternTimingMode=0;patternFadeLowMs=2000;patternFadeHighMs=12000;
        if(jsonNumber(json,"pattern_fade_ms",value))patternFadeMs=clampValue(value,0.0f,kMaximumPatternFadeMs);
        if(jsonNumber(json,"pattern_fade_curve",value))patternCurve=static_cast<int>(clampValue(value,0.0f,4.0f));
        if(jsonNumber(json,"pattern_fade_mode",value))patternTimingMode=static_cast<int>(clampValue(value,0.0f,1.0f));
        if(jsonNumber(json,"pattern_fade_low_ms",value))patternFadeLowMs=std::round(clampValue(value,0.0f,kMaximumPatternFadeMs));
        if(jsonNumber(json,"pattern_fade_high_ms",value))patternFadeHighMs=std::round(clampValue(value,0.0f,kMaximumPatternFadeMs));
        if(patternFadeLowMs>patternFadeHighMs)std::swap(patternFadeLowMs,patternFadeHighMs);
        if (jsonNumber(json, "locus", value)) controls.locus = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "field", value)) controls.field = clampValue(value, 0.02f, 1.0f);
        if (jsonNumber(json, "speed", value)) controls.speed = clampValue(value, 0.05f, 4.0f);
        if (jsonNumber(json, "join", value)) controls.join = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "manual_lane", value)) controls.manualLane = clampValue(value - 1.0f, 0.0f, 3.0f);
        if (jsonNumber(json, "lane_cycles", value)) controls.laneCycles = clampValue(value, 0.125f, 16.0f);
        if (jsonNumber(json, "algorithm", value)) controls.algorithm = static_cast<Engine::PlaybackAlgorithm>(clampValue(static_cast<int>(value), 0, static_cast<int>(Engine::kPlaybackAlgorithmCount) - 1));
        if (jsonNumber(json, "sample_mode", value)) controls.sampleMode = static_cast<Engine::SampleMode>(clampValue(static_cast<int>(value), 0, static_cast<int>(Engine::kSampleModeCount) - 1));
        if (jsonNumber(json, "slice_region_mode", value)) controls.sampleRegionMode = static_cast<Engine::RegionMode>(clampValue(static_cast<int>(value), 0, static_cast<int>(Engine::kSliceRegionModeCount) - 1));
        if (jsonNumber(json, "slice_regions", value)) controls.sampleRegionCount = clampValue(value, 1.0f, 128.0f);
        if (jsonNumber(json, "pad_mode", value)) padMode = static_cast<PadMode>(clampValue(static_cast<int>(value), 0, 3));
        if (jsonNumber(json, "scale", value)) padScale = static_cast<PadScale>(
            clampValue(static_cast<int>(value), 0,
                static_cast<int>(sizeof(kScaleNames) / sizeof(kScaleNames[0])) - 1));
        if (jsonNumber(json, "lane_variation", value)) laneVariation = static_cast<LaneVariation>(clampValue(static_cast<int>(value), 0, 4));
        if (jsonNumber(json, "clip_record_mode", value)) clipRecordMode = static_cast<ClipRecordMode>(clampValue(static_cast<int>(value), 0, 1));
        previewRoute=0;
        if (jsonNumber(json,"preview_route",value)) previewRoute=static_cast<int>(clampValue(value,0.0f,1.0f));
        if (jsonNumber(json, "preview_level", value)) previewLevel = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "grain_quality", value)) {
            const int voices = clampValue(static_cast<int>(std::lround(value)), 4, 16);
            grainVoiceLimit = voices <= 4 ? 4u : (voices <= 8 ? 8u : 16u);
            controls.grainVoiceLimit = static_cast<float>(grainVoiceLimit);
        }
        if (jsonNumber(json, "launch_quantize", value)) launchQuantize =
            static_cast<LaunchQuantize>(clampValue(static_cast<int>(value), 0, 2));
        midiNoteRoute=0;midiNoteChannel=1;midiBendRange=2;midiModTarget=0;midiVelocityDepth=0;midiSyncSource=midiSyncTransport=0;sequenceSendClock=1;
        if(jsonNumber(json,"midi_note_route",value))midiNoteRoute=clampValue(static_cast<int>(value),0,1);
        if(jsonNumber(json,"midi_note_channel",value))midiNoteChannel=clampValue(static_cast<int>(value),1,4);
        if(jsonNumber(json,"midi_bend_range",value))midiBendRange=clampValue(value,0.f,24.f);
        if(jsonNumber(json,"midi_mod_target",value))midiModTarget=clampValue(static_cast<int>(value),0,2);
        if(jsonNumber(json,"midi_velocity_depth",value))midiVelocityDepth=clampValue(value*.01f,0.f,1.f);
        if(jsonNumber(json,"seq_clock_out",value))sequenceSendClock=clampValue(static_cast<int>(value),0,1);
        if(jsonNumber(json,"midi_sync_source",value))midiSyncSource=clampValue(static_cast<int>(value),0,1);
        if(jsonNumber(json,"midi_sync_transport",value))midiSyncTransport=clampValue(static_cast<int>(value),0,1);
        windInput={};
        for(int field=0;field<WindInputSettings::count;++field)
            if(jsonNumber(json,WindInputSettings::keys[field],value))windInput.set(field,value);
        resetMidiClock();clearMidiKeyState();
        if (jsonNumber(json, "midi_control_mode", value)) {
            midiControlMode=clampValue(static_cast<int>(std::lround(value)),0,6);
            // State 17 used Off=5 and NRPN+MNLT=6. Preserve the selected
            // behavior while moving Off to the final encoder position.
            if(static_cast<int>(stateVersion)<=17 && midiControlMode>=5)
                midiControlMode=midiControlMode==5?6:5;
        }
        if (jsonNumber(json, "midi_cc_channel", value))
            midiCcChannel=clampValue(static_cast<int>(std::lround(value)),1,16);
        if (jsonNumber(json, "midi_cc_base", value))
            midiCcBase=clampValue(static_cast<int>(std::lround(value)),0,120);
        if (jsonNumber(json, "midi_takeover", value))
            midiTakeover=clampValue(static_cast<int>(std::lround(value)),0,1);
        if (jsonNumber(json, "midi_control_part", value))
            midiControlPart=clampValue(static_cast<int>(std::lround(value)),0,3);
        if (jsonNumber(json, "output_gain", value)) outputGain = clampValue(value, 0.0f, 2.0f);
        if (jsonNumber(json, "polyphony_comp", value)) {
            polyphonyCompensation = value >= 0.5f;
        }
        if (jsonNumber(json, "record_gain", value)) recordGain = clampValue(value, 0.0f, 4.0f);
        if (jsonNumber(json, "amp_attack", value)) controls.ampAttackMs = clampValue(value, 0.0f, 10000.0f);
        if (jsonNumber(json, "amp_decay", value)) controls.ampDecayMs = clampValue(value, 0.0f, 10000.0f);
        if (jsonNumber(json, "amp_sustain", value)) controls.ampSustain = clampValue(value / 100.0f, 0.0f, 1.0f);
        if (jsonNumber(json, "amp_release", value)) controls.ampReleaseMs = clampValue(value, 0.0f, 20000.0f);
        if (jsonNumber(json, "pressure_mode", value)) pressureMode = clampValue(static_cast<int>(value), 0, 4);
        if (jsonNumber(json, "hold_release_ms", value)) {
            setHoldReleaseMs(clampValue(static_cast<int>(std::lround(value)),
                                        0, 60000));
        }
        if (jsonNumber(json, "root_note", value)) rootNote = clampValue(static_cast<int>(value), 24, 96);
        if (jsonNumber(json, "pad_octave", value)) padOctave = clampValue(static_cast<int>(value), -3, 3);
        if (jsonNumber(json, "record_lane", value) && !audioRecording()) selectedLane = static_cast<std::size_t>(clampValue(static_cast<int>(value), 1, 4) - 1);
        if (jsonNumber(json, "record_source", value) && !audioRecording() && !partCapturePublishing) recordSource = clampValue(static_cast<int>(value), 0, 5);
        if (jsonNumber(json, "motion_mode", value)) controls.motion = static_cast<Engine::MotionMode>(clampValue(static_cast<int>(value), 0, 7));
        if (jsonNumber(json, "motion_sound", value)) controls.motionSound = static_cast<Engine::MotionSound>(clampValue(static_cast<int>(value), 0, static_cast<int>(Engine::kMotionSoundCount) - 1));
        if (jsonNumber(json, "motion_rate", value)) controls.motionSoundRateHz = clampValue(value, 0.25f, 20.0f);
        if (jsonNumber(json, "motion_rate_basis", value)) controls.motionRateBasis = static_cast<Engine::MotionRateBasis>(clampValue(static_cast<int>(value), 0, 1));
        if (jsonNumber(json, "motion_path_rate", value)) controls.motionPathRate = clampValue(value, 0.01f, 80.0f);
        if (jsonNumber(json, "motion_step", value)) controls.motionStep = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "motion_seed", value)) controls.motionSeed = clampValue(value, 1.0f, 9999.0f);
        if (jsonNumber(json, "lanes_mode", value)) controls.lanes = static_cast<Engine::LanesMode>(clampValue(static_cast<int>(value), 0, 2));
        if (jsonNumber(json, "lane_path", value)) controls.lanePath = static_cast<Engine::LanePath>(clampValue(static_cast<int>(value), 0, 8));
        if (jsonNumber(json, "lanes_stretch", value)) controls.lanesStretch = value >= 0.5f;
        if (jsonNumber(json, "stretch_ratio", value)) controls.lanesStretchRatio = clampValue(value, 0.25f, 4.0f);
        if (jsonNumber(json, "lane_1_gain", value)) controls.laneGains[0u] = clampValue(value, 0.0f, 2.0f);
        if (jsonNumber(json, "lane_2_gain", value)) controls.laneGains[1u] = clampValue(value, 0.0f, 2.0f);
        if (jsonNumber(json, "lane_3_gain", value)) controls.laneGains[2u] = clampValue(value, 0.0f, 2.0f);
        if (jsonNumber(json, "lane_4_gain", value)) controls.laneGains[3u] = clampValue(value, 0.0f, 2.0f);
        if (jsonNumber(json, "grain_mode", value)) controls.grains = static_cast<Engine::GrainMode>(clampValue(static_cast<int>(value), 0, 3));
        if (jsonNumber(json, "grain_size", value)) controls.grainSizeMs = clampValue(value, 8.0f, 1000.0f);
        if (jsonNumber(json, "grain_density", value)) controls.grainDensityHz = clampValue(value, 1.0f, 96.0f);
        if (jsonNumber(json, "grain_pitch", value)) controls.grainPitch = clampValue(value, 0.25f, 4.0f);
        if (jsonNumber(json, "grain_window", value)) controls.grainWindow = static_cast<Engine::GrainWindow>(clampValue(static_cast<int>(value), 0, 5));
        if (jsonNumber(json, "grain_spread", value)) controls.grainStereoSpread = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "cutups_mode", value)) controls.cutups = static_cast<Engine::CutupsMode>(clampValue(static_cast<int>(value), 0, static_cast<int>(Engine::kCutupsModeCount) - 1));
        if (jsonNumber(json, "motion_travel", value)) controls.motionTravel = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "motion_jitter", value)) controls.motionJitter = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "packet_duty", value)) controls.packetDuty = clampValue(value, 0.02f, 0.98f);
        if (jsonNumber(json, "motor_rate", value)) controls.motorRateHz = clampValue(value, 0.05f, 20.0f);
        if (jsonNumber(json, "motor_symmetry", value)) controls.motorSymmetry = clampValue(value, 0.05f, 0.95f);
        if (jsonNumber(json, "motor_shape", value)) controls.motorShape = static_cast<Engine::MotorShape>(clampValue(static_cast<int>(value), 0, static_cast<int>(Engine::kMotorShapeCount) - 1));
        if (jsonNumber(json, "segment_trigger", value)) controls.segmentTrigger = static_cast<Engine::SegmentTrigger>(clampValue(static_cast<int>(value), 0, 2));
        if (jsonNumber(json, "segment_overlap", value)) controls.segmentOverlap = static_cast<Engine::SegmentOverlap>(clampValue(static_cast<int>(value), 0, 1));
        if (jsonNumber(json, "segment_layers", value)) controls.segmentLayerLimit = clampValue(value, 1.0f, 4.0f);
        if (jsonNumber(json, "segment_rate", value)) controls.segmentRateHz = clampValue(value, 0.25f, 80.0f);
        if (jsonNumber(json, "segment_repeats", value)) controls.segmentRepeats = clampValue(value, 1.0f, 16.0f);
        if (jsonNumber(json, "segment_step", value)) controls.segmentStep = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "segment_pitch", value)) controls.segmentPitchScatter = clampValue(value, 0.0f, 12.0f);
        if (jsonNumber(json, "segment_level", value)) controls.segmentLevelVariation = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "segment_curve", value)) controls.segmentIntervalCurve = clampValue(value, -1.0f, 1.0f);
        if (jsonNumber(json, "lane_blend", value)) controls.laneBlend = static_cast<Engine::LaneBlendMode>(clampValue(static_cast<int>(value), 0, 1));
        if (jsonNumber(json, "lane_path_shape", value)) controls.lanePathShape = static_cast<Engine::LanePathShape>(clampValue(static_cast<int>(value), 0, 3));
        if (jsonNumber(json, "lane_path_offset", value)) controls.lanePathOffset = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "lane_path_skew", value)) controls.lanePathSkew = clampValue(value, 0.02f, 0.98f);
        if (jsonNumber(json, "lane_path_curve", value)) controls.lanePathCurve = clampValue(value, -1.0f, 1.0f);
        if (jsonNumber(json, "lane_slew", value)) controls.laneSlewMs = clampValue(value, 0.0f, 500.0f);
        if (jsonNumber(json, "grain_spray", value)) controls.grainSpray = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "grain_bias", value)) controls.grainBias = static_cast<Engine::GrainBias>(clampValue(static_cast<int>(value), 0, 2));
        if (jsonNumber(json, "grain_pitch_spray", value)) controls.grainPitchSpray = clampValue(value, 0.0f, 24.0f);
        if (jsonNumber(json, "grain_reverse", value)) controls.grainReverseChance = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "grain_size_variation", value)) controls.grainSizeVariation = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "grain_level_variation", value)) controls.grainLevelVariation = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "grain_timing", value)) controls.grainTiming = static_cast<Engine::GrainTiming>(clampValue(static_cast<int>(value), 0, 1));
        if (jsonNumber(json, "grain_timing_scatter", value)) controls.grainTimingScatter = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "grain_envelope_skew", value)) controls.grainEnvelopeSkew = clampValue(value, -1.0f, 1.0f);
        if (jsonNumber(json, "grain_process", value)) controls.grainProcess = static_cast<Engine::GrainProcess>(clampValue(static_cast<int>(value), 0, static_cast<int>(Engine::kGrainProcessCount) - 1));
        if (jsonNumber(json, "grain_process_amount", value)) controls.grainProcessAmount = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "grain_regions", value)) controls.grainRegionCount = clampValue(value, 1.0f, 64.0f);
        if (jsonNumber(json, "grain_advance", value)) controls.grainAdvance = static_cast<Engine::GrainAdvance>(clampValue(static_cast<int>(value), 0, 1));
        if (jsonNumber(json, "long_grain_mode", value)) controls.longGrainMode = static_cast<Engine::GrainMode>(clampValue(static_cast<int>(value), 0, 3));
        if (jsonNumber(json, "long_grain_length", value)) controls.longGrainLengthMs = clampValue(value, 250.0f, 12000.0f);
        if (jsonNumber(json, "long_grain_layers", value)) controls.longGrainLayers = clampValue(value, 1.0f, 4.0f);
        if (jsonNumber(json, "long_grain_pitch", value)) controls.longGrainPitch = clampValue(value, 0.25f, 4.0f);
        if (jsonNumber(json, "long_grain_shape", value)) controls.longGrainShape = static_cast<Engine::LongGrainShape>(clampValue(static_cast<int>(value), 0, 3));
        if (jsonNumber(json, "long_grain_edge", value)) controls.longGrainEdgeMs = clampValue(value, 5.0f, 2000.0f);
        if (jsonNumber(json, "long_grain_spread", value)) controls.longGrainSpread = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "long_grain_reverse", value)) controls.longGrainReverseChance = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "long_grain_spray", value)) controls.longGrainSpray = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "long_grain_bias", value)) controls.longGrainBias = static_cast<Engine::GrainBias>(clampValue(static_cast<int>(value), 0, 2));
        if (jsonNumber(json, "long_grain_duration_variation", value)) controls.longGrainDurationVariation = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "long_grain_pitch_spray", value)) controls.longGrainPitchSpray = clampValue(value, 0.0f, 24.0f);
        if (jsonNumber(json, "long_grain_level_variation", value)) controls.longGrainLevelVariation = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "long_grain_phase", value)) controls.longGrainPhaseSpread = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "long_grain_advance", value)) controls.longGrainAdvance = static_cast<Engine::GrainAdvance>(clampValue(static_cast<int>(value), 0, 1));
        if (jsonNumber(json, "waveset_group", value)) controls.wavesetGroup = clampValue(value, 1.0f, 32.0f);
        if (jsonNumber(json, "waveset_repeats", value)) controls.wavesetRepeats = clampValue(value, 1.0f, 16.0f);
        if (jsonNumber(json, "waveset_stride", value)) controls.wavesetStride = clampValue(value, 1.0f, 16.0f);
        if (jsonNumber(json, "waveset_advance", value)) controls.wavesetAdvance = static_cast<Engine::WavesetAdvance>(clampValue(static_cast<int>(value), 0, 2));
        if (jsonNumber(json, "waveset_direction", value)) controls.wavesetDirection = static_cast<Engine::WavesetDirection>(clampValue(static_cast<int>(value), 0, 3));
        if (jsonNumber(json, "waveset_process", value)) controls.wavesetProcess = Engine::sanitizeWavesetProcess(static_cast<Engine::WavesetProcess>(clampValue(static_cast<int>(value), 0, 11)));
        if (jsonNumber(json, "waveset_amount", value)) controls.wavesetProcessAmount = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "waveset_detail", value)) controls.wavesetDetail = static_cast<Engine::WavesetDetail>(clampValue(static_cast<int>(value), 0, 4));
        if (jsonNumber(json, "cut_clock", value)) controls.cutClock = static_cast<Engine::CutClock>(clampValue(static_cast<int>(value), 0, 1));
        if (jsonNumber(json, "cut_division", value)) controls.cutDivision = static_cast<Engine::CutDivision>(clampValue(static_cast<int>(value), 0, 5));
        if (jsonNumber(json, "cut_rate", value)) controls.cutRateHz = clampValue(value, 0.25f, 64.0f);
        if (jsonNumber(json, "cut_time_variation", value)) controls.cutTimeVariation = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "cut_gate", value)) controls.cutGate = clampValue(value, 0.05f, 1.0f);
        if (jsonNumber(json, "cut_join", value)) controls.cutJoinMs = clampValue(value, 0.0f, 100.0f);
        if (jsonNumber(json, "cut_regions", value)) controls.cutRegionCount = clampValue(value, 1.0f, 64.0f);
        if (jsonNumber(json, "cut_repeats", value)) controls.cutRepeats = clampValue(value, 1.0f, 16.0f);
        if (jsonNumber(json, "cut_reverse", value)) controls.cutReverseChance = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "cut_pitch_variation", value)) controls.cutPitchVariation = clampValue(value, 0.0f, 24.0f);
        if (jsonNumber(json, "cut_level_variation", value)) controls.cutLevelVariation = clampValue(value, 0.0f, 1.0f);
        controls.cutLaneAdvance = Engine::CutLaneAdvance::everyCut;
        if (jsonNumber(json, "cut_lane_advance", value)) controls.cutLaneAdvance = static_cast<Engine::CutLaneAdvance>(clampValue(static_cast<int>(value), 0, 6));
        if (jsonNumber(json, "cut_lane_order", value)) controls.cutLaneOrder = static_cast<Engine::CutLaneOrder>(clampValue(static_cast<int>(value), 0, 6));
        if (jsonNumber(json, "cut_poly_path", value)) controls.cutPolyPath = static_cast<Engine::CutPolyPath>(clampValue(static_cast<int>(value), 0, 3));
        if (jsonNumber(json, "cut_region_mode", value)) controls.cutRegionMode = static_cast<Engine::RegionMode>(clampValue(static_cast<int>(value), 0, 4));
        if (jsonNumber(json, "glitch_mode", value)) controls.glitchMode = static_cast<Engine::GlitchMode>(clampValue(static_cast<int>(value), 0, 4));
        if (jsonNumber(json, "glitch_clock", value)) controls.glitchClock = static_cast<Engine::CutClock>(clampValue(static_cast<int>(value), 0, 1));
        if (jsonNumber(json, "glitch_division", value)) controls.glitchDivision = static_cast<Engine::CutDivision>(clampValue(static_cast<int>(value), 0, 5));
        if (jsonNumber(json, "glitch_rate", value)) controls.glitchRateHz = clampValue(value, 0.25f, 64.0f);
        if (jsonNumber(json, "glitch_slice", value)) controls.glitchSliceMs = clampValue(value, 2.0f, 160.0f);
        if (jsonNumber(json, "glitch_repeats", value)) controls.glitchRepeats = clampValue(value, 1.0f, 16.0f);
        if (jsonNumber(json, "glitch_chance", value)) controls.glitchChance = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "glitch_mix", value)) controls.glitchMix = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "glitch_steps", value)) controls.glitchSteps = clampValue(value, 1.0f, 16.0f);
        if (jsonNumber(json, "glitch_pulses", value)) controls.glitchPulses = clampValue(value, 0.0f, 16.0f);
        if (jsonNumber(json, "glitch_rotate", value)) controls.glitchRotate = clampValue(value, 0.0f, 15.0f);
        if (jsonNumber(json, "glitch_jump", value)) controls.glitchJumpMs = clampValue(value, 0.0f, 160.0f);
        if (jsonNumber(json, "glitch_pitch", value)) controls.glitchPitch = clampValue(value, 0.0f, 24.0f);
        if (jsonNumber(json, "glitch_reverse", value)) controls.glitchReverseChance = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "glitch_decay", value)) controls.glitchDecay = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "glitch_seed", value)) controls.glitchSeed = clampValue(value, 1.0f, 9999.0f);
        if (jsonNumber(json, "effect_reverb_algo", value)) controls.effectReverbAlgorithm = clampValue(static_cast<int>(std::lround(value)), 0, 1);
        if (jsonNumber(json, "effect_reverb_decay", value)) controls.effectReverbDecay = clampValue(value, 0.2f, 20.0f);
        if (jsonNumber(json, "effect_reverb_pre", value)) controls.effectReverbPre = clampValue(value, 0.0f, 200.0f);
        if (jsonNumber(json, "effect_reverb_damp", value)) controls.effectReverbDamp = clampValue(value, 500.0f, 18000.0f);
        if (jsonNumber(json, "effect_reverb_diff", value)) controls.effectReverbDiff = clampValue(value / 100.0f, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_reverb_mod", value)) controls.effectReverbMod = clampValue(value / 100.0f, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_reverb_width", value)) controls.effectReverbWidth = clampValue(value / 100.0f, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_reverb_mix", value)) controls.effectReverbMix = clampValue(value / 100.0f, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_order", value)) controls.effectOrder = clampValue(static_cast<int>(std::lround(value)), 0, 719);
        if (jsonNumber(json, "effect_tone", value)) controls.effectTone = clampValue(value, -1.0f, 1.0f);
        if (jsonNumber(json, "effect_drive", value)) controls.effectDrive = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_bits", value)) controls.effectBits = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_rate", value)) controls.effectRate = clampValue(value, 1.0f, 16.0f);
        if (jsonNumber(json, "effect_delay", value)) controls.effectDelayMs = clampValue(value, 1.0f, 750.0f);
        if (jsonNumber(json, "effect_feedback", value)) controls.effectFeedback = clampValue(value, 0.0f, 0.9f);
        if (jsonNumber(json, "effect_width", value)) controls.effectWidth = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_mix", value)) controls.effectMix = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_cross_pan", value)) controls.effectCrossPan = clampValue(value, -1.0f, 1.0f);
        if (jsonNumber(json, "effect_rotary_rate", value)) controls.effectRotaryRateHz = clampValue(value, 0.0f, 8.0f);
        if (jsonNumber(json, "effect_rotary_depth", value)) controls.effectRotaryDepth = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_rotary_mix", value)) controls.effectRotaryMix = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_rotary_ramp", value)) controls.effectRotaryRampMs = clampValue(value, 50.0f, 8000.0f);
        if (jsonNumber(json, "effect_rotary_balance", value)) controls.effectRotaryBalance = clampValue(value, -1.0f, 1.0f);
        if (jsonNumber(json, "effect_rotary_crossover", value)) controls.effectRotaryCrossoverHz = clampValue(value, 250.0f, 2000.0f);
        if (jsonNumber(json, "effect_rotary_spread", value)) controls.effectRotarySpread = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_tape_format", value)) controls.effectTapeFormat = clampValue(static_cast<int>(std::lround(value)), 0, 4);
        if (jsonNumber(json, "effect_tape_drive", value)) controls.effectTapeDrive = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_tape_wow_rate", value)) controls.effectTapeWowRateHz = clampValue(value, 0.05f, 3.0f);
        if (jsonNumber(json, "effect_tape_wow_depth", value)) controls.effectTapeWowDepth = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_tape_flutter_rate", value)) controls.effectTapeFlutterRateHz = clampValue(value, 3.0f, 18.0f);
        if (jsonNumber(json, "effect_tape_flutter_depth", value)) controls.effectTapeFlutterDepth = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_tape_hiss", value)) controls.effectTapeHissDb = clampValue(value, -84.0f, -54.0f);
        if (jsonNumber(json, "effect_tape_mix", value)) controls.effectTapeMix = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_tape_age", value)) controls.effectTapeAge = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "effect_tape_crinkle", value)) controls.effectTapeCrinkle = clampValue(value, 0.0f, 1.0f);
        const bool restoredTapeMechanics
            = jsonNumber(json, "effect_tape_mechanics", value);
        if (restoredTapeMechanics) {
            controls.effectTapeMechanics = clampValue(value, 0.0f, 1.0f);
        } else if (static_cast<int>(stateVersion) <= 10) {
            controls.effectTapeMechanics = clampValue(std::max(
                controls.effectTapeWowDepth,
                controls.effectTapeFlutterDepth), 0.0f, 1.0f);
        }
        if (jsonNumber(json, "effect_tape_inertia", value)) controls.effectTapeInertia = clampValue(value, 0.0f, 1.0f);
        if (jsonNumber(json, "tempo_bpm", value)) {
            tempoBpm = clampValue(value, 1.0f, 999.0f);
        }
        if (jsonNumber(json, "tempo_swing", value)) {
            tempoSwing = clampValue(value / 100.0f, 0.5f, 0.75f);
        }
        if (jsonNumber(json, "chain_enabled", value)) chainEnabled = value >= 0.5f;
        if (jsonUnsigned64(json, "next_capture_id", loadedNextCaptureId)) {
            nextCaptureId = std::max<std::uint64_t>(1u, loadedNextCaptureId);
        }
        const bool previousSplit = splitEnabled, previousShared = sharedDual, previousQuad=quadMode;
        if(!restorePulsarSeedsJson(json))return false;
        if(!restoreSplitJson(json))return false;
        if(!restoreTableJson(json)||!restoreScannedJson(json)||!restoreScannedHitJson(json)||!restoreScannedAmpJson(json)||!restoreFmJson(json)||!restoreFmExtraJson(json)||!restoreNoiseJson(json)||!restoreResonJson(json)||!restorePartialsJson(json)||!restoreLowformJson(json)||!restoreBoreJson(json))return false;
        if(!restoreLayersJson(json))return false;
        sequenceLive.active=jsonNumber(json,"sequence_mode",value)&&value>=.5f;
        if(sequenceMode()&&(!splitEnabled||!quadMode||layersLive.active||bankMode))return false;
        resetSequenceClock();
        bool repairedE16ZeroSweep=false;
        if(static_cast<int>(stateVersion)<=18) {
            const auto repair=[&](Engine::Controls& c) {
                const auto near=[](float a,float b) {return std::abs(a-b)<0.0001f;};
                if(!near(c.locus,0.0f) || !near(c.field,0.02f)
                    || !near(c.speed,0.05f) || !near(c.laneCycles,0.125f)
                    || !near(c.join,0.0f))return false;
                c.locus=0.5f;c.field=1.0f;c.speed=1.0f;c.manualLane=0.0f;
                c.laneCycles=1.0f;c.join=1.0f;
                return true;
            };
            if(splitEnabled) {
                for(int part=0;part<4;++part) {
                    if(!repair(splitParts[static_cast<std::size_t>(part)].controls))continue;
                    repairedE16ZeroSweep=true;
                    const auto level=partLevelParameter(part);
                    if(lockedValue(controls,outputGain,level)<=0.0001f)
                        applyLockedValue(controls,outputGain,level,1.0f);
                }
                if(repairedE16ZeroSweep)loadPartEditor(splitFocus);
            } else if(repair(controls)) {
                repairedE16ZeroSweep=true;
                if(outputGain<=0.0001f)outputGain=1.0f;
            }
        }
        if ((previousSplit != splitEnabled || previousShared != sharedDual || previousQuad!=quadMode) && voices[0].engine.prepared()) refreshPlaybackVoices();
        for(auto& source:midiCcPickups)for(auto& pickup:source)pickup={};
        persistenceGeneration = loadedGeneration;
        observePersistenceGeneration(loadedGeneration);
        if(!readControlLfoJson(json)||!readSourceJson(json))return false;
        if(repairedE16ZeroSweep)markPersistentStateDirty();
        // Older host/control snapshots omit labels; they must not erase the
        // project's independently saved clip and Bank names.
        if(std::strstr(json,"\"names_v1\"")){
            s3g_thru_names::read(json,clipSlots,chainBanks,projectTitle);loadedNamesJson=json;
        }
        return true;
    }
};

void recordMaximum(std::atomic<std::uint64_t>& maximum, std::uint64_t value)
{
    auto previous = maximum.load(std::memory_order_relaxed);
    while (value > previous && !maximum.compare_exchange_weak(previous, value,
        std::memory_order_relaxed, std::memory_order_relaxed)) {}
}

struct CallbackWorkTimer {
    ThruInstance& instance;
    bool query;
    timespec before {};
    CallbackWorkTimer(ThruInstance& target, bool isQuery) : instance(target), query(isQuery)
    { clock_gettime(CLOCK_MONOTONIC, &before); }
    ~CallbackWorkTimer()
    {
        timespec after {}; clock_gettime(CLOCK_MONOTONIC, &after);
        const auto nanos = static_cast<std::uint64_t>(
            (after.tv_sec - before.tv_sec) * 1000000000ll + after.tv_nsec - before.tv_nsec);
        recordMaximum(query ? instance.maximumQueryMicros : instance.maximumControlMicros,
            (nanos + 999u) / 1000u);
        instance.pendingCallbackNanos.fetch_add(nanos, std::memory_order_relaxed);
    }
};

void* createInstance(const char* moduleDir, const char*)
{
    std::unique_ptr<ThruInstance> instance(new (std::nothrow) ThruInstance());
    if (!instance) {
        if (g_host && g_host->log) g_host->log("s3g Thru instance allocation failed");
        return nullptr;
    }
    if (!instance->prepare(moduleDir)) {
        if (g_host && g_host->log) g_host->log(instance->lastError.data());
        return nullptr;
    }
    if (g_host && g_host->log) g_host->log("s3g Thru instance created");
    return instance.release();
}

void destroyInstance(void* opaque)
{
    auto* instance = static_cast<ThruInstance*>(opaque);
    if (!instance) return;
    instance->stopSynth();
    instance->finishBankCapture();
    instance->stopPatternFades();
    instance->stopSampleWorker();
    instance->savePersistentState();
    delete instance;
}

void setParam(void* opaque, const char* key, const char* value);
int getParamValue(void* opaque, const char* key, char* buffer, int bufferLength);
#include "thru_midi.inc"
#include "thru_composer_workspace_edit.inc"
#include "thru_composer_edit.inc"
#include "thru_midi_custom_route.inc"
#include "thru_page_actions.inc"

void dispatchMidi(void* opaque, const uint8_t* message, int length, int source, bool fromInbox)
{
    auto* instance = static_cast<ThruInstance*>(opaque);
    if (!instance || !message || length < 1) return;
    if(instance->projectLocked())return;
    if(message[0]>=0xf8){instance->handleMidiRealtime(message[0],source);return;}
    if(message[0]<0x80||message[0]>=0xf0)return;
    const int required=(message[0]&0xf0)==0xc0||(message[0]&0xf0)==0xd0?2:3;
    if(length<required)return;
    for(int i=1;i<required;++i)if(message[i]&0x80)return;
    const int type = message[0] & 0xf0;
    const int note = message[1] & 0x7f;
    const int value = length>=3?message[2]&0x7f:0;
    if(instance->composerOwned.load(std::memory_order_acquire)){
        const bool playing=instance->composerPhase.load()==ThruInstance::composerActive;
        bool audition=playing&&!instance->sequenceMode()&&type==0x90&&value>0;
        if(audition&&instance->bankMode){const int pad=note-kFirstPadNote;if(source==MOVE_MIDI_SOURCE_INTERNAL&&pad>=0&&pad<32&&pad%8>=4)audition=instance->bankSlots[(pad/8)*4+pad%4].path[0]&&!instance->deleteHeld;else if(source!=MOVE_MIDI_SOURCE_INTERNAL)audition=false;}
        if(!audition&&type!=0x80&&!(type==0x90&&value==0)&&!(type==0xb0&&(note==120||note==123||(note==64&&value<64))))return;
    }
    if(instance->namingOpen&&source==MOVE_MIDI_SOURCE_INTERNAL){
        if(note>=kFirstPadNote&&note<=kLastPadNote&&(type==0x90||type==0x80||type==0xa0)){if(type==0x80||(type==0x90&&value==0))instance->padNoteOff(note);return;}
        if(type==0xb0&&note==52)return;
    }
    if(instance->synthOpened&&source==MOVE_MIDI_SOURCE_INTERNAL){
        if(note>=kFirstPadNote&&note<=kLastPadNote&&(type==0x90||type==0x80||type==0xa0)){
            if(type==0x80||(type==0x90&&value==0))instance->padNoteOff(note);
            return;
        }
        if(type==0xb0&&note==52)return;
    }
    if(!fromInbox&&source==MOVE_MIDI_SOURCE_EXTERNAL&&instance->midiInboxAvailable()
        &&(ThruInstance::midiInboxMessage(message[0],note)||(instance->windMidiCc(message[0],note,source)||instance->boreMidiCc(message[0],note,source))))return;
    if((instance->windMidiCc(message[0],note,source)||instance->boreMidiCc(message[0],note,source))){
        instance->postPatternCommand(5,message[0]|(note<<8)|(value<<16),source);
        instance->handleNoteMidi(message,length,source);
        return;
    }
    if(source!=MOVE_MIDI_SOURCE_INTERNAL&&type==0xb0
        &&handleCustomMidiCc(*instance,(message[0]&15)+1,note,value,source))return;
    if(handleE16RemoteMidi(*instance,message,length,source))return;
    if(source!=MOVE_MIDI_SOURCE_INTERNAL && midiModeAllowsNrpn(*instance)
        && (type==0x90 || type==0x80)
        && (((message[0]&15)>=4 && (message[0]&15)<=7) || (message[0]&15)==15)) {
        if(type==0x90 && value>0)
            applyMidiSceneNote(*instance,(message[0]&15)+1,note);
        return;
    }
    if(source!=MOVE_MIDI_SOURCE_INTERNAL&&((message[0]&15)<4)) {
        const bool off=type==0x80||(type==0x90&&value==0);
        if(off||type==0xa0||type==0xd0||type==0xe0||(type==0xb0&&(note==1||note==64||note==120||note==121||note==123)))
            instance->postPatternCommand(5,message[0]|(note<<8)|(value<<16),source);
    }
    if(instance->handleNoteMidi(message,length,source))return;
    if(source!=MOVE_MIDI_SOURCE_INTERNAL && type==0xb0) {
        const int channel=(message[0]&15)+1;
        if(handleE16NativeResetCc(*instance,channel,note,value))return;
        if(midiModeAllowsNrpn(*instance) && note!=120 && note!=123
            && ((channel>=5 && channel<=8) || channel==16)) {
            auto& decoder=instance->midiDecoders[source==MOVE_MIDI_SOURCE_HOST?1:0][message[0]&15];
            if(decoder.cc(note,value,[&](int id,int raw){applyNrpn(*instance,channel,id,raw,source);}))return;
        }
        if(handleMonolitCc(*instance,channel,note,value,source))return;
        if(handleGenericCc(*instance,channel,note,value,source))return;
    }
    instance->midiPart = (message[0]&0x0f)<instance->partCount()?(message[0]&0x0f):0;
    const bool hardwarePad = source == MOVE_MIDI_SOURCE_INTERNAL
        && note >= kFirstPadNote && note <= kLastPadNote;
    if (source == MOVE_MIDI_SOURCE_INTERNAL
        && (type == 0x90 || type == 0x80) && !hardwarePad) {
        return;
    }
    if (type == 0x90 && value != 0) {
        if (hardwarePad) instance->padNoteOn(note, value);
        else instance->noteOn(note, value);
    } else if (type == 0x80 || (type == 0x90 && value == 0)) {
        if (hardwarePad) instance->padNoteOff(note);
        else instance->noteOff(note);
    } else if (type == 0xa0) {
        if(source==MOVE_MIDI_SOURCE_INTERNAL && instance->performancePadPressure(note-68,value)) return;
        if(source==MOVE_MIDI_SOURCE_INTERNAL && instance->layersPadPressure(note-68,value))return;
        if(source==MOVE_MIDI_SOURCE_INTERNAL && hardwarePad && instance->materialPadPressure(note-kFirstPadNote,value))return;
        int pressureNote = note;
        int sourcePad = -1;
        if (source == MOVE_MIDI_SOURCE_INTERNAL && hardwarePad) {
            const int index = note - kFirstPadNote;
            if (value == 0
                && instance->latchedPadNotes[static_cast<std::size_t>(index)] >= 0) {
                return;
            }
            pressureNote = instance->padMappedNotes[static_cast<std::size_t>(index)];
            sourcePad = index;
        }
        if (pressureNote >= 0) instance->aftertouch(pressureNote, value, sourcePad);
    } else if (type == 0xb0) {
        if(source==MOVE_MIDI_SOURCE_INTERNAL && note==52) {
            if(value>0) instance->beginPerformanceCapture();
            else {instance->postPatternCommand(4);instance->cancelPerformanceGestures();}
            return;
        }
        if(source==MOVE_MIDI_SOURCE_INTERNAL && note==49) {
            instance->shiftHeld=value>0;
            if(value>0)instance->cancelPerformanceGestures();
        }
        if(source==MOVE_MIDI_SOURCE_INTERNAL && note==kDeleteControlChange)instance->setDeleteHeld(value>0);
        if(source==MOVE_MIDI_SOURCE_INTERNAL && note==50 && value>0)instance->cancelPerformanceGestures();
        if (note == 120 || note == 123) {
            if(instance->splitEnabled && source != MOVE_MIDI_SOURCE_INTERNAL)instance->releaseSplitPart(instance->midiPart);
            else instance->allNotesOff();
        }
    }
}

void onMidi(void* opaque,const uint8_t* message,int length,int source)
{
    auto* instance=static_cast<ThruInstance*>(opaque);
    if(!instance||!message||length<1)return;
    CallbackWorkTimer timer(*instance,false);dispatchMidi(opaque,message,length,source,false);
}

void setParam(void* opaque, const char* key, const char* value)
{
    auto* instance = static_cast<ThruInstance*>(opaque);
    if (!instance || !key || !value) return;
    CallbackWorkTimer callbackTimer(*instance, false);
    if(!std::strcmp(key,"lfo_scope_enable")||!std::strcmp(key,"lfo_scope_select")){instance->setControlLfoParam(key,value);return;}
    if(handleComposerEdit(*instance,key,value))return;
    if(instance->setComposerParam(key,value))return;
    // Stopping preview is a transient audio action, including while file tools are busy.
    if (std::strcmp(key, "preview_stop") == 0) {
        if (isTruthy(value)) {
            instance->stopPreviewWithFade();
        }
        return;
    }

    if(instance->composerOwned.load(std::memory_order_acquire)&&std::strcmp(key,"panic")&&std::strcmp(key,"all_notes_off")&&std::strcmp(key,"render_profile_enable")&&std::strcmp(key,"shift_held")&&std::strcmp(key,"delete_held")&&!(std::strcmp(key,"clip_playing")==0&&instance->composerPhase.load()==ThruInstance::composerActive))return;
    if(instance->setNamingParam(key,value))return;
    if(instance->namingBusy()&&instance->namingFileControl(key)){instance->setError("Finish file naming first");return;}
    if(instance->setProjectParam(key,value))return;
    if(instance->projectLocked()&&std::strcmp(key,"panic")&&std::strcmp(key,"all_notes_off")&&std::strcmp(key,"shift_held")&&std::strcmp(key,"delete_held"))return;
    if(!std::strcmp(key,"page_action")){performPageAction(*instance,value);return;}
    if (!std::strcmp(key, "seq_algorithm")) {
        if (!instance->sequenceMode() || instance->sequenceSoundEditing()) return;
        const int selection = parseInteger(value, -1);
        const int midiOut = int(Engine::kPlaybackAlgorithmCount);
        if (selection < 0 || selection > midiOut) return;
        const int channel = instance->sequenceLive.tracks[instance->splitFocus].midiChannel;
        if (selection == midiOut) {
            if (!channel) instance->setSequenceMidiChannel(instance->splitFocus + 1);
            return;
        }
        if (channel) instance->setSequenceMidiChannel(0);
        key = "algorithm";
    }
    composerBeginParameterTouch(*instance,key);
    if(instance->setSequenceSoundParameter(key,value))return;
    if(instance->setSourceParam(key,value)||instance->setTableParam(key,value)||instance->setScannedParam(key,value)||instance->setFmParam(key,value)||instance->setNoiseParam(key,value)||instance->setResonParam(key,value)||instance->setPartialsParam(key,value)||instance->setLowformParam(key,value)||instance->setBoreParam(key,value))return;
    if(instance->setWarpParameter(key,value))return;
    if(instance->setControlLfoParam(key,value))return;
    if(instance->setSynthParam(key,value))return;
    if (std::strcmp(key,"clip_clear_recording")==0){if(isTruthy(value))instance->clearRecordedPerformance();return;}
    if(!std::strcmp(key,"render_profile_enable")){instance->renderProfileEnabled=isTruthy(value);instance->patternWorkerMeasure.store(instance->renderProfileEnabled,std::memory_order_release);return;}
    auto& controls = instance->controls;
    if(instance->sequenceMode()&&!instance->clipRecording){
        const auto* clip=instance->activeClipSlot();
        const int parameter=lockParameterIndex(key);
        if(parameter>=0&&!validLockParameterText(key,value))return;
        if(clip&&clip->clipPointCount)instance->replaceSequenceLockAutomation(parameter,parseEnum(value,kOnOffNames,0)!=0);
    }
    if(instance->setSequenceTypeParameter(key,value))return;
    if(instance->setSequenceGenerateParameter(key,value))return;
    if(instance->setLayersParam(key,value))return;
    if(std::strcmp(key,"delete_held")==0){instance->setDeleteHeld(isTruthy(value));return;}
    if(std::strcmp(key,"voice_mode")==0) {
        const int owner=instance->splitEnabled?instance->splitFocus:0;
        instance->heldKeys[owner]={};
        instance->clearMidiKeyState(owner);
        for(auto& voice:instance->voices)if(voice.active&&voice.part==owner&&!voice.clipOwned) {
            instance->clearPadMappingForVoice(voice);voice.held=false;instance->beginVoiceRelease(voice);
        }
        instance->voiceMode=clampValue(parseInteger(value,0),0,2);
        instance->storeFocusedPart();instance->markPersistentStateDirty();return;
    }
    if(instance->setCustomMidiParameter(key,value))return;
    if(instance->setSliceEditorParam(key,value))return;
    if(instance->setWindInputParam(key,value)||instance->setMidiNoteParam(key,value))return;
    if(instance->setBankParam(key,value))return;
    if(instance->setVoiceEngineParam(key,value))return;
    if(handleMidiControl(*instance,key,value))return;
    if(instance->setChainPerformanceParam(key,value))return;
    if(instance->setChainBankParam(key,value))return;

    if(std::strcmp(key,"pattern_fade_lookahead")==0) {instance->setPatternLookahead(clampValue(parseInteger(value,instance->patternLookahead),0,1));return;}
    if(std::strcmp(key,"pattern_fade_ms")==0) {instance->patternFadeMs=clampValue(parseFloat(value,instance->patternFadeMs),0.0f,ThruInstance::kMaximumPatternFadeMs);instance->markPersistentStateDirty();return;}
    if(std::strcmp(key,"pattern_fade_mode")==0) {instance->patternTimingMode=clampValue(parseInteger(value,instance->patternTimingMode),0,1);instance->markPersistentStateDirty();return;}
    if(std::strcmp(key,"pattern_fade_low_ms")==0) {instance->setPatternFadeLow(parseFloat(value,instance->patternFadeLowMs));instance->markPersistentStateDirty();return;}
    if(std::strcmp(key,"pattern_fade_high_ms")==0) {instance->setPatternFadeHigh(parseFloat(value,instance->patternFadeHighMs));instance->markPersistentStateDirty();return;}
    if(std::strcmp(key,"pattern_fade_curve")==0) {instance->patternCurve=clampValue(parseInteger(value,instance->patternCurve),0,4);instance->patternPlaybackCurve=instance->patternCurve;instance->markPersistentStateDirty();return;}
    if(std::strcmp(key,"pattern_fade_nudge")==0) {instance->nudgePatternPosition(parseFloat(value,0));return;}
    if(std::strcmp(key,"pattern_fade_position")==0) {instance->setPatternPosition(parseFloat(value,instance->patternPosition)*.01f);return;}
    if(std::strcmp(key,"pattern_fade_hold")==0) {instance->setPatternHeld(isTruthy(value));return;}
    if(std::strcmp(key,"pattern_fade_finish")==0) {if(isTruthy(value))instance->finishPatternFade();return;}
    if(std::strcmp(key,"stack_path_edit")==0) {
        char operation[16]{};int point=0;float amount=0;
        if(std::sscanf(value,"%15[^,],%d,%f",operation,&point,&amount)==3)
            instance->editStackPath(operation,point,amount);
        return;
    }
    if(std::strcmp(key,"performance_capture")==0) {
        if(parseFloat(value,0)>0) instance->beginPerformanceCapture();
        else {instance->postPatternCommand(4);instance->cancelPerformanceGestures();}
        return;
    }
    if(std::strcmp(key,"performance_cancel")==0) {instance->postPatternCommand(4);instance->cancelPerformanceGestures();return;}
    if (std::strcmp(key, "preview_file") != 0
        && std::strcmp(key, "maintenance") != 0
        && std::strcmp(key, "undo") != 0
        && std::strcmp(key, "performance_reset") != 0
        && std::strcmp(key, "all_notes_off") != 0
        && std::strcmp(key, "panic") != 0
        && std::strcmp(key, "shift_held") != 0
        && std::strcmp(key, "stack_scan_paused") != 0
        && std::strcmp(key, "glitch_buffer_lock") != 0
        && std::strcmp(key, "state") != 0) {
        instance->markPersistentStateDirty();
    }

    if(std::strcmp(key,"stochastic_hold_position")==0){instance->seedStochasticCapture(instance->splitEnabled?instance->splitFocus:0);controls.stochasticHoldPosition=clampValue(parseFloat(value,controls.stochasticHoldPosition),0.f,1.f);instance->captureClipParameter(static_cast<int>(LockParameter::stochasticHoldPosition));return;}
    if(std::strcmp(key,"stochastic_source_hold")==0){instance->setStochasticSourceHold(parseEnum(value,kOnOffNames,static_cast<int>(controls.stochasticSourceHold))!=0);return;}    if(std::strcmp(key,"pulsar_hold_position")==0){instance->seedPulsarCapture(instance->splitEnabled?instance->splitFocus:0);controls.pulsarHoldPosition=clampValue(parseFloat(value,controls.pulsarHoldPosition),0.f,1.f);instance->captureClipParameter(static_cast<int>(LockParameter::pulsarHoldPosition));return;}
    if(std::strcmp(key,"pulsar_source_hold")==0){instance->setPulsarSourceHold(parseEnum(value,kOnOffNames,static_cast<int>(controls.pulsarSourceHold))!=0);return;}
    if(std::strcmp(key,"formant_freeze")==0){instance->setFormantFreeze(parseEnum(value,kOnOffNames,static_cast<int>(controls.formantFreeze))!=0);return;}
    const int splitParameter = lockParameterIndex(key);
    if(splitParameter>=0 && ThruInstance::splitMixerParameter(
        static_cast<std::size_t>(splitParameter))) {
        applyLockedValue(controls,instance->outputGain,
            static_cast<std::size_t>(splitParameter),parseFloat(value,
                lockedValue(controls,instance->outputGain,
                    static_cast<std::size_t>(splitParameter))));
        instance->touchSplitMixerParameter(static_cast<std::size_t>(splitParameter));
        return;
    }
    const int engineParameter=lockParameterIndex(key);
    if(engineParameter>=static_cast<int>(kVersion19LockParameterCount)){const float parsed=std::strcmp(key,"pulsar_window")==0?static_cast<float>(parseEnum(value,kPulsarWindowNames,static_cast<int>(controls.pulsarWindow))):std::strcmp(key,"pulsar_burst")==0?static_cast<float>(parseEnum(value,kPulsarBurstNames,static_cast<int>(controls.pulsarBurst))):std::strcmp(key,"stochastic_law")==0?static_cast<float>(parseEnum(value,kStochasticLawNames,static_cast<int>(controls.stochasticLaw))):std::strcmp(key,"morph_mode")==0?static_cast<float>(parseEnum(value,kMorphModeNames,static_cast<int>(controls.morphMode))):std::strcmp(key,"prism_mode")==0?static_cast<float>(parseEnum(value,kPrismModeNames,static_cast<int>(controls.prismMode))):std::strcmp(key,"texture_region_mode")==0?static_cast<float>(parseEnum(value,kRegionModeNames,static_cast<int>(controls.textureRegionMode))):std::strcmp(key,"texture_mode")==0?static_cast<float>(parseEnum(value,kTextureModeNames,static_cast<int>(controls.textureMode))):parseFloat(value,lockedValue(controls,instance->outputGain,engineParameter));applyLockedValue(controls,instance->outputGain,engineParameter,parsed);return;}
    if (instance->setSequenceParameter(key,value))return;
    if (instance->setMaterialParameter(key,value)) return;
    if (std::strcmp(key, "split_mode") == 0) { instance->setPerformanceMode(clampValue(parseInteger(value,0),0,s3g_thru_material::mode)); return; }
    if (std::strcmp(key, "split_focus") == 0) { instance->selectSplitPart(parseInteger(value,0)); return; }
    if (std::strcmp(key, "split_copy") == 0) { instance->copySplitPart(instance->splitFocus); return; }
    if (std::strcmp(key, "part_mute") == 0 && instance->sequenceMode()) {instance->setSequenceParameter("seq_mute",value);return;}
    if (std::strcmp(key, "part_mute") == 0) {instance->setOutputMixerParameter("mix_mute",value);return;}
    if (std::strcmp(key, "state") == 0) { instance->restoreState(value); return; }
    if (std::strcmp(key, "locus") == 0) { controls.locus = clampValue(parseFloat(value, controls.locus), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "field") == 0) { controls.field = clampValue(parseFloat(value, controls.field), 0.02f, 1.0f); return; }
    if (std::strcmp(key, "speed") == 0) { controls.speed = clampValue(parseFloat(value, controls.speed), 0.05f, 4.0f); return; }
    if (std::strcmp(key, "manual_lane") == 0) { instance->setManualStackStart(parseFloat(value,controls.manualLane+1.0f)-1.0f); instance->acceptManualLaneEdit(); return; }
    if (std::strcmp(key, "lane_cycles") == 0) { controls.laneCycles = clampValue(parseFloat(value, controls.laneCycles), 0.125f, 16.0f); return; }
    if (std::strcmp(key, "stack_scan_paused") == 0) { instance->setStackScanPaused(isTruthy(value)); return; }
    if (std::strcmp(key, "glitch_buffer_lock") == 0) { instance->glitchBufferLocked = isTruthy(value); return; }
    if (std::strcmp(key, "algorithm") == 0) { const auto algorithm=static_cast<Engine::PlaybackAlgorithm>(parseEnum(value, kAlgorithmNames, static_cast<int>(controls.algorithm))); if(!instance->allowAlgorithmChange(algorithm))return; controls.algorithm = algorithm; if(instance->voiceEngineSettings.enabled){instance->ensureVoiceEngineList();instance->voiceEngineSettings.engines[std::min(instance->voiceEngineSettings.edit,instance->engineSlotCount()-1)]=static_cast<std::uint8_t>(controls.algorithm);} return; }
    if (std::strcmp(key, "sample_mode") == 0) { controls.sampleMode = static_cast<Engine::SampleMode>(parseEnum(value, kSampleModeNames, static_cast<int>(controls.sampleMode))); return; }
    if (std::strcmp(key, "slice_region_mode") == 0) { controls.sampleRegionMode = static_cast<Engine::RegionMode>(parseEnum(value, kSliceRegionModeNames, static_cast<int>(controls.sampleRegionMode))); return; }
    if (std::strcmp(key, "slice_regions") == 0) { controls.sampleRegionCount = clampValue(parseFloat(value, controls.sampleRegionCount), 1.0f, 128.0f); return; }
    if (std::strcmp(key, "pad_mode") == 0) { instance->padMode = static_cast<PadMode>(parseEnum(value, kPadModeNames, static_cast<int>(instance->padMode))); return; }
    if (std::strcmp(key, "scale") == 0) { instance->padScale = static_cast<PadScale>(parseEnum(value, kScaleNames, static_cast<int>(instance->padScale))); instance->releaseSplitPart(instance->splitFocus); return; }
    if (std::strcmp(key, "lane_variation") == 0) { instance->laneVariation = static_cast<LaneVariation>(parseEnum(value, kLaneVariationNames, static_cast<int>(instance->laneVariation))); return; }
    if (std::strcmp(key, "preview_route") == 0) { instance->previewRoute=clampValue(parseInteger(value,0),0,1); return; }
    if (std::strcmp(key, "preview_level") == 0) { instance->previewLevel = clampValue(parseFloat(value, instance->previewLevel), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "clip_rate") == 0) { if (ClipSlot* clip = instance->activeClipSlot()) clip->clipRate = clampValue(parseFloat(value, clip->clipRate), 0.25f, 4.0f); return; }
    if (std::strcmp(key, "clip_record_mode") == 0) { instance->setClipRecordMode(static_cast<ClipRecordMode>(parseEnum(value, kClipRecordModeNames, static_cast<int>(instance->clipRecordMode)))); return; }
    if (std::strcmp(key, "clip_timing") == 0) { if (ClipSlot* clip = instance->activeClipSlot()) clip->timingMode = static_cast<ClipTimingMode>(parseEnum(value, kClipTimingModeNames, static_cast<int>(clip->timingMode))); return; }
    if (std::strcmp(key, "launch_quantize") == 0) { instance->launchQuantize = static_cast<LaunchQuantize>(parseEnum(value, kLaunchQuantizeNames, static_cast<int>(instance->launchQuantize))); return; }
    if (std::strcmp(key, "clip_record") == 0) { if (isTruthy(value)) instance->toggleClipRecording(); return; }
    if (std::strcmp(key, "clip_clear") == 0) { if (isTruthy(value)) instance->clearActiveClip(); return; }
    if (std::strcmp(key, "clip_take_undo") == 0) { if (isTruthy(value)) instance->undoLastClipTake(); return; }
    if(std::strcmp(key,"clip_clipboard_copy")==0){instance->clearError();instance->copyClipToClipboard(parseInteger(value,-1));return;}
    if(std::strcmp(key,"clip_clipboard_paste")==0){instance->clearError();instance->pasteClipFromClipboard(parseInteger(value,-1));return;}
    if (std::strcmp(key, "clip_reset") == 0) { instance->resetClip(parseInteger(value, -1)); return; }
    if (std::strcmp(key, "clip_automation") == 0) { char automationKey[32] {}; if (std::sscanf(value, "%31[^,]", automationKey) == 1) instance->captureClipParameter(lockParameterIndex(automationKey)); return; }
    if (std::strcmp(key, "join") == 0) { controls.join = clampValue(parseFloat(value, controls.join), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "output_gain") == 0) { instance->outputGain = clampValue(parseFloat(value, instance->outputGain), 0.0f, 2.0f); return; }
    if (std::strcmp(key, "polyphony_comp") == 0) { instance->polyphonyCompensation = isTruthy(value); return; }
    if (std::strcmp(key, "amp_attack") == 0) { controls.ampAttackMs = clampValue(parseFloat(value, controls.ampAttackMs), 0.0f, 10000.0f); return; }
    if (std::strcmp(key, "amp_decay") == 0) { controls.ampDecayMs = clampValue(parseFloat(value, controls.ampDecayMs), 0.0f, 10000.0f); return; }
    if (std::strcmp(key, "amp_sustain") == 0) { controls.ampSustain = clampValue(parseFloat(value, controls.ampSustain * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "amp_release") == 0) { controls.ampReleaseMs = clampValue(parseFloat(value, controls.ampReleaseMs), 0.0f, 20000.0f); return; }
    if (std::strcmp(key, "pressure_mode") == 0) { instance->pressureMode = parseEnum(value, kPressureModeNames, instance->pressureMode); return; }
    if (std::strcmp(key, "hold_release_ms") == 0) { instance->setHoldReleaseMs(parseInteger(value, instance->holdReleaseMs)); return; }
    if (std::strcmp(key, "shift_held") == 0) { instance->shiftHeld = isTruthy(value); return; }
    if (std::strcmp(key, "root_note") == 0) { instance->rootNote = clampValue(parseInteger(value, instance->rootNote), 24, 96); return; }
    if (std::strcmp(key, "pad_octave") == 0) { instance->padOctave = clampValue(parseInteger(value, instance->padOctave), -3, 3); return; }
    if (std::strcmp(key, "performance_lane") == 0) { instance->setPerformanceLane(parseFloat(value, instance->performanceLane + 1.0f) - 1.0f); return; }
    if (std::strcmp(key, "record_lane") == 0 && instance->sequenceMode()) {const int lane=clampValue(parseInteger(value,1),1,4)-1;instance->selectSplitPart(lane);if(!instance->audioRecording())instance->selectedLane=lane;instance->sequenceEditStep=-1;instance->stopSequenceAudition();return;}
    if (std::strcmp(key, "record_lane") == 0 && !instance->audioRecording()) { if (instance->splitEnabled && !instance->sharedDual) instance->selectSplitPart(instance->isQuad()?clampValue(parseInteger(value,1),1,4)-1:(clampValue(parseInteger(value,1),1,4)-1)/2); const auto lane=static_cast<std::size_t>(clampValue(parseInteger(value, static_cast<int>(instance->selectedLane) + 1), 1, 4) - 1); if(instance->materialMode)instance->selectMaterialLane(lane);else instance->selectedLane=lane; return; }
    if (std::strcmp(key, "record_source") == 0) {
        const int source=parseEnum(value,kRecordSourceNames,instance->recordSource);
        if(!instance->audioRecording() && !instance->partCapturePublishing && instance->validRecordSource(source)) instance->recordSource=source;
        return;
    }
    if (std::strcmp(key, "record_gain") == 0) { instance->recordGain = clampValue(parseFloat(value, instance->recordGain), 0.0f, 4.0f); return; }
    if (std::strcmp(key, "monitor_level") == 0) { instance->monitorLevel = clampValue(parseFloat(value, instance->monitorLevel), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "record_gate") == 0) { if (isTruthy(value)) instance->startRecording(); else instance->finishRecording(); return; }
    if (std::strcmp(key, "clear_lane") == 0) { if (isTruthy(value)) instance->clearSelectedLane(); return; }
    if (std::strcmp(key, "sample_trim_start") == 0) { instance->sampleTrimStart = clampValue(parseFloat(value, instance->sampleTrimStart), 0.0f, 0.99f); if (instance->sampleTrimEnd <= instance->sampleTrimStart) instance->sampleTrimEnd = std::min(1.0f, instance->sampleTrimStart + 0.01f); return; }
    if (std::strcmp(key, "sample_trim_end") == 0) { instance->sampleTrimEnd = clampValue(parseFloat(value, instance->sampleTrimEnd), 0.01f, 1.0f); if (instance->sampleTrimStart >= instance->sampleTrimEnd) instance->sampleTrimStart = std::max(0.0f, instance->sampleTrimEnd - 0.01f); return; }
    if (std::strcmp(key, "sample_reverse") == 0) { if (isTruthy(value)) instance->reverseSelectedLane(); return; }
    if (std::strcmp(key, "sample_normalize") == 0) { if (isTruthy(value)) instance->normalizeSelectedLane(); return; }
    if (std::strcmp(key, "sample_fade") == 0) { if (isTruthy(value)) instance->fadeSelectedLane(); return; }
    if (std::strcmp(key, "sample_trim_apply") == 0) { if (isTruthy(value)) instance->trimSelectedLane(); return; }
    if (std::strcmp(key, "panic") == 0) { if(isTruthy(value))instance->panic(); return; }
    if (std::strcmp(key, "all_notes_off") == 0) { instance->synthPreviewWanted=false;instance->allNotesOff(); return; }
    if (std::strcmp(key, "clip_playing") == 0) { instance->setClipPlaying(isTruthy(value)); return; }
    if (std::strcmp(key, "tempo_bpm") == 0) {instance->setTimingBpm(parseFloat(value,instance->tempoBpm));return;}
    if (std::strcmp(key, "tempo_swing") == 0) { instance->setTimingSwing(parseFloat(value, instance->tempoSwing * 100.0f) / 100.0f); return; }
    if (std::strcmp(key, "undo") == 0) { if (isTruthy(value)) instance->restoreUndo(); return; }
    if (std::strcmp(key, "maintenance") == 0) { if (isTruthy(value)) instance->serviceMaintenance(); return; }
    if (std::strcmp(key, "performance_reset") == 0) { if (isTruthy(value)) { instance->patternUnderflows=0;instance->patternStartUnderflows=0;instance->patternMissingFrames=0;
        instance->patternWorkerWallPeak.store(0,std::memory_order_relaxed);instance->patternWorkerCpuPeak.store(0,std::memory_order_relaxed);instance->patternMaximumQueued.store(0,std::memory_order_relaxed);instance->patternWorkerWakePeak.store(0,std::memory_order_relaxed);
        instance->maximumRenderMicros.store(0u, std::memory_order_relaxed); instance->renderOverruns.store(0u, std::memory_order_relaxed); instance->limiterMaximumReductionDb.store(0.0f, std::memory_order_relaxed);
        instance->maximumControlMicros.store(0u, std::memory_order_relaxed);
        instance->maximumQueryMicros.store(0u, std::memory_order_relaxed);
        instance->maximumWorkMicros.store(0u, std::memory_order_relaxed);
        instance->workOverruns.store(0u, std::memory_order_relaxed);instance->resetRenderProfile();
        instance->pendingCallbackNanos.store(0u, std::memory_order_relaxed);
        instance->maximumRenderCpuMicros.store(0u,std::memory_order_relaxed);
        instance->maximumRenderWaitMicros.store(0u,std::memory_order_relaxed);
        instance->renderCpuOverruns.store(0u,std::memory_order_relaxed);
        instance->renderCpuClockAvailable.store(false,std::memory_order_relaxed);
    } return; }
    if (std::strcmp(key, "chain_enabled") == 0) { instance->setChainEnabled(isTruthy(value)); return; }
    if (std::strcmp(key, "chain_slot") == 0) { instance->chainEditSlot = clampValue(parseInteger(value, instance->chainEditSlot + 1) - 1, 0, static_cast<int>(kClipChainLength) - 1); return; }
    if (std::strcmp(key, "chain_clip") == 0) { const auto& entry = instance->clipChain()[static_cast<std::size_t>(instance->chainEditSlot)]; instance->setChainEntry(instance->chainEditSlot, clampValue(parseInteger(value, static_cast<int>(entry.clip) + 1) - 1, 0, static_cast<int>(kClipSlotCount) - 1), entry.repeats,key); return; }
    if (std::strcmp(key, "chain_repeats") == 0) { const auto& entry = instance->clipChain()[static_cast<std::size_t>(instance->chainEditSlot)]; instance->setChainEntry(instance->chainEditSlot, entry.clip, parseInteger(value, entry.repeats),key); return; }
    if (std::strcmp(key, "chain_clear") == 0) { if (isTruthy(value)) instance->clearChainEntry(instance->chainEditSlot); return; }
    if (std::strcmp(key, "chain_insert") == 0) { int slot = -1; int clip = -1; if (std::sscanf(value, "%d,%d", &slot, &clip) == 2) instance->insertChainEntry(slot, clip); return; }
    if (std::strcmp(key, "chain_delete") == 0) { instance->deleteChainEntry(parseInteger(value, -1)); return; }
    if (std::strcmp(key, "chain_move") == 0) { int source = -1; int destination = -1; if (std::sscanf(value, "%d,%d", &source, &destination) == 2) instance->moveChainEntry(source, destination); return; }
    if (std::strcmp(key, "clip_select") == 0) {
        instance->selectClip(parseInteger(value, -1));
        return;
    }
    if (std::strcmp(key, "clip_copy") == 0) {
        instance->copyActiveClip(parseInteger(value, -1));
        return;
    }
    const bool materialFolder = std::strcmp(key, "load_material_folder") == 0;
    if (materialFolder || std::strcmp(key, "load_lane_file") == 0) {
        char* end = nullptr;
        const long lane = std::strtol(value, &end, 10);
        if (end && end != value && *end == ',' && end[1] != '\0'
            && (!materialFolder || (lane >= 1 && lane <= 4))) {
            instance->requestLibrarySample(
                clampValue(static_cast<int>(lane), 1, 4) - 1, end + 1,
                false, -1, false, 0.0, 1.0, materialFolder);
        }
        return;
    }
    if (std::strcmp(key, "preview_file") == 0) {
        if (value[0] != '\0') {
            instance->requestLibrarySample(static_cast<int>(instance->selectedLane),
                                           value, false, -1, true);
        }
        return;
    }
    if (std::strcmp(key, "cue_store") == 0) {
        int slot = -1;
        float position = 0.0f;
        if (std::sscanf(value, "%d,%f", &slot, &position) == 2
            && std::isfinite(position)) instance->storeCue(slot, position);
        return;
    }
    if (std::strcmp(key, "cue_trigger") == 0) { instance->triggerCue(parseInteger(value, -1)); return; }
    if (std::strcmp(key, "cue_clear") == 0) { instance->clearCue(parseInteger(value, -1)); return; }

    if (std::strcmp(key, "motion_mode") == 0) { controls.motion = static_cast<Engine::MotionMode>(parseEnum(value, kMotionModeNames, static_cast<int>(controls.motion))); return; }
    if (std::strcmp(key, "motion_sound") == 0) { controls.motionSound = static_cast<Engine::MotionSound>(parseEnum(value, kMotionSoundNames, static_cast<int>(controls.motionSound))); return; }
    if (std::strcmp(key, "motion_rate") == 0) { controls.motionSoundRateHz = clampValue(parseFloat(value, controls.motionSoundRateHz), 0.25f, 20.0f); return; }
    if (std::strcmp(key, "motion_rate_basis") == 0) { controls.motionRateBasis = static_cast<Engine::MotionRateBasis>(parseEnum(value, kMotionRateBasisNames, static_cast<int>(controls.motionRateBasis))); return; }
    if (std::strcmp(key, "motion_path_rate") == 0) { controls.motionPathRate = clampValue(parseFloat(value, controls.motionPathRate), 0.01f, 80.0f); return; }
    if (std::strcmp(key, "motion_step") == 0) { controls.motionStep = clampValue(parseFloat(value, controls.motionStep), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "motion_seed") == 0) { controls.motionSeed = clampValue(parseFloat(value, controls.motionSeed), 1.0f, 9999.0f); return; }
    if (std::strcmp(key, "motion_travel") == 0) { controls.motionTravel = clampValue(parseFloat(value, controls.motionTravel), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "motion_jitter") == 0) { controls.motionJitter = clampValue(parseFloat(value, controls.motionJitter), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "packet_duty") == 0) { controls.packetDuty = clampValue(parseFloat(value, controls.packetDuty * 100.0f) / 100.0f, 0.02f, 0.98f); return; }
    if (std::strcmp(key, "motor_rate") == 0) { controls.motorRateHz = clampValue(parseFloat(value, controls.motorRateHz), 0.05f, 20.0f); return; }
    if (std::strcmp(key, "motor_symmetry") == 0) { controls.motorSymmetry = clampValue(parseFloat(value, controls.motorSymmetry * 100.0f) / 100.0f, 0.05f, 0.95f); return; }
    if (std::strcmp(key, "motor_shape") == 0) { controls.motorShape = static_cast<Engine::MotorShape>(parseEnum(value, kMotorShapeNames, static_cast<int>(controls.motorShape))); return; }
    if (std::strcmp(key, "segment_trigger") == 0) { controls.segmentTrigger = static_cast<Engine::SegmentTrigger>(parseEnum(value, kSegmentTriggerNames, static_cast<int>(controls.segmentTrigger))); return; }
    if (std::strcmp(key, "segment_overlap") == 0) { controls.segmentOverlap = static_cast<Engine::SegmentOverlap>(parseEnum(value, kSegmentOverlapNames, static_cast<int>(controls.segmentOverlap))); return; }
    if (std::strcmp(key, "segment_layers") == 0) { controls.segmentLayerLimit = clampValue(parseFloat(value, controls.segmentLayerLimit), 1.0f, 4.0f); return; }
    if (std::strcmp(key, "segment_rate") == 0) { controls.segmentRateHz = clampValue(parseFloat(value, controls.segmentRateHz), 0.25f, 80.0f); return; }
    if (std::strcmp(key, "segment_repeats") == 0) { controls.segmentRepeats = clampValue(parseFloat(value, controls.segmentRepeats), 1.0f, 16.0f); return; }
    if (std::strcmp(key, "segment_step") == 0) { controls.segmentStep = clampValue(parseFloat(value, controls.segmentStep), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "segment_pitch") == 0) { controls.segmentPitchScatter = clampValue(parseFloat(value, controls.segmentPitchScatter), 0.0f, 12.0f); return; }
    if (std::strcmp(key, "segment_level") == 0) { controls.segmentLevelVariation = clampValue(parseFloat(value, controls.segmentLevelVariation), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "segment_curve") == 0) { controls.segmentIntervalCurve = clampValue(parseFloat(value, controls.segmentIntervalCurve), -1.0f, 1.0f); return; }
    if (std::strcmp(key, "lanes_mode") == 0) { controls.lanes = static_cast<Engine::LanesMode>(parseEnum(value, kLanesModeNames, static_cast<int>(controls.lanes))); return; }
    if (std::strcmp(key, "lane_path") == 0) { controls.lanePath = static_cast<Engine::LanePath>(parseEnum(value, kLanePathNames, static_cast<int>(controls.lanePath))); return; }
    if (std::strcmp(key, "lane_blend") == 0) { controls.laneBlend = static_cast<Engine::LaneBlendMode>(parseEnum(value, kLaneBlendNames, static_cast<int>(controls.laneBlend))); return; }
    if (std::strcmp(key, "lane_path_shape") == 0) { controls.lanePathShape = static_cast<Engine::LanePathShape>(parseEnum(value, kLanePathShapeNames, static_cast<int>(controls.lanePathShape))); return; }
    if (std::strcmp(key, "lane_path_offset") == 0) { controls.lanePathOffset = clampValue(parseFloat(value, controls.lanePathOffset), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "lane_path_skew") == 0) { controls.lanePathSkew = clampValue(parseFloat(value, controls.lanePathSkew), 0.02f, 0.98f); return; }
    if (std::strcmp(key, "lane_path_curve") == 0) { controls.lanePathCurve = clampValue(parseFloat(value, controls.lanePathCurve), -1.0f, 1.0f); return; }
    if (std::strcmp(key, "lane_slew") == 0) { controls.laneSlewMs = clampValue(parseFloat(value, controls.laneSlewMs), 0.0f, 500.0f); return; }
    if (std::strcmp(key, "lanes_stretch") == 0) { controls.lanesStretch = parseEnum(value, kOnOffNames, controls.lanesStretch ? 1 : 0) != 0; return; }
    if (std::strcmp(key, "stretch_ratio") == 0) { controls.lanesStretchRatio = clampValue(parseFloat(value, controls.lanesStretchRatio), 0.25f, 4.0f); return; }
    if (std::strncmp(key, "lane_", 5u) == 0 && std::strlen(key) == 11u && std::strcmp(key + 6, "_gain") == 0) {
        const int lane = key[5] - '1';
        if (lane >= 0 && lane < 4) controls.laneGains[lane] = clampValue(parseFloat(value, controls.laneGains[lane]), 0.0f, 2.0f);
        return;
    }
    if (std::strcmp(key, "grain_mode") == 0) { controls.grains = static_cast<Engine::GrainMode>(parseEnum(value, kGrainModeNames, static_cast<int>(controls.grains))); return; }
    if (std::strcmp(key, "grain_size") == 0) { controls.grainSizeMs = clampValue(parseFloat(value, controls.grainSizeMs), 8.0f, 1000.0f); return; }
    if (std::strcmp(key, "grain_density") == 0) { controls.grainDensityHz = clampValue(parseFloat(value, controls.grainDensityHz), 1.0f, 96.0f); return; }
    if (std::strcmp(key, "grain_quality") == 0) { const int quality = parseEnum(value, kGrainQualityNames, instance->grainVoiceLimit == 4u ? 0 : (instance->grainVoiceLimit == 8u ? 1 : 2)); instance->grainVoiceLimit = quality == 0 ? 4u : (quality == 1 ? 8u : 16u); controls.grainVoiceLimit = static_cast<float>(instance->grainVoiceLimit); instance->clipControls.grainVoiceLimit = controls.grainVoiceLimit; return; }
    if (std::strcmp(key, "grain_pitch") == 0) { controls.grainPitch = clampValue(parseFloat(value, controls.grainPitch), 0.25f, 4.0f); return; }
    if (std::strcmp(key, "grain_window") == 0) { controls.grainWindow = static_cast<Engine::GrainWindow>(parseEnum(value, kGrainWindowNames, static_cast<int>(controls.grainWindow))); return; }
    if (std::strcmp(key, "grain_spread") == 0) { controls.grainStereoSpread = clampValue(parseFloat(value, controls.grainStereoSpread), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "grain_spray") == 0) { controls.grainSpray = clampValue(parseFloat(value, controls.grainSpray), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "grain_bias") == 0) { controls.grainBias = static_cast<Engine::GrainBias>(parseEnum(value, kGrainBiasNames, static_cast<int>(controls.grainBias))); return; }
    if (std::strcmp(key, "grain_pitch_spray") == 0) { controls.grainPitchSpray = clampValue(parseFloat(value, controls.grainPitchSpray), 0.0f, 24.0f); return; }
    if (std::strcmp(key, "grain_reverse") == 0) { controls.grainReverseChance = clampValue(parseFloat(value, controls.grainReverseChance * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "grain_size_variation") == 0) { controls.grainSizeVariation = clampValue(parseFloat(value, controls.grainSizeVariation), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "grain_level_variation") == 0) { controls.grainLevelVariation = clampValue(parseFloat(value, controls.grainLevelVariation), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "grain_timing") == 0) { controls.grainTiming = static_cast<Engine::GrainTiming>(parseEnum(value, kGrainTimingNames, static_cast<int>(controls.grainTiming))); return; }
    if (std::strcmp(key, "grain_timing_scatter") == 0) { controls.grainTimingScatter = clampValue(parseFloat(value, controls.grainTimingScatter), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "grain_envelope_skew") == 0) { controls.grainEnvelopeSkew = clampValue(parseFloat(value, controls.grainEnvelopeSkew), -1.0f, 1.0f); return; }
    if (std::strcmp(key, "grain_process") == 0) { controls.grainProcess = static_cast<Engine::GrainProcess>(parseEnum(value, kGrainProcessNames, static_cast<int>(controls.grainProcess))); return; }
    if (std::strcmp(key, "grain_process_amount") == 0) { controls.grainProcessAmount = clampValue(parseFloat(value, controls.grainProcessAmount), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "grain_regions") == 0) { controls.grainRegionCount = clampValue(parseFloat(value, controls.grainRegionCount), 1.0f, 64.0f); return; }
    if (std::strcmp(key, "grain_advance") == 0) { controls.grainAdvance = static_cast<Engine::GrainAdvance>(parseEnum(value, kGrainAdvanceNames, static_cast<int>(controls.grainAdvance))); return; }
    if (std::strcmp(key, "long_grain_mode") == 0) { controls.longGrainMode = static_cast<Engine::GrainMode>(parseEnum(value, kGrainModeNames, static_cast<int>(controls.longGrainMode))); return; }
    if (std::strcmp(key, "long_grain_length") == 0) { controls.longGrainLengthMs = clampValue(parseFloat(value, controls.longGrainLengthMs), 250.0f, 12000.0f); return; }
    if (std::strcmp(key, "long_grain_layers") == 0) { controls.longGrainLayers = clampValue(parseFloat(value, controls.longGrainLayers), 1.0f, 4.0f); return; }
    if (std::strcmp(key, "long_grain_pitch") == 0) { controls.longGrainPitch = clampValue(parseFloat(value, controls.longGrainPitch), 0.25f, 4.0f); return; }
    if (std::strcmp(key, "long_grain_shape") == 0) { controls.longGrainShape = static_cast<Engine::LongGrainShape>(parseEnum(value, kLongGrainShapeNames, static_cast<int>(controls.longGrainShape))); return; }
    if (std::strcmp(key, "long_grain_edge") == 0) { controls.longGrainEdgeMs = clampValue(parseFloat(value, controls.longGrainEdgeMs), 5.0f, 2000.0f); return; }
    if (std::strcmp(key, "long_grain_spread") == 0) { controls.longGrainSpread = clampValue(parseFloat(value, controls.longGrainSpread), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "long_grain_reverse") == 0) { controls.longGrainReverseChance = clampValue(parseFloat(value, controls.longGrainReverseChance * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "long_grain_spray") == 0) { controls.longGrainSpray = clampValue(parseFloat(value, controls.longGrainSpray), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "long_grain_bias") == 0) { controls.longGrainBias = static_cast<Engine::GrainBias>(parseEnum(value, kGrainBiasNames, static_cast<int>(controls.longGrainBias))); return; }
    if (std::strcmp(key, "long_grain_duration_variation") == 0) { controls.longGrainDurationVariation = clampValue(parseFloat(value, controls.longGrainDurationVariation), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "long_grain_pitch_spray") == 0) { controls.longGrainPitchSpray = clampValue(parseFloat(value, controls.longGrainPitchSpray), 0.0f, 24.0f); return; }
    if (std::strcmp(key, "long_grain_level_variation") == 0) { controls.longGrainLevelVariation = clampValue(parseFloat(value, controls.longGrainLevelVariation), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "long_grain_phase") == 0) { controls.longGrainPhaseSpread = clampValue(parseFloat(value, controls.longGrainPhaseSpread), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "long_grain_advance") == 0) { controls.longGrainAdvance = static_cast<Engine::GrainAdvance>(parseEnum(value, kLongGrainAdvanceNames, static_cast<int>(controls.longGrainAdvance))); return; }
    if (std::strcmp(key, "waveset_group") == 0) { constexpr float groups[6u] { 1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 32.0f }; const int fallback = controls.wavesetGroup >= 32.0f ? 5 : (controls.wavesetGroup >= 16.0f ? 4 : (controls.wavesetGroup >= 8.0f ? 3 : (controls.wavesetGroup >= 4.0f ? 2 : (controls.wavesetGroup >= 2.0f ? 1 : 0)))); controls.wavesetGroup = groups[parseEnum(value, kWavesetGroupNames, fallback)]; return; }
    if (std::strcmp(key, "waveset_repeats") == 0) { controls.wavesetRepeats = clampValue(parseFloat(value, controls.wavesetRepeats), 1.0f, 16.0f); return; }
    if (std::strcmp(key, "waveset_stride") == 0) { controls.wavesetStride = clampValue(parseFloat(value, controls.wavesetStride), 1.0f, 16.0f); return; }
    if (std::strcmp(key, "waveset_advance") == 0) { controls.wavesetAdvance = static_cast<Engine::WavesetAdvance>(parseEnum(value, kWavesetAdvanceNames, static_cast<int>(controls.wavesetAdvance))); return; }
    if (std::strcmp(key, "waveset_direction") == 0) { controls.wavesetDirection = static_cast<Engine::WavesetDirection>(parseEnum(value, kWavesetDirectionNames, static_cast<int>(controls.wavesetDirection))); return; }
    if (std::strcmp(key, "waveset_process") == 0) {
        const int selected = parseEnum(value, kWavesetProcessNames,
            static_cast<int>(Engine::wavesetProcessIndex(controls.wavesetProcess)));
        controls.wavesetProcess = Engine::wavesetProcessAt(
            static_cast<std::size_t>(selected));
        return;
    }
    if (std::strcmp(key, "waveset_amount") == 0) { controls.wavesetProcessAmount = clampValue(parseFloat(value, controls.wavesetProcessAmount * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "waveset_detail") == 0) { controls.wavesetDetail = static_cast<Engine::WavesetDetail>(parseEnum(value, kWavesetDetailNames, static_cast<int>(controls.wavesetDetail))); return; }
    if (std::strcmp(key, "cutups_mode") == 0) { controls.cutups = static_cast<Engine::CutupsMode>(parseEnum(value, kCutupsModeNames, static_cast<int>(controls.cutups))); return; }
    if (std::strcmp(key, "cut_clock") == 0) { controls.cutClock = static_cast<Engine::CutClock>(parseEnum(value, kCutClockNames, static_cast<int>(controls.cutClock))); return; }
    if (std::strcmp(key, "cut_division") == 0) { controls.cutDivision = static_cast<Engine::CutDivision>(parseEnum(value, kCutDivisionNames, static_cast<int>(controls.cutDivision))); return; }
    if (std::strcmp(key, "cut_rate") == 0) { controls.cutRateHz = clampValue(parseFloat(value, controls.cutRateHz), 0.25f, 64.0f); return; }
    if (std::strcmp(key, "cut_time_variation") == 0) { controls.cutTimeVariation = clampValue(parseFloat(value, controls.cutTimeVariation), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "cut_gate") == 0) { controls.cutGate = clampValue(parseFloat(value, controls.cutGate * 100.0f) / 100.0f, 0.05f, 1.0f); return; }
    if (std::strcmp(key, "cut_join") == 0) { controls.cutJoinMs = clampValue(parseFloat(value, controls.cutJoinMs), 0.0f, 100.0f); return; }
    if (std::strcmp(key, "cut_regions") == 0) { controls.cutRegionCount = clampValue(parseFloat(value, controls.cutRegionCount), 1.0f, 64.0f); return; }
    if (std::strcmp(key, "cut_repeats") == 0) { controls.cutRepeats = clampValue(parseFloat(value, controls.cutRepeats), 1.0f, 16.0f); return; }
    if (std::strcmp(key, "cut_reverse") == 0) { controls.cutReverseChance = clampValue(parseFloat(value, controls.cutReverseChance * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "cut_pitch_variation") == 0) { controls.cutPitchVariation = clampValue(parseFloat(value, controls.cutPitchVariation), 0.0f, 24.0f); return; }
    if (std::strcmp(key, "cut_level_variation") == 0) { controls.cutLevelVariation = clampValue(parseFloat(value, controls.cutLevelVariation), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "cut_lane_advance") == 0) { controls.cutLaneAdvance = static_cast<Engine::CutLaneAdvance>(parseEnum(value, kCutLaneAdvanceNames, static_cast<int>(controls.cutLaneAdvance))); return; }
    if (std::strcmp(key, "cut_lane_order") == 0) { controls.cutLaneOrder = static_cast<Engine::CutLaneOrder>(parseEnum(value, kCutLaneOrderNames, static_cast<int>(controls.cutLaneOrder))); return; }
    if (std::strcmp(key, "cut_poly_path") == 0) { controls.cutPolyPath = static_cast<Engine::CutPolyPath>(parseEnum(value, kCutPolyPathNames, static_cast<int>(controls.cutPolyPath))); return; }
    if (std::strcmp(key, "cut_region_mode") == 0) { controls.cutRegionMode = static_cast<Engine::RegionMode>(parseEnum(value, kRegionModeNames, static_cast<int>(controls.cutRegionMode))); return; }
    if (std::strcmp(key, "glitch_mode") == 0) { controls.glitchMode = static_cast<Engine::GlitchMode>(parseEnum(value, kGlitchModeNames, static_cast<int>(controls.glitchMode))); return; }
    if (std::strcmp(key, "glitch_clock") == 0) { controls.glitchClock = static_cast<Engine::CutClock>(parseEnum(value, kCutClockNames, static_cast<int>(controls.glitchClock))); return; }
    if (std::strcmp(key, "glitch_division") == 0) { controls.glitchDivision = static_cast<Engine::CutDivision>(parseEnum(value, kCutDivisionNames, static_cast<int>(controls.glitchDivision))); return; }
    if (std::strcmp(key, "glitch_rate") == 0) { controls.glitchRateHz = clampValue(parseFloat(value, controls.glitchRateHz), 0.25f, 64.0f); return; }
    if (std::strcmp(key, "glitch_slice") == 0) { controls.glitchSliceMs = clampValue(parseFloat(value, controls.glitchSliceMs), 2.0f, 160.0f); return; }
    if (std::strcmp(key, "glitch_repeats") == 0) { controls.glitchRepeats = clampValue(parseFloat(value, controls.glitchRepeats), 1.0f, 16.0f); return; }
    if (std::strcmp(key, "glitch_chance") == 0) { controls.glitchChance = clampValue(parseFloat(value, controls.glitchChance * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "glitch_mix") == 0) { controls.glitchMix = clampValue(parseFloat(value, controls.glitchMix * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "glitch_steps") == 0) { controls.glitchSteps = clampValue(parseFloat(value, controls.glitchSteps), 1.0f, 16.0f); return; }
    if (std::strcmp(key, "glitch_pulses") == 0) { controls.glitchPulses = clampValue(parseFloat(value, controls.glitchPulses), 0.0f, 16.0f); return; }
    if (std::strcmp(key, "glitch_rotate") == 0) { controls.glitchRotate = clampValue(parseFloat(value, controls.glitchRotate), 0.0f, 15.0f); return; }
    if (std::strcmp(key, "glitch_jump") == 0) { controls.glitchJumpMs = clampValue(parseFloat(value, controls.glitchJumpMs), 0.0f, 160.0f); return; }
    if (std::strcmp(key, "glitch_pitch") == 0) { controls.glitchPitch = clampValue(parseFloat(value, controls.glitchPitch), 0.0f, 24.0f); return; }
    if (std::strcmp(key, "glitch_reverse") == 0) { controls.glitchReverseChance = clampValue(parseFloat(value, controls.glitchReverseChance * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "glitch_decay") == 0) { controls.glitchDecay = clampValue(parseFloat(value, controls.glitchDecay * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "glitch_seed") == 0) { controls.glitchSeed = clampValue(parseFloat(value, controls.glitchSeed), 1.0f, 9999.0f); return; }
    if (std::strcmp(key, "effect_reverb_algo") == 0) { controls.effectReverbAlgorithm = parseEnum(value, kReverbAlgorithmNames, controls.effectReverbAlgorithm); return; }
    if (std::strcmp(key, "effect_reverb_decay") == 0) { applyLockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbDecay), parseFloat(value, lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbDecay)))); return; }
    if (std::strcmp(key, "effect_reverb_pre") == 0) { applyLockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbPre), parseFloat(value, lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbPre)))); return; }
    if (std::strcmp(key, "effect_reverb_damp") == 0) { applyLockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbDamp), parseFloat(value, lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbDamp)))); return; }
    if (std::strcmp(key, "effect_reverb_diff") == 0) { applyLockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbDiff), parseFloat(value, lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbDiff)))); return; }
    if (std::strcmp(key, "effect_reverb_mod") == 0) { applyLockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbMod), parseFloat(value, lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbMod)))); return; }
    if (std::strcmp(key, "effect_reverb_width") == 0) { applyLockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbWidth), parseFloat(value, lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbWidth)))); return; }
    if (std::strcmp(key, "effect_reverb_mix") == 0) { applyLockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbMix), parseFloat(value, lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbMix)))); return; }
    if (std::strcmp(key, "effect_order") == 0) { applyLockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectOrder), parseFloat(value, lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectOrder)))); return; }
    if (std::strcmp(key, "effect_tone") == 0) { controls.effectTone = clampValue(parseFloat(value, controls.effectTone), -1.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_drive") == 0) { controls.effectDrive = clampValue(parseFloat(value, controls.effectDrive), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_bits") == 0) { controls.effectBits = clampValue(parseFloat(value, controls.effectBits), 0.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_rate") == 0) { controls.effectRate = clampValue(parseFloat(value, controls.effectRate), 1.0f, 16.0f); return; }
    if (std::strcmp(key, "effect_delay") == 0) { controls.effectDelayMs = clampValue(parseFloat(value, controls.effectDelayMs), 1.0f, 750.0f); return; }
    if (std::strcmp(key, "effect_feedback") == 0) { controls.effectFeedback = clampValue(parseFloat(value, controls.effectFeedback * 100.0f) / 100.0f, 0.0f, 0.9f); return; }
    if (std::strcmp(key, "effect_width") == 0) { controls.effectWidth = clampValue(parseFloat(value, controls.effectWidth * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_mix") == 0) { controls.effectMix = clampValue(parseFloat(value, controls.effectMix * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_cross_pan") == 0) { controls.effectCrossPan = clampValue(parseFloat(value, controls.effectCrossPan * 100.0f) / 100.0f, -1.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_rotary_rate") == 0) { controls.effectRotaryRateHz = clampValue(parseFloat(value, controls.effectRotaryRateHz), 0.0f, 8.0f); return; }
    if (std::strcmp(key, "effect_rotary_depth") == 0) { controls.effectRotaryDepth = clampValue(parseFloat(value, controls.effectRotaryDepth * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_rotary_mix") == 0) { controls.effectRotaryMix = clampValue(parseFloat(value, controls.effectRotaryMix * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_rotary_ramp") == 0) { controls.effectRotaryRampMs = clampValue(parseFloat(value, controls.effectRotaryRampMs), 50.0f, 8000.0f); return; }
    if (std::strcmp(key, "effect_rotary_balance") == 0) { controls.effectRotaryBalance = clampValue(parseFloat(value, controls.effectRotaryBalance * 100.0f) / 100.0f, -1.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_rotary_crossover") == 0) { controls.effectRotaryCrossoverHz = clampValue(parseFloat(value, controls.effectRotaryCrossoverHz), 250.0f, 2000.0f); return; }
    if (std::strcmp(key, "effect_rotary_spread") == 0) { controls.effectRotarySpread = clampValue(parseFloat(value, controls.effectRotarySpread * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_tape_format") == 0) { controls.effectTapeFormat = parseEnum(value, kTapeFormatNames, controls.effectTapeFormat); return; }
    if (std::strcmp(key, "effect_tape_drive") == 0) { controls.effectTapeDrive = clampValue(parseFloat(value, controls.effectTapeDrive * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_tape_wow_rate") == 0) { controls.effectTapeWowRateHz = clampValue(parseFloat(value, controls.effectTapeWowRateHz), 0.05f, 3.0f); return; }
    if (std::strcmp(key, "effect_tape_wow_depth") == 0) { controls.effectTapeWowDepth = clampValue(parseFloat(value, controls.effectTapeWowDepth * 100.0f) / 100.0f, 0.0f, 1.0f); controls.effectTapeMechanics = controls.effectTapeWowDepth; return; }
    if (std::strcmp(key, "effect_tape_flutter_rate") == 0) { controls.effectTapeFlutterRateHz = clampValue(parseFloat(value, controls.effectTapeFlutterRateHz), 3.0f, 18.0f); return; }
    if (std::strcmp(key, "effect_tape_flutter_depth") == 0) { controls.effectTapeFlutterDepth = clampValue(parseFloat(value, controls.effectTapeFlutterDepth * 100.0f) / 100.0f, 0.0f, 1.0f); controls.effectTapeMechanics = controls.effectTapeFlutterDepth; return; }
    if (std::strcmp(key, "effect_tape_hiss") == 0) { controls.effectTapeHissDb = clampValue(parseFloat(value, controls.effectTapeHissDb), -84.0f, -54.0f); return; }
    if (std::strcmp(key, "effect_tape_mix") == 0) { controls.effectTapeMix = clampValue(parseFloat(value, controls.effectTapeMix * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_tape_age") == 0) { controls.effectTapeAge = clampValue(parseFloat(value, controls.effectTapeAge * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_tape_crinkle") == 0) { controls.effectTapeCrinkle = clampValue(parseFloat(value, controls.effectTapeCrinkle * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_tape_mechanics") == 0) { controls.effectTapeMechanics = clampValue(parseFloat(value, controls.effectTapeMechanics * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
    if (std::strcmp(key, "effect_tape_inertia") == 0) { controls.effectTapeInertia = clampValue(parseFloat(value, controls.effectTapeInertia * 100.0f) / 100.0f, 0.0f, 1.0f); return; }
}

int formatEditorState(void* opaque, char* buffer, int bufferLength, int chunk = -1);
int formatUiPoll(void* opaque, const char* group, char* buffer, int bufferLength);

int getParamValue(void* opaque, const char* key, char* buffer, int bufferLength)
{
    auto* instance = static_cast<ThruInstance*>(opaque);
    if (!instance || !key || !buffer || bufferLength < 1) return -1;
    if(!std::strcmp(key,"naming_state"))return instance->formatNamingState(buffer,bufferLength);
    if(!std::strncmp(key,"naming_labels:",14))return instance->formatNamingLabels(buffer,bufferLength,parseInteger(key+14,0));
    if(!std::strcmp(key,"naming_labels"))return instance->formatNamingLabels(buffer,bufferLength);
    if(!std::strcmp(key,"page_actions_state"))return formatPageActions(*instance,buffer,bufferLength);
    if(!std::strcmp(key,"table_scope"))return instance->formatTableScopes(buffer,bufferLength);
    if(!std::strcmp(key,"fm_state"))return instance->formatFmState(buffer,bufferLength);
    if(!std::strcmp(key,"noise_state"))return instance->formatNoiseState(buffer,bufferLength);
    if(!std::strcmp(key,"partials_state"))return instance->formatPartialsState(buffer,bufferLength);
    if(!std::strcmp(key,"reson_state"))return instance->formatResonState(buffer,bufferLength);
    if(!std::strcmp(key,"bore_state"))return instance->formatBoreState(buffer,bufferLength);
    if(!std::strcmp(key,"lowform_state"))return instance->formatLowformState(buffer,bufferLength);
    if(!std::strcmp(key,"scanned_state"))return instance->formatScannedState(buffer,bufferLength);
    if(!std::strcmp(key,"table_state"))return instance->formatTableState(buffer,bufferLength);
    {float value=0;if((instance->sourceParameterValue(key,instance->splitEnabled?instance->splitFocus:0,value)||instance->tableParameterValue(key,instance->splitEnabled?instance->splitFocus:0,value)||instance->scannedParameterValue(key,instance->splitEnabled?instance->splitFocus:0,value)||instance->fmParameterValue(key,instance->splitEnabled?instance->splitFocus:0,value)||instance->noiseParameterValue(key,instance->splitEnabled?instance->splitFocus:0,value)||instance->resonParameterValue(key,instance->splitEnabled?instance->splitFocus:0,value)||instance->partialsParameterValue(key,instance->splitEnabled?instance->splitFocus:0,value)||instance->lowformParameterValue(key,instance->splitEnabled?instance->splitFocus:0,value)||instance->boreParameterValue(key,instance->splitEnabled?instance->splitFocus:0,value)))return std::snprintf(buffer,bufferLength,"%.9g",double(value));}
    if (std::strncmp(key,"ui_poll_",8)==0)
        return formatUiPoll(opaque,key+8,buffer,bufferLength);
    if(!std::strcmp(key,"pattern_worker_state"))return instance->formatPatternWorker(buffer,bufferLength);
    if(!std::strcmp(key,"render_profile_state")){
        const bool miss=instance->renderProfileMissTotal>0;
        const auto& stages=miss?instance->renderProfileMiss:instance->renderProfilePeak;
        int at=std::snprintf(buffer,bufferLength,"%d,%llu",miss?1:0,
            static_cast<unsigned long long>((miss?instance->renderProfileMissTotal:instance->renderProfilePeakTotal)/1000u));
        for(auto ns:stages){if(at<0||at>=bufferLength){buffer[0]=0;return -1;}
            const int n=std::snprintf(buffer+at,bufferLength-at,",%llu",static_cast<unsigned long long>(ns/1000u));
            if(n<0||n>=bufferLength-at){buffer[0]=0;return -1;}at+=n;}
        return at;
    }
    const int noteResult=instance->getMidiNoteParam(key,buffer,bufferLength);if(noteResult!=-2)return noteResult;
    if(std::strcmp(key,"midi_control_mode")==0)return std::snprintf(buffer,bufferLength,"%d",instance->midiControlMode);
    if(std::strcmp(key,"midi_cc_channel")==0)return std::snprintf(buffer,bufferLength,"%d",instance->midiCcChannel);
    if(std::strcmp(key,"midi_cc_base")==0)return std::snprintf(buffer,bufferLength,"%d",instance->midiCcBase);
    if(std::strcmp(key,"midi_takeover")==0)return std::snprintf(buffer,bufferLength,"%d",instance->midiTakeover);
    if(std::strcmp(key,"midi_control_part")==0)return std::snprintf(buffer,bufferLength,"%d",instance->midiControlPart);
    if(std::strcmp(key,"voice_mode")==0)return std::snprintf(buffer,bufferLength,"%d",instance->voiceMode);
    if(!std::strncmp(key,"synth_spectrum:",15))return instance->formatSynthSpectrum(parseInteger(key+15,-1),buffer,bufferLength);
    if(!std::strcmp(key,"lfo_state"))return instance->formatControlLfo(buffer,bufferLength);
    if(!std::strcmp(key,"lfo_scope_state"))return instance->formatLfoScope(buffer,bufferLength);
    if(!std::strcmp(key,"lfo_live"))return instance->formatControlLfoLive(buffer,bufferLength);
    {float lfoValue=0;if(instance->controlLfoParameterValue(key,instance->splitEnabled?instance->splitFocus:0,lfoValue))return std::snprintf(buffer,bufferLength,"%.9g",double(lfoValue));}
    if(!std::strcmp(key,"synth_editor"))return instance->formatSynthEditor(buffer,bufferLength);
    if(!std::strcmp(key,"synth_state"))return instance->formatSynth(buffer,bufferLength);
    if(!std::strcmp(key,"synth_directory"))return std::snprintf(buffer,bufferLength,"%s",instance->synthDirectory.data());
    if(!std::strcmp(key,"project_state"))return instance->formatProjectState(buffer,bufferLength);
    if(!std::strcmp(key,"project_files"))return instance->formatProjectFiles(buffer,bufferLength);
    if(!std::strcmp(key,"project_directory")){return instance->projectDirectory(buffer,bufferLength)?static_cast<int>(std::strlen(buffer)):-1;}
    const int layerQuery=instance->getLayersParam(key,buffer,bufferLength);if(layerQuery!=-2)return layerQuery;
    const int bankQuery=instance->getBankParam(key,buffer,bufferLength);if(bankQuery!=-2)return bankQuery;
    const int performanceQuery=instance->getChainPerformanceParam(key,buffer,bufferLength);if(performanceQuery!=-2)return performanceQuery;
    if(std::strcmp(key,"clip_clipboard_state")==0)return std::snprintf(buffer,bufferLength,"%d",instance->clipClipboardSource);
    const int engineParameter=lockParameterIndex(key);
    if(engineParameter>=static_cast<int>(kVersion19LockParameterCount))return std::snprintf(buffer,bufferLength,"%.4f",lockedValue(instance->controls,instance->outputGain,engineParameter));
    if(std::strcmp(key,"pulsar_state")==0) {
        int at=0;
        for(std::size_t i=0;i<instance->voices.size();++i) {
            const auto& v=instance->voices[i];if(!v.active||v.engine.playbackAlgorithm()!=Engine::PlaybackAlgorithm::pulsar)continue;
            const auto p=v.engine.pulsarStatus();
            const int n=std::snprintf(buffer+at,bufferLength-at,"%zu,%.0f,%.0f,%.0f,%.0f,%.1f,%.0f,%.2f;",i,p[0]*1000,p[1]*1000,p[2],p[3],p[4],p[5],p[6]);
            if(n<0||n>=bufferLength-at){buffer[0]=0;return -1;}at+=n;
        }
        if(!at)buffer[0]=0;
        return at;
    }
    if(std::strcmp(key,"spectral_analysis_state")==0)return std::snprintf(buffer,bufferLength,"%u,%u",instance->spectralReadyMask.load(),instance->spectralPendingMask.load());
    if(std::strcmp(key,"morph_pair")==0){
        const int first=instance->splitEnabled&&!instance->sharedDual&&!instance->isQuad()?instance->splitFocus*2:0;
        const int span=instance->splitEnabled&&!instance->sharedDual&&!instance->isQuad()?2:4;
        const auto* voice=instance->displayVoice();
        const float position=voice?voice->engine.normalizedLanePosition()*3:instance->controls.manualLane+first;
        const int lane=instance->isQuad()?instance->splitFocus:clampValue(static_cast<int>(std::round(position)),first,first+span-1);
        return std::snprintf(buffer,bufferLength,"%d>%d",lane+1,first+(lane-first+1)%span+1);
    }
    const int chainQuery=instance->getChainBankParam(key,buffer,bufferLength);if(chainQuery!=-2)return chainQuery;
    if(std::strcmp(key,"pattern_fade_state")==0)return instance->formatPatternFade(buffer,bufferLength);
    if(std::strcmp(key,"pattern_fade_lookahead")==0)return std::snprintf(buffer,bufferLength,"%d",instance->patternLookahead);
    if(std::strcmp(key,"pattern_fade_ms")==0)return std::snprintf(buffer,bufferLength,"%.0f",instance->patternFadeMs);
    if(std::strcmp(key,"pattern_fade_mode")==0)return std::snprintf(buffer,bufferLength,"%d",instance->patternTimingMode);
    if(std::strcmp(key,"pattern_fade_low_ms")==0)return std::snprintf(buffer,bufferLength,"%.0f",instance->patternFadeLowMs);
    if(std::strcmp(key,"pattern_fade_high_ms")==0)return std::snprintf(buffer,bufferLength,"%.0f",instance->patternFadeHighMs);
    if(std::strcmp(key,"pattern_fade_duration")==0)return std::snprintf(buffer,bufferLength,"%.0f",instance->patternDurationMs);
    if(std::strcmp(key,"pattern_fade_curve")==0)return std::snprintf(buffer,bufferLength,"%d",instance->patternCurve);
    if(std::strcmp(key,"pattern_fade_position")==0)return std::snprintf(buffer,bufferLength,"%.3f",instance->patternPosition*100);
    if(std::strcmp(key,"pattern_fade_hold")==0)return std::snprintf(buffer,bufferLength,"%d",instance->patternHeld?1:0);
    const auto& controls = instance->controls;

    const int voiceEngineResult=instance->getVoiceEngineParam(key,buffer,bufferLength);
    if(voiceEngineResult!=-2)return voiceEngineResult;
    if (std::strcmp(key, "ui_editor_state") == 0) return formatEditorState(opaque,buffer,bufferLength);
    if (!std::strncmp(key,"ui_editor_chunk:",16)) {
        char* end=nullptr;const long chunk=std::strtol(key+16,&end,10);
        if(end==key+16||*end||chunk<0||chunk>=16)return -1;
        return formatEditorState(opaque,buffer,bufferLength,int(chunk));
    }
    if (std::strcmp(key,"e16_remote_state")==0)return formatE16RemoteState(*instance,buffer,bufferLength);
    if (std::strcmp(key,"midi_state")==0)return formatMidiState(*instance,buffer,bufferLength);
    if (std::strcmp(key,"e16_native_state")==0)return formatE16NativeState(*instance,buffer,bufferLength);
    if (std::strcmp(key,"midi_feedback")==0)return formatMidiFeedback(*instance,buffer,bufferLength);


    if (std::strcmp(key, "chain_params") == 0) return copyText(kChainParams, buffer, bufferLength);
    if (std::strcmp(key, "ui_hierarchy") == 0) return copyText(kUiHierarchy, buffer, bufferLength);
    if (std::strcmp(key, "preset_name") == 0) { buffer[0] = '\0'; return 0; }
    if (std::strcmp(key, "name") == 0) return std::snprintf(buffer, bufferLength, "s3g Thru");
    if (std::strcmp(key, "captures_directory") == 0) {
        if (!instance->persistenceEnabled) { buffer[0] = '\0'; return 0; }
        return std::snprintf(buffer, bufferLength, "%s/captures",
                             instance->moduleDirectory.data());
    }
    if (std::strcmp(key, "polyphony") == 0) return std::snprintf(
        buffer, bufferLength, "%u", static_cast<unsigned>(kVoiceCount));
    if (std::strcmp(key, "surface") == 0) { buffer[0] = '\0'; return 0; }
    if (std::strcmp(key, "waveforms") == 0) {
        // Encode only 448 published bins; never scan source audio in a getter.
        if (instance->waveTextDirty) instance->rebuildWaveText();
        return copyText(instance->waveText.data(), buffer, bufferLength);
    }
    if (std::strcmp(key, "effect_order_state") == 0) return std::snprintf(buffer, bufferLength, "%d,%d,%d",
        instance->clipPlaying ? instance->clipControls.effectOrder : controls.effectOrder,
        instance->effectOrderCode, instance->effectOrderTransition);
    if(std::strcmp(key,"midi_custom_target")==0)return formatCustomMidiTarget(*instance,buffer,bufferLength);
    if(std::strcmp(key,"midi_custom_state")==0)return instance->formatCustomMidiState(buffer,bufferLength);
    if(std::strcmp(key,"midi_custom_entries")==0)return instance->formatCustomMidiEntries(buffer,bufferLength);
    if (std::strcmp(key, "slice_source_state") == 0) return instance->formatSliceSource(buffer,bufferLength);
    if (std::strcmp(key, "slice_editor_state") == 0) return instance->formatSliceEditor(buffer,bufferLength);
    if (std::strcmp(key, "slice_editor_wave") == 0) return instance->formatSliceEditorWave(buffer,bufferLength);
    if (std::strcmp(key, "region_state") == 0) return instance->formatRegionState(buffer, bufferLength);
    if (std::strcmp(key, "cue_state") == 0) return instance->formatCueState(buffer, bufferLength);
    if (std::strcmp(key, "playheads") == 0) {
        return instance->formatVoicePositions(buffer, bufferLength, false);
    }
    if (std::strcmp(key, "waveset_analysis_state") == 0) {
        return std::snprintf(buffer, bufferLength, "%u,%u,%d",
            instance->wavesetReadyMask.load(std::memory_order_acquire),
            instance->wavesetPendingMask.load(std::memory_order_acquire),
            static_cast<int>(instance->wavesetWorker.state()));
    }
    if (std::strcmp(key, "cutups_state") == 0)
        return instance->formatCutupsState(buffer, bufferLength);
    if (std::strcmp(key, "waveset_state") == 0) {
        return instance->formatWavesetState(buffer, bufferLength);
    }
    if (std::strcmp(key, "voice_lanes") == 0) {
        return instance->formatVoicePositions(buffer, bufferLength, true);
    }
    if (std::strcmp(key, "voice_pads") == 0) {
        return instance->formatVoicePads(buffer, bufferLength);
    }
    if (std::strcmp(key, "voice_notes") == 0) {
        return instance->formatVoiceNotes(buffer, bufferLength);
    }
    if (std::strcmp(key, "roll_pads") == 0) {
        return instance->formatRollPads(buffer, bufferLength);
    }
    if (std::strcmp(key, "roll_notes") == 0) {
        return instance->formatRollNotes(buffer, bufferLength);
    }
    if (std::strcmp(key, "roll_state") == 0) {
        return instance->formatRollState(buffer, bufferLength);
    }
    if(std::strcmp(key,"stack_path_state")==0)return instance->formatStackPath(buffer,bufferLength);
    if(std::strcmp(key,"performance_capture")==0) return std::snprintf(buffer,bufferLength,"%d",instance->performanceCaptureHeld?1:0);
    if(!std::strcmp(key,"source_motion_state"))return instance->formatSourceState(buffer,bufferLength);
    if (std::strcmp(key, "recording") == 0 || std::strcmp(key, "recording:effective") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->audioRecording() ? 1 : 0);
    if (std::strcmp(key, "ui_state") == 0 || std::strcmp(key, "ui_state:effective") == 0) {
        const PlaybackVoice* display = instance->displayVoice();
        const int position = display
            ? static_cast<int>(std::lrintf(display->engine.normalizedPosition() * 1000.0f)) : 0;
        const auto window=instance->sharedDual&&instance->splitEnabled?instance->sharedDisplayWindow():instance->displayWindow(instance->splitEnabled?instance->splitFocus:0);
        const int fieldStart=static_cast<int>(std::lrintf(window[0]*1000.0f));
        const int fieldEnd=static_cast<int>(std::lrintf(window[1]*1000.0f));
        const int meter = static_cast<int>(std::lrintf(clampValue(instance->recordingEngine().recordMeterPeak(), 0.0f, 1.0f) * 1000.0f));
        const int limited = instance->audioRecording()
            ? (instance->recordingEngine().recordLimited() ? 1 : 0)
            : (instance->engine.lastRecordLimited() ? 1 : 0);
        const std::size_t laneFrames = instance->engine.laneFrames(instance->selectedLane);
        const int tenths = static_cast<int>(std::llround(
            static_cast<double>(laneFrames) * 10.0 / instance->sampleRate));
        return std::snprintf(buffer, bufferLength,
            "%u,%u,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.7f,%.7f",
            static_cast<unsigned>(instance->selectedLane + 1u),
            static_cast<unsigned>(instance->engine.loadedLaneMask()),
            instance->audioRecording() ? 1 : 0,
            meter, position, fieldStart, fieldEnd,
            static_cast<int>(std::lrintf(instance->waveformLaneWeight(0u, display) * 1000.0f)),
            static_cast<int>(std::lrintf(instance->waveformLaneWeight(1u, display) * 1000.0f)),
            static_cast<int>(std::lrintf(instance->waveformLaneWeight(2u, display) * 1000.0f)),
            static_cast<int>(std::lrintf(instance->waveformLaneWeight(3u, display) * 1000.0f)),
            limited, tenths,
            instance->waveDirtyMask != 0u || instance->pendingRegionAnalysisMask != 0u ? 1 : 0,
            instance->persistenceEnabled ? 1 : 0,
            instance->persistenceRestored ? 1 : 0,
            instance->heldVoiceCount(),window[0],window[1]);
    }
    if(std::strcmp(key,"voice_algorithms")==0) {
        int at=0;
        for(std::size_t i=0;i<instance->voices.size();++i) {
            const auto& v=instance->voices[i];
            const int n=std::snprintf(buffer+at,static_cast<std::size_t>(bufferLength-at),i?",%d":"%d",v.active?static_cast<int>(v.engine.playbackAlgorithm()):-1);
            if(n<0||n>=bufferLength-at)return -1;
            at+=n;
        }
        return at;
    }
    if (!std::strcmp(key,"seq_cursor_state"))return instance->sequenceCursorState(buffer,bufferLength);
    if (!std::strcmp(key,"seq_gen_state"))return instance->sequenceGenerateState(buffer,bufferLength);
    if (!std::strcmp(key,"seq_sound_state"))return instance->formatSequenceSoundState(buffer,bufferLength);
    if (!std::strcmp(key,"mixer_state"))return instance->outputMixerState(buffer,bufferLength);
    if (!std::strcmp(key,"seq_state")){instance->serviceSequenceTypes();return instance->sequenceState(buffer,bufferLength);}
    if (instance->sequenceKeyKnown(key))return std::snprintf(buffer,bufferLength,"%.9g",instance->sequenceParameterValue(key));
    if (std::strcmp(key, "split_mode") == 0) return std::snprintf(buffer,bufferLength,"%d",instance->performanceMode());
    if (std::strcmp(key, "split_return_mode") == 0) return std::snprintf(buffer,bufferLength,"%d",instance->copyReturnMode());
    if (std::strcmp(key, "split_focus") == 0) return std::snprintf(buffer,bufferLength,"%d",instance->splitFocus);
    if (std::strcmp(key, "part_mute") == 0) return std::snprintf(buffer,bufferLength,"%d",instance->splitEnabled?instance->settingsForPart(instance->splitFocus).muted:instance->sequenceLive.mix.strips[0].muted?1:0);
    if (std::strcmp(key, "split_state") == 0) return instance->formatSplitState(buffer,bufferLength);
    if (std::strcmp(key, "material_layout") == 0) {
        const auto layout = instance->materialPrograms[instance->selectedLane].layout;
        return std::snprintf(buffer, bufferLength, "%d,%zu,%u,%u", instance->activeClip,
            instance->selectedLane + 1, unsigned(layout.order), unsigned(layout.fill));
    }
    if (std::strcmp(key, "material_state") == 0) return instance->formatMaterialState(buffer,bufferLength);
    if (std::strcmp(key, "material_pad_state") == 0) return instance->formatMaterialPads(buffer,bufferLength);
    const int splitParameter = lockParameterIndex(key);
    if (splitParameter >= static_cast<int>(LockParameter::splitBlend)) return std::snprintf(buffer,bufferLength,"%.5f",lockedValue(controls,instance->outputGain,static_cast<std::size_t>(splitParameter)));
    if (!std::strcmp(key,"module_id"))return std::snprintf(buffer,bufferLength,"s3g-thru");
    // Manager's Tool tab uses this cheap revision/transport digest to avoid
    // its legacy full persistence-state fetch on every idle polling tick.
    // The custom panel keeps its own bounded live channel. Do not change the
    // state getter: explicit state/project saves still need the full format.
    if (!std::strcmp(key,"rui_poll"))return std::snprintf(buffer,bufferLength,"%llu:%d:%d:%d",
        static_cast<unsigned long long>(instance->persistentRevision),
        instance->clipPlaying||instance->clipRecording?1:0,
        instance->clipPlaying||instance->clipRecording?int(instance->clipPositionMs):0,
        int(std::lround(instance->playbackTempoBpm())));

    if (!std::strcmp(key,"composer_state"))return std::snprintf(buffer,bufferLength,"%d,%d",instance->composerOwned.load()?1:0,instance->composerPhase.load());
    if (std::strcmp(key, "state") == 0) {
        return instance->serializeState(buffer, bufferLength);
    }
    if (std::strcmp(key, "persistence") == 0) return std::snprintf(
        buffer, bufferLength, "%d,%d", instance->persistenceEnabled ? 1 : 0,
        instance->persistenceRestored ? 1 : 0);
    if (std::strcmp(key, "performance_state") == 0) return std::snprintf(
        buffer, bufferLength, "%llu,%llu",
        static_cast<unsigned long long>(instance->maximumRenderMicros.load(
            std::memory_order_relaxed)),
        static_cast<unsigned long long>(instance->renderOverruns.load(
            std::memory_order_relaxed)));
    if(std::strcmp(key,"render_timing_state")==0)return std::snprintf(buffer,bufferLength,"%d,%llu,%llu,%llu",
        instance->renderCpuClockAvailable.load(std::memory_order_relaxed)?1:0,
        static_cast<unsigned long long>(instance->maximumRenderCpuMicros.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(instance->maximumRenderWaitMicros.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(instance->renderCpuOverruns.load(std::memory_order_relaxed)));
    if (std::strcmp(key, "callback_performance_state") == 0) return std::snprintf(
        buffer, bufferLength, "%llu,%llu,%llu,%llu",
        static_cast<unsigned long long>(instance->maximumControlMicros.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(instance->maximumQueryMicros.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(instance->maximumWorkMicros.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(instance->workOverruns.load(std::memory_order_relaxed)));
    if (std::strcmp(key, "background_state") == 0) return std::snprintf(
        buffer, bufferLength, "%d,%d,%u,%d,%d",
        instance->persistenceJob.load(std::memory_order_acquire),
        instance->laneJob.load(std::memory_order_acquire), instance->pendingCaptureSaveMask,
        instance->persistentStateDirty ? 1 : 0, instance->recordStartPending ? 1 : 0);
    if (std::strcmp(key, "limiter_state") == 0) return std::snprintf(
        buffer, bufferLength, "%.2f,%.2f",
        instance->limiterReductionDb.load(std::memory_order_relaxed),
        instance->limiterMaximumReductionDb.load(std::memory_order_relaxed));
    if (std::strcmp(key, "memory_state") == 0) return std::snprintf(
        buffer, bufferLength, "%zu,%zu,%zu",
        instance->planeCapacityFrames * kChannelCount * sizeof(float),
        instance->planeCapacityFrames * kChannelCount * sizeof(float),
        instance->planeCapacityFrames * sizeof(float));
    if (std::strcmp(key, "chain_state") == 0) return std::snprintf(
        buffer, bufferLength, "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
        instance->chainEnabled ? 1 : 0, instance->chainPosition,
        instance->chainRepeat, instance->chainEditSlot,
        instance->chainNextSlot,instance->chainBankIndex,instance->currentChain().loop?0:instance->currentChain().stop?2:1,instance->chainAdvanceRequested?1:0,instance->chainPlayBank,instance->chainLaunchBank,instance->chainLaunchSlot);
    if (std::strcmp(key, "chain_entries") == 0) {
        return instance->formatClipChain(buffer, bufferLength);
    }
    if (std::strcmp(key, "undo_available") == 0) return std::snprintf(
        buffer, bufferLength, "%d", instance->undoAvailable || instance->composerUndoReady.load() ? 1 : 0);
    if (std::strcmp(key, "clip_bank_state") == 0) {
        const std::uint64_t mask = instance->occupiedClipMask();
        return std::snprintf(buffer, bufferLength, "%d,%d,%u,%u",
            instance->activeClip, instance->queuedClip,
            static_cast<unsigned>(mask & 0xffffffffu),
            static_cast<unsigned>(mask >> 32u));
    }
    if (std::strcmp(key, "material_folder_result") == 0) {
        const auto& result = instance->materialFolderResult;
        const auto status = result.status.load(std::memory_order_acquire);
        return std::snprintf(buffer, bufferLength, "%u,%d,%d,%d,%s", result.request,
            result.clip, result.lane, static_cast<int>(status),
            status == SampleLoadState::error ? result.error.data() : "");
    }
    if (std::strcmp(key, "sample_load_state") == 0) {
        const int loadState = instance->sampleLoadState.load(
            std::memory_order_acquire);
        int progress = 0;
        if (loadState == static_cast<int>(SampleLoadState::complete)) {
            progress = 1000;
        } else if (loadState == static_cast<int>(SampleLoadState::copying)
                   && instance->sampleStageFrames != 0u) {
            progress = static_cast<int>(std::min<std::size_t>(1000u,
                instance->sampleCopyFrame * 1000u / instance->sampleStageFrames));
        }
        return std::snprintf(buffer, bufferLength, "%d,%d,%d,%s",
            loadState, instance->sampleRequestLane + 1, progress,
            loadState == static_cast<int>(SampleLoadState::error)
                ? instance->sampleLoadError.data()
                : instance->sampleLoadedName.data());
    }
    if (std::strcmp(key, "clip_prepare_state") == 0) return std::snprintf(
        buffer, bufferLength, "%d,%d",
        instance->clipPrepareState.load(std::memory_order_acquire),
        instance->clipPrepareRequest.load(std::memory_order_relaxed));
    if (std::strcmp(key, "lane_source") == 0) return copyText(
        instance->laneSourceLabels[instance->selectedLane].data(),
        buffer, bufferLength);
    if (std::strcmp(key, "lane_source_path") == 0) return copyText(
        instance->currentLaneSourcePaths[instance->selectedLane].data(),
        buffer, bufferLength);
    if (std::strcmp(key, "last_error") == 0) return copyText(
        instance->lastError.data(), buffer, bufferLength);
    if (std::strcmp(key, "lane_source_state") == 0) {
        const char* kinds[] { "FILE", "CAPTURE", "EMPTY" };
        const int loadState = instance->sampleLoadState.load(
            std::memory_order_acquire);
        const bool selectedLoad = instance->sampleRequestLane
            == static_cast<int>(instance->selectedLane);
        const bool loading = selectedLoad
            && loadState >= static_cast<int>(SampleLoadState::requested)
            && loadState <= static_cast<int>(SampleLoadState::copying);
        const bool missing = selectedLoad
            && loadState == static_cast<int>(SampleLoadState::error);
        LaneSourceKind ownership = instance->currentLaneSourceKinds[
            instance->selectedLane];
        if (instance->activeClip >= 0
            && instance->activeClip < static_cast<int>(kClipSlotCount)) {
            ownership = instance->clipSlots[static_cast<std::size_t>(
                instance->activeClip)].laneSourceKinds[
                    instance->selectedLane];
        }
        const auto kind = static_cast<std::size_t>(ownership);
        return std::snprintf(buffer, bufferLength, "%s:%s",
            loading ? "LOADING" : (missing ? "MISSING"
                : (kind < 3u ? kinds[kind] : "MISSING")),
            instance->laneSourceLabels[instance->selectedLane].data());
    }

    if (std::strcmp(key, "locus") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.locus);
    if (std::strcmp(key, "field") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.field);
    if (std::strcmp(key, "speed") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.speed);
    if (std::strcmp(key, "manual_lane") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.manualLane + 1.0f);
    if (std::strcmp(key, "lane_cycles") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.laneCycles);
    if (std::strcmp(key, "stack_scan_paused") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->stackScanPaused ? 1 : 0);
    if (std::strcmp(key, "clip_stack_hold") == 0) return std::snprintf(
        buffer, bufferLength, "%d", instance->clipPlaying
            && instance->clipControls.laneScanPaused ? 1 : 0);
    if (std::strcmp(key, "glitch_buffer_lock") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->glitchBufferLocked ? 1 : 0);
    if (std::strcmp(key, "algorithm") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.algorithm));
    if (std::strcmp(key, "sample_mode") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.sampleMode));
    if (std::strcmp(key, "slice_region_mode") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.sampleRegionMode));
    if (std::strcmp(key, "slice_regions") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.sampleRegionCount);
    if (std::strcmp(key, "pad_mode") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(instance->padMode));
    if (std::strcmp(key, "scale") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(instance->padScale));
    if (std::strcmp(key, "lane_variation") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(instance->laneVariation));
    if (std::strcmp(key, "preview_route") == 0) return std::snprintf(buffer,bufferLength,"%d",instance->previewRoute);
    if (std::strcmp(key, "save_status") == 0) return std::snprintf(buffer,bufferLength,"%d",instance->saveStatus());
    if (std::strcmp(key, "mix_status") == 0) return instance->mixStatus(buffer,bufferLength);
    if (std::strcmp(key, "preview_level") == 0) return std::snprintf(buffer, bufferLength, "%.4f", instance->previewLevel);
    if (std::strcmp(key, "clip_rate") == 0) { const ClipSlot* clip = instance->activeClipSlot(); return std::snprintf(buffer, bufferLength, "%.4f", clip ? clip->clipRate : 1.0f); }
    if(std::strcmp(key,"clip_clear_recording")==0)return std::snprintf(buffer,bufferLength,"0");
    if (std::strcmp(key, "clip_record_mode") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(instance->clipRecordMode));
    if (std::strcmp(key, "clip_timing") == 0) { const ClipSlot* clip = instance->activeClipSlot(); return std::snprintf(buffer, bufferLength, "%d", clip ? static_cast<int>(clip->timingMode) : 0); }
    if (std::strcmp(key, "launch_quantize") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(instance->launchQuantize));
    if (std::strcmp(key, "clip_state") == 0) { const ClipSlot* clip = instance->activeClipSlot(); const std::uint32_t duration = clip ? clip->clipDurationMs : 0u; const int position = duration != 0u ? static_cast<int>(std::lround(clampValue(instance->clipPositionMs / static_cast<double>(duration), 0.0, 1.0) * 1000.0)) : 0; return std::snprintf(buffer, bufferLength, "%d,%d,%d,%d,%u,%u,%u,%d,%d,%d,%d,%d,%.7g,%d,%d", instance->clipRecording ? 1 : 0, instance->clipPlaying ? 1 : 0, instance->clipReplacing ? 0 : 1, position, duration, clip ? static_cast<unsigned>(clip->clipNoteCount) : 0u, clip ? static_cast<unsigned>(clip->clipPointCount) : 0u, clip ? static_cast<int>(std::lround(clip->clipRate * 1000.0f)) : 1000, instance->clipLaunchPending ? 1 : 0, clip ? static_cast<int>(clip->timingMode) : 0, clip ? static_cast<int>(std::lround(clip->recordedTempoBpm * 100.0f)) : 12000, clip ? static_cast<int>(std::lround(clip->recordedBeats * 1000.0f)) : 0, double(instance->playbackTempoBpm()),instance->timingFlags(),static_cast<int>(instance->clipRecordMode)); }
    if (std::strcmp(key, "clip_take_state") == 0) { const ClipSlot* clip = instance->activeClipSlot(); return std::snprintf(buffer, bufferLength, "%u,%d,%u", clip ? static_cast<unsigned>(clip->takeCount) : 0u, clip && clip->takeCount > 1u && !instance->clipRecording ? 1 : 0, instance->clipRecording ? static_cast<unsigned>(instance->clipRecordingTake + 1u) : 0u); }
    if (std::strcmp(key, "clip_capacity_state") == 0) { const ClipSlot* clip = instance->activeClipSlot(); return std::snprintf(buffer, bufferLength, "%u,%u,%u,%u,%d,%d", clip ? static_cast<unsigned>(clip->clipNoteCount) : 0u, static_cast<unsigned>(kClipNoteCapacity), clip ? static_cast<unsigned>(clip->clipPointCount) : 0u, static_cast<unsigned>(kClipPointCapacity), clip && clip->noteCapacityReached ? 1 : 0, clip && clip->pointCapacityReached ? 1 : 0); }
    if (std::strcmp(key, "join") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.join);
    if (std::strcmp(key, "output_gain") == 0) return std::snprintf(buffer, bufferLength, "%.4f", instance->outputGain);
    if (std::strcmp(key, "polyphony_comp") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->polyphonyCompensation ? 1 : 0);
    if (std::strcmp(key, "amp_attack") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.ampAttackMs);
    if (std::strcmp(key, "amp_decay") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.ampDecayMs);
    if (std::strcmp(key, "amp_sustain") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.ampSustain * 100.0f);
    if (std::strcmp(key, "amp_release") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.ampReleaseMs);
    if (std::strcmp(key, "pressure_mode") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->pressureMode);
    if (std::strcmp(key, "hold_release_ms") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->holdReleaseMs);
    if (std::strcmp(key, "shift_held") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->shiftHeld ? 1 : 0);
    if (std::strcmp(key, "root_note") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->rootNote);
    if (std::strcmp(key, "pad_octave") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->padOctave);
    if (std::strcmp(key, "performance_lane") == 0) return std::snprintf(buffer, bufferLength, "%.4f", instance->performanceLane + 1.0f);
    if (std::strcmp(key, "active_note") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->activeNote);
    if (std::strcmp(key, "record_lane") == 0) return std::snprintf(buffer, bufferLength, "%u", static_cast<unsigned>(instance->selectedLane + 1u));
    if (std::strcmp(key, "record_source") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->recordSource);
    if (std::strcmp(key, "record_gain") == 0) return std::snprintf(buffer, bufferLength, "%.4f", instance->recordGain);
    if (std::strcmp(key, "monitor_level") == 0) return std::snprintf(buffer, bufferLength, "%.4f", instance->monitorLevel);
    if (std::strcmp(key, "record_gate") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->audioRecording() ? 1 : 0);
    if (std::strcmp(key, "clear_lane") == 0) return std::snprintf(buffer, bufferLength, "0");
    if (std::strcmp(key, "sample_trim_start") == 0) return std::snprintf(buffer, bufferLength, "%.4f", instance->sampleTrimStart);
    if (std::strcmp(key, "sample_trim_end") == 0) return std::snprintf(buffer, bufferLength, "%.4f", instance->sampleTrimEnd);
    if (std::strcmp(key, "sample_reverse") == 0 || std::strcmp(key, "sample_normalize") == 0 || std::strcmp(key, "sample_fade") == 0 || std::strcmp(key, "sample_trim_apply") == 0) return std::snprintf(buffer, bufferLength, "0");
    if (std::strcmp(key, "clip_playing") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->clipPlaying ? 1 : 0);
    if (!std::strcmp(key,"warp_state"))return instance->formatWarpState(buffer,bufferLength);
    float warpValue=0;if(instance->warpParameterValue(key,warpValue))return std::snprintf(buffer,bufferLength,"%.8g",double(warpValue));
    if (std::strcmp(key, "tempo_bpm") == 0) return std::snprintf(buffer, bufferLength, "%.2f", instance->tempoBpm);
    if (std::strcmp(key, "tempo_swing") == 0) return std::snprintf(buffer, bufferLength, "%.2f", instance->tempoSwing * 100.0f);
    if (std::strcmp(key, "chain_enabled") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->chainEnabled ? 1 : 0);
    if (std::strcmp(key, "chain_slot") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->chainEditSlot + 1);
    if (std::strcmp(key, "chain_clip") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(instance->clipChain()[static_cast<std::size_t>(instance->chainEditSlot)].clip) + 1);
    if (std::strcmp(key, "chain_repeats") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(instance->clipChain()[static_cast<std::size_t>(instance->chainEditSlot)].repeats));

    if (std::strcmp(key, "motion_mode") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.motion));
    if (std::strcmp(key, "motion_sound") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.motionSound));
    if (std::strcmp(key, "motion_rate") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.motionSoundRateHz);
    if (std::strcmp(key, "motion_rate_basis") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.motionRateBasis));
    if (std::strcmp(key, "motion_path_rate") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.motionPathRate);
    if (std::strcmp(key, "motion_step") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.motionStep);
    if (std::strcmp(key, "motion_seed") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.motionSeed);
    if (std::strcmp(key, "motion_travel") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.motionTravel);
    if (std::strcmp(key, "motion_jitter") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.motionJitter);
    if (std::strcmp(key, "packet_duty") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.packetDuty * 100.0f);
    if (std::strcmp(key, "motor_rate") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.motorRateHz);
    if (std::strcmp(key, "motor_symmetry") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.motorSymmetry * 100.0f);
    if (std::strcmp(key, "motor_shape") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.motorShape));
    if (std::strcmp(key, "segment_trigger") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.segmentTrigger));
    if (std::strcmp(key, "segment_overlap") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.segmentOverlap));
    if (std::strcmp(key, "segment_layers") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.segmentLayerLimit);
    if (std::strcmp(key, "segment_rate") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.segmentRateHz);
    if (std::strcmp(key, "segment_repeats") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.segmentRepeats);
    if (std::strcmp(key, "segment_step") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.segmentStep);
    if (std::strcmp(key, "segment_pitch") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.segmentPitchScatter);
    if (std::strcmp(key, "segment_level") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.segmentLevelVariation);
    if (std::strcmp(key, "segment_curve") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.segmentIntervalCurve);
    if (std::strcmp(key, "lanes_mode") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.lanes));
    if (std::strcmp(key, "lane_path") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.lanePath));
    if (std::strcmp(key, "lane_blend") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.laneBlend));
    if (std::strcmp(key, "lane_path_shape") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.lanePathShape));
    if (std::strcmp(key, "lane_path_offset") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.lanePathOffset);
    if (std::strcmp(key, "lane_path_skew") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.lanePathSkew);
    if (std::strcmp(key, "lane_path_curve") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.lanePathCurve);
    if (std::strcmp(key, "lane_slew") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.laneSlewMs);
    if (std::strcmp(key, "lanes_stretch") == 0) return std::snprintf(buffer, bufferLength, "%d", controls.lanesStretch ? 1 : 0);
    if (std::strcmp(key, "stretch_ratio") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.lanesStretchRatio);
    if (std::strncmp(key, "lane_", 5u) == 0 && std::strlen(key) == 11u && std::strcmp(key + 6, "_gain") == 0) {
        const int lane = key[5] - '1';
        if (lane >= 0 && lane < 4) return std::snprintf(buffer, bufferLength, "%.4f", controls.laneGains[lane]);
    }
    if (std::strcmp(key, "grain_mode") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.grains));
    if (std::strcmp(key, "grain_size") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.grainSizeMs);
    if (std::strcmp(key, "grain_density") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.grainDensityHz);
    if (std::strcmp(key, "grain_quality") == 0) return std::snprintf(buffer, bufferLength, "%d", instance->grainVoiceLimit == 4u ? 0 : (instance->grainVoiceLimit == 8u ? 1 : 2));
    if (std::strcmp(key, "grain_pitch") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.grainPitch);
    if (std::strcmp(key, "grain_window") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.grainWindow));
    if (std::strcmp(key, "grain_spread") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.grainStereoSpread);
    if (std::strcmp(key, "grain_spray") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.grainSpray);
    if (std::strcmp(key, "grain_bias") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.grainBias));
    if (std::strcmp(key, "grain_pitch_spray") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.grainPitchSpray);
    if (std::strcmp(key, "grain_reverse") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.grainReverseChance * 100.0f);
    if (std::strcmp(key, "grain_size_variation") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.grainSizeVariation);
    if (std::strcmp(key, "grain_level_variation") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.grainLevelVariation);
    if (std::strcmp(key, "grain_timing") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.grainTiming));
    if (std::strcmp(key, "grain_timing_scatter") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.grainTimingScatter);
    if (std::strcmp(key, "grain_envelope_skew") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.grainEnvelopeSkew);
    if (std::strcmp(key, "grain_process") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.grainProcess));
    if (std::strcmp(key, "grain_process_amount") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.grainProcessAmount);
    if (std::strcmp(key, "grain_regions") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.grainRegionCount);
    if (std::strcmp(key, "grain_advance") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.grainAdvance));
    if (std::strcmp(key, "long_grain_mode") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.longGrainMode));
    if (std::strcmp(key, "long_grain_length") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.longGrainLengthMs);
    if (std::strcmp(key, "long_grain_layers") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.longGrainLayers);
    if (std::strcmp(key, "long_grain_pitch") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.longGrainPitch);
    if (std::strcmp(key, "long_grain_shape") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.longGrainShape));
    if (std::strcmp(key, "long_grain_edge") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.longGrainEdgeMs);
    if (std::strcmp(key, "long_grain_spread") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.longGrainSpread);
    if (std::strcmp(key, "long_grain_reverse") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.longGrainReverseChance * 100.0f);
    if (std::strcmp(key, "long_grain_spray") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.longGrainSpray);
    if (std::strcmp(key, "long_grain_bias") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.longGrainBias));
    if (std::strcmp(key, "long_grain_duration_variation") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.longGrainDurationVariation);
    if (std::strcmp(key, "long_grain_pitch_spray") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.longGrainPitchSpray);
    if (std::strcmp(key, "long_grain_level_variation") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.longGrainLevelVariation);
    if (std::strcmp(key, "long_grain_phase") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.longGrainPhaseSpread);
    if (std::strcmp(key, "long_grain_advance") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.longGrainAdvance));
    if (std::strcmp(key, "waveset_group") == 0) return std::snprintf(buffer, bufferLength, "%d", controls.wavesetGroup >= 32.0f ? 5 : (controls.wavesetGroup >= 16.0f ? 4 : (controls.wavesetGroup >= 8.0f ? 3 : (controls.wavesetGroup >= 4.0f ? 2 : (controls.wavesetGroup >= 2.0f ? 1 : 0)))));
    if (std::strcmp(key, "waveset_repeats") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.wavesetRepeats);
    if (std::strcmp(key, "waveset_stride") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.wavesetStride);
    if (std::strcmp(key, "waveset_advance") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.wavesetAdvance));
    if (std::strcmp(key, "waveset_direction") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.wavesetDirection));
    if (std::strcmp(key, "waveset_process") == 0) return std::snprintf(buffer, bufferLength, "%u", static_cast<unsigned>(Engine::wavesetProcessIndex(controls.wavesetProcess)));
    if (std::strcmp(key, "waveset_amount") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.wavesetProcessAmount * 100.0f);
    if (std::strcmp(key, "waveset_detail") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.wavesetDetail));
    if (std::strcmp(key, "cutups_mode") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.cutups));
    if (std::strcmp(key, "cut_clock") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.cutClock));
    if (std::strcmp(key, "cut_division") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.cutDivision));
    if (std::strcmp(key, "cut_rate") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.cutRateHz);
    if (std::strcmp(key, "cut_time_variation") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.cutTimeVariation);
    if (std::strcmp(key, "cut_gate") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.cutGate * 100.0f);
    if (std::strcmp(key, "cut_join") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.cutJoinMs);
    if (std::strcmp(key, "cut_regions") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.cutRegionCount);
    if (std::strcmp(key, "cut_repeats") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.cutRepeats);
    if (std::strcmp(key, "cut_reverse") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.cutReverseChance * 100.0f);
    if (std::strcmp(key, "cut_pitch_variation") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.cutPitchVariation);
    if (std::strcmp(key, "cut_level_variation") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.cutLevelVariation);
    if (std::strcmp(key, "cut_lane_advance") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.cutLaneAdvance));
    if (std::strcmp(key, "cut_lane_order") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.cutLaneOrder));
    if (std::strcmp(key, "cut_poly_path") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.cutPolyPath));
    if (std::strcmp(key, "cut_region_mode") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.cutRegionMode));
    if (std::strcmp(key, "glitch_mode") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.glitchMode));
    if (std::strcmp(key, "glitch_clock") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.glitchClock));
    if (std::strcmp(key, "glitch_division") == 0) return std::snprintf(buffer, bufferLength, "%d", static_cast<int>(controls.glitchDivision));
    if (std::strcmp(key, "glitch_rate") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.glitchRateHz);
    if (std::strcmp(key, "glitch_slice") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.glitchSliceMs);
    if (std::strcmp(key, "glitch_repeats") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.glitchRepeats);
    if (std::strcmp(key, "glitch_chance") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.glitchChance * 100.0f);
    if (std::strcmp(key, "glitch_mix") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.glitchMix * 100.0f);
    if (std::strcmp(key, "glitch_steps") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.glitchSteps);
    if (std::strcmp(key, "glitch_pulses") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.glitchPulses);
    if (std::strcmp(key, "glitch_rotate") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.glitchRotate);
    if (std::strcmp(key, "glitch_jump") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.glitchJumpMs);
    if (std::strcmp(key, "glitch_pitch") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.glitchPitch);
    if (std::strcmp(key, "glitch_reverse") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.glitchReverseChance * 100.0f);
    if (std::strcmp(key, "glitch_decay") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.glitchDecay * 100.0f);
    if (std::strcmp(key, "glitch_seed") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.glitchSeed);
    if (std::strcmp(key, "effect_reverb_algo") == 0) return std::snprintf(buffer, bufferLength, "%.5f", lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbAlgorithm)));
    if (std::strcmp(key, "effect_reverb_decay") == 0) return std::snprintf(buffer, bufferLength, "%.5f", lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbDecay)));
    if (std::strcmp(key, "effect_reverb_pre") == 0) return std::snprintf(buffer, bufferLength, "%.5f", lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbPre)));
    if (std::strcmp(key, "effect_reverb_damp") == 0) return std::snprintf(buffer, bufferLength, "%.5f", lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbDamp)));
    if (std::strcmp(key, "effect_reverb_diff") == 0) return std::snprintf(buffer, bufferLength, "%.5f", lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbDiff)));
    if (std::strcmp(key, "effect_reverb_mod") == 0) return std::snprintf(buffer, bufferLength, "%.5f", lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbMod)));
    if (std::strcmp(key, "effect_reverb_width") == 0) return std::snprintf(buffer, bufferLength, "%.5f", lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbWidth)));
    if (std::strcmp(key, "effect_reverb_mix") == 0) return std::snprintf(buffer, bufferLength, "%.5f", lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectReverbMix)));
    if (std::strcmp(key, "effect_order") == 0) return std::snprintf(buffer, bufferLength, "%.5f", lockedValue(controls, instance->outputGain, static_cast<std::size_t>(LockParameter::effectOrder)));
    if (std::strcmp(key, "effect_tone") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.effectTone);
    if (std::strcmp(key, "effect_drive") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.effectDrive);
    if (std::strcmp(key, "effect_bits") == 0) return std::snprintf(buffer, bufferLength, "%.4f", controls.effectBits);
    if (std::strcmp(key, "effect_rate") == 0) return std::snprintf(buffer, bufferLength, "%.0f", controls.effectRate);
    if (std::strcmp(key, "effect_delay") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectDelayMs);
    if (std::strcmp(key, "effect_feedback") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectFeedback * 100.0f);
    if (std::strcmp(key, "effect_width") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectWidth * 100.0f);
    if (std::strcmp(key, "effect_mix") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectMix * 100.0f);
    if (std::strcmp(key, "effect_cross_pan") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectCrossPan * 100.0f);
    if (std::strcmp(key, "effect_rotary_rate") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectRotaryRateHz);
    if (std::strcmp(key, "effect_rotary_depth") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectRotaryDepth * 100.0f);
    if (std::strcmp(key, "effect_rotary_mix") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectRotaryMix * 100.0f);
    if (std::strcmp(key, "effect_rotary_ramp") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectRotaryRampMs);
    if (std::strcmp(key, "effect_rotary_balance") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectRotaryBalance * 100.0f);
    if (std::strcmp(key, "effect_rotary_crossover") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectRotaryCrossoverHz);
    if (std::strcmp(key, "effect_rotary_spread") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectRotarySpread * 100.0f);
    if (std::strcmp(key, "effect_tape_format") == 0) return std::snprintf(buffer, bufferLength, "%d", controls.effectTapeFormat);
    if (std::strcmp(key, "effect_tape_drive") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectTapeDrive * 100.0f);
    if (std::strcmp(key, "effect_tape_wow_rate") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectTapeWowRateHz);
    if (std::strcmp(key, "effect_tape_wow_depth") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectTapeWowDepth * 100.0f);
    if (std::strcmp(key, "effect_tape_flutter_rate") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectTapeFlutterRateHz);
    if (std::strcmp(key, "effect_tape_flutter_depth") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectTapeFlutterDepth * 100.0f);
    if (std::strcmp(key, "effect_tape_hiss") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectTapeHissDb);
    if (std::strcmp(key, "effect_tape_mix") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectTapeMix * 100.0f);
    if (std::strcmp(key, "effect_tape_age") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectTapeAge * 100.0f);
    if (std::strcmp(key, "effect_tape_crinkle") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectTapeCrinkle * 100.0f);
    if (std::strcmp(key, "effect_tape_mechanics") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectTapeMechanics * 100.0f);
    if (std::strcmp(key, "effect_tape_inertia") == 0) return std::snprintf(buffer, bufferLength, "%.2f", controls.effectTapeInertia * 100.0f);
    return -1;
}

#include "thru_ui_poll.inc"

int formatEditorState(void* opaque, char* buffer, int bufferLength, int chunk)
{
    auto* instance = static_cast<ThruInstance*>(opaque);
    if (!instance || !buffer || bufferLength < 1) return -1;
    // UI refreshes use at most 64 scalar getters per synchronous transaction.
    // Schwung serves successive requests on separate audio callbacks. Keep the
    // full snapshot for explicit readers; both paths retain identical units.
    static constexpr const char* extraKeys[] {
        "warp_enabled",
        "warp_cycle",
        "warp1_type",
        "warp1_from",
        "warp1_to",
        "warp1_div",
        "warp1_shape",
        "warp1_grid",
        "warp1_pulses",
        "warp1_mix",
        "warp2_type",
        "warp2_from",
        "warp2_to",
        "warp2_div",
        "warp2_shape",
        "warp2_grid",
        "warp2_pulses",
        "warp2_mix",
        "warp3_type",
        "warp3_from",
        "warp3_to",
        "warp3_div",
        "warp3_shape",
        "warp3_grid",
        "warp3_pulses",
        "warp3_mix",
        "warp4_type",
        "warp4_from",
        "warp4_to",
        "warp4_div",
        "warp4_shape",
        "warp4_grid",
        "warp4_pulses",
        "warp4_mix",
        "voice_engine_assign", "voice_engine_depth", "voice_engine_octave", "voice_engine_position", "voice_engine_stack", "voice_engine_pan",
        "voice_engine_active", "voice_engine_mode", "voice_engine_order", "voice_engine_edit",
        "voice_engine_1", "voice_engine_2", "voice_engine_3", "voice_engine_4",
        "voice_engine_5", "voice_engine_6", "voice_engine_7", "voice_engine_8",
        "split_mode",
        "split_focus",
        "part_mute",
        "bank_master_rate", "bank_pan", "bank_play", "bank_choke", "bank_record_source",
        "reson_density", "polyphony_comp", "voice_mode", "bank_slot", "bank_start", "bank_end", "bank_rate", "bank_reverse", "bank_level", "bank_attack", "bank_release", "bank_fade",
        "grain_quality",
        "pad_mode",
        "lane_variation",
        "preview_level", "preview_route",
        "pressure_mode",
        "root_note",
        "scale",
        "record_gain",
        "record_source",
        "monitor_level",
        "clip_rate",
        "clip_record_mode",
        "clip_timing",
        "launch_quantize",
        "tempo_bpm",
        "tempo_swing",
        "hold_release_ms",
        "midi_control_mode",
        "midi_cc_channel",
        "midi_cc_base",
        "midi_takeover",
        "midi_control_part",
        "midi_note_route", "midi_note_channel", "midi_bend_range", "midi_mod_target", "midi_velocity_depth", "midi_sync_source", "midi_sync_transport",
        "wind_enabled", "wind_amp", "wind_curve", "wind_smooth", "wind_color", "wind_depth",
        "chain_enabled",
        "chain_bank", "chain_end",
        "chain_slot",
        "chain_clip",
        "chain_repeats",
        "sample_trim_start",
        "sample_trim_end",
        "pad_octave",
        "record_lane",
        "stack_scan_paused",
        "glitch_buffer_lock",
        "pattern_fade_lookahead",
    };
    constexpr int perChunk=64;
    constexpr int total=kLockParameterCount+sizeof(extraKeys)/sizeof(*extraKeys);
    constexpr int chunks=(total+perChunk-1)/perChunk;
    if(chunk>=chunks||chunk < -1){buffer[0]=0;return -1;}
    const int first=chunk<0?0:chunk*perChunk,last=chunk<0?total:first+perChunk;
    int at=0,index=0;bool ok=true,comma=false;
    const auto append=[&](const char* format,auto... values) {
        if (!ok) return;
        const int n=std::snprintf(buffer+at,static_cast<std::size_t>(bufferLength-at),format,values...);
        if (n<0 || n>=bufferLength-at) { ok=false;return; }
        at+=n;
    };
    if(chunk<0)append("%s","{\"v\":1,\"values\":{");
    else append("{\"v\":1,\"chunk\":%d,\"chunks\":%d,\"owner\":%d,\"clip\":%d,\"values\":{",
        chunk,chunks,instance->performanceMode()*4+instance->splitFocus,instance->activeClip);
    const auto parameter=[&](const char* key) {
        // Keep legacy full snapshots within 8KB. Warp values are a compact
        // vector there; normal chunk readers retain all named scalar keys.
        if(chunk<0&&!std::strncmp(key,"warp",4))return;
        const int slot=index++;if(slot<first||slot>=last)return;
        char value[64] {};
        const int n=getParamValue(opaque,key,value,sizeof(value));
        char* end=nullptr;const float number=std::strtof(value,&end);
        if (n<1 || n>=static_cast<int>(sizeof(value)) || end==value || *end!='\0' || !std::isfinite(number)) { ok=false;return; }
        append("%s\"%s\":%s",comma?",":"",key,value);comma=true;
    };
    for (const auto* key:kLockParameterKeys) parameter(key);
    for (const auto* key:extraKeys) parameter(key);
    char split[1024] {},voices[64] {};
    const int splitLength=instance->formatSplitState(split,sizeof(split));
    const int voiceLength=getParamValue(opaque,"voice_algorithms",voices,sizeof(voices));
    if (splitLength<1 || splitLength>=static_cast<int>(sizeof(split))
        || voiceLength<1 || voiceLength>=static_cast<int>(sizeof(voices))) ok=false;
    append("},\"split\":%s,\"voices\":\"%s\"",split,voices);
    if(chunk<0){const auto* clip=instance->activeClipSlot();const s3g_thru_warp::Config straight{};const auto& cfg=clip?clip->warps:straight;
        append(",\"warps\":[%d,%d",cfg.enabled?1:0,cfg.cycle);for(const auto& pass:cfg.stages)for(int f=0;f<8;++f)append(",%.8g",double(s3g_thru_warp::value(pass,f)));append("%s","]");}
    if(chunk<=0){append("%s",",\"source\":[");for(int f=0;f<s3g_thru_source::fields;++f)append(f?",%.9g":"%.9g",double(instance->controls.sourceMotion.v[f]));append("%s","]");}
    append("%s","}");
    if (!ok) { buffer[0]='\0';return -1; }
    return at;
}

int getParam(void* opaque, const char* key, char* buffer, int bufferLength)
{
    auto* instance=static_cast<ThruInstance*>(opaque);
    if (!instance || !key || !buffer || bufferLength<1) return -1;
    CallbackWorkTimer callbackTimer(*instance,true);
    return getParamValue(opaque,key,buffer,bufferLength);
}

int getError(void* opaque, char* buffer, int bufferLength)
{
    const auto* instance = static_cast<const ThruInstance*>(opaque);
    if (!instance) return -1;
    return copyText(instance->lastError.data(), buffer, bufferLength);
}

bool readRenderCpuClock(timespec &value) {
#if defined(CLOCK_THREAD_CPUTIME_ID)
    return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &value) == 0;
#else
    (void)value;
    return false;
#endif
}
std::uint64_t elapsedNanos(const timespec &before, const timespec &after) {
    return static_cast<std::uint64_t>((after.tv_sec - before.tv_sec) * 1000000000ll +
                                      after.tv_nsec - before.tv_nsec);
}
void recordRenderTiming(ThruInstance &instance, int frames, std::uint64_t wallNanos,
                        std::uint64_t callbackNanos, bool cpuAvailable, std::uint64_t cpuNanos) {
    recordMaximum(instance.maximumRenderMicros, wallNanos / 1000u);
    recordMaximum(instance.maximumWorkMicros, (wallNanos + callbackNanos + 999u) / 1000u);
    const double deadline =
        static_cast<double>(frames) * 1000000000.0 / std::max(1.f, instance.sampleRate);
    // Compare nanoseconds directly: rounding a displayed microsecond upward
    // must not turn an on-time interval into a reported work miss.
    if (static_cast<double>(wallNanos) > deadline)
        instance.renderOverruns.fetch_add(1u, std::memory_order_relaxed);
    if (static_cast<double>(wallNanos + callbackNanos) > deadline)
        instance.workOverruns.fetch_add(1u, std::memory_order_relaxed);
    instance.renderCpuClockAvailable.store(cpuAvailable, std::memory_order_relaxed);
    if (cpuAvailable) {
        recordMaximum(instance.maximumRenderCpuMicros, (cpuNanos + 999u) / 1000u);
        recordMaximum(instance.maximumRenderWaitMicros,
                      (wallNanos > cpuNanos ? wallNanos - cpuNanos + 999u : 0u) / 1000u);
        if (static_cast<double>(cpuNanos) > deadline){
            instance.renderCpuOverruns.fetch_add(1u, std::memory_order_relaxed);
            if(instance.renderProfileEnabled){
                instance.renderProfileMiss=instance.renderProfileCurrent;
                instance.renderProfileMissTotal=0;
                for(auto ns:instance.renderProfileCurrent)instance.renderProfileMissTotal+=ns;
            }
        }
    }
}
void renderBlock(void *opaque, int16_t *output, int frames) {
    auto *instance = static_cast<ThruInstance *>(opaque);
    if (!output || frames <= 0)
        return;
    if (!instance) {
        std::memset(output, 0, static_cast<std::size_t>(frames) * 2u * sizeof(int16_t));
        return;
    }
    timespec before{}, after{}, cpuBefore{}, cpuAfter{};
    const auto callbacks = instance->pendingCallbackNanos.exchange(0u, std::memory_order_relaxed);
    clock_gettime(CLOCK_MONOTONIC, &before);
    const bool cpuStarted = readRenderCpuClock(cpuBefore);
    instance->render(output, frames);
    const bool cpuAvailable = cpuStarted && readRenderCpuClock(cpuAfter);
    clock_gettime(CLOCK_MONOTONIC, &after);
    recordRenderTiming(*instance, frames, elapsedNanos(before, after), callbacks, cpuAvailable,
                       cpuAvailable ? elapsedNanos(cpuBefore, cpuAfter) : 0u);
}

plugin_api_v2_t g_pluginApi {
    MOVE_PLUGIN_API_VERSION_2,
    createInstance,
    destroyInstance,
    onMidi,
    setParam,
    getParam,
    getError,
    renderBlock,
};

} // namespace

extern "C" S3G_THRU_EXPORT plugin_api_v2_t*
move_plugin_init_v2(const host_api_v1_t* host)
{
    g_host = host;
    return &g_pluginApi;
}

