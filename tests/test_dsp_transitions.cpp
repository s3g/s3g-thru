// Include the real module so its pre-compressor effects and preview routing
// can be measured without exposing test hooks in the device ABI.
#define S3G_THRU_STORAGE_TESTING 1
#define S3G_THRU_FADE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <filesystem>
#include <chrono>
#include <thread>
#include <fstream>
#include <cassert>
#include <string>
#include <vector>
#include "test_clip_format_helpers.h"

namespace {
struct CoreFixture {
    static constexpr std::size_t size = 8192u;
    Engine engine;
    s3g_daisy::ThruWavesetBank bank;
    std::array<std::array<float, size>, 4u> storage {};
    std::array<float, 4u> input {}, output {};
    std::array<const float*, 4u> inputs {};
    std::array<float*, 4u> outputs {};

    explicit CoreFixture(float sampleRate = 44100.0f)
    {
        for (std::size_t channel = 0u; channel < 4u; ++channel) {
            storage[channel].fill(0.6f);
            inputs[channel] = &input[channel];
            outputs[channel] = &output[channel];
        }
        assert(engine.prepare(sampleRate, storage[0u].data(), storage[1u].data(),
            storage[2u].data(), storage[3u].data(), size));
        assert(engine.adoptSource(size, 2u, sampleRate));
    }

    float render(const Engine::Controls& controls, std::size_t frames = 1u)
    {
        for (std::size_t frame = 0u; frame < frames; ++frame)
            engine.process(inputs.data(), outputs.data(), 1u, controls);
        assert(std::isfinite(output[0u]));
        return output[0u];
    }
};

void testRotaryCircularBoundary()
{
    auto instance=std::make_unique<ThruInstance>();
    for(const std::size_t capacity : {1105u,1107u,1202u,1204u}) {
        // The extra sentinel makes the former invalid read fail numerically
        // even without ASan, independent of the allocator's neighboring data.
        std::vector<float> buffer(capacity+1u);
        for(std::size_t i=0;i<capacity;++i)
            buffer[i]=static_cast<float>(i)/capacity-.5f;
        buffer[capacity]=123.0f;
        instance->rotaryDelayCapacity=capacity;
        for(const std::size_t write : {1u,100u,static_cast<unsigned>(capacity-2u)}) {
            instance->rotaryDelayWrite=write;
            const float at=static_cast<float>(write);
            for(const float lag : {at,std::nextafter(at,INFINITY),
                                  std::nextafter(at,0.0f),at+.125f,
                                  static_cast<float>(capacity-1u)}) {
                const double delay=std::clamp(static_cast<double>(lag),1.0,
                                             static_cast<double>(capacity-1u));
                double position=static_cast<double>(write)-delay;
                if(position<0)position+=capacity;
                const auto first=static_cast<std::size_t>(position);
                const auto second=(first+1u)%capacity;
                const float expected=buffer[first]+(buffer[second]-buffer[first])*
                    static_cast<float>(position-first);
                assert(std::abs(instance->readRotaryDelay(buffer.data(),lag)-expected)<.001f);
                // Per-part rotary calls this same reader after its startup guard.
                assert(std::abs(s3g_daisy::readRotaryDelaySample(
                    buffer.data(),capacity,write,lag)-expected)<.001f);
            }
        }
        instance->rotaryDelayWrite=100u;
        assert(instance->readRotaryDelay(buffer.data(),NAN)==
               instance->readRotaryDelay(buffer.data(),static_cast<float>(capacity-1u)));
    }
    std::puts("s3g Thru rotary circular-boundary regression: PASS");
}

void testRetargetedReaders()
{
    auto f = std::make_unique<CoreFixture>();
    Engine::Controls c;
    c.algorithm = Engine::PlaybackAlgorithm::sample;
    c.sampleMode = Engine::SampleMode::loop;
    f->render(c, 4096u);
    c.sampleMode = Engine::SampleMode::reverse;
    float previous = f->render(c, 110u);
    c.sampleMode = Engine::SampleMode::loop;
    for (std::size_t frame = 0u; frame < 4096u; ++frame) {
        // Return to the source, then retarget again during fade-up/fade-down.
        if (frame == 240u) c.sampleMode = Engine::SampleMode::pingPong;
        if (frame == 340u) c.sampleMode = Engine::SampleMode::loop;
        const float sample = f->render(c);
        assert(std::abs(sample - previous) < 0.006f);
        previous = sample;
    }
    assert(std::abs(previous - 0.6f) < 0.0001f);

    f = std::make_unique<CoreFixture>();
    c = {}; c.algorithm = Engine::PlaybackAlgorithm::sample;
    c.sampleMode = Engine::SampleMode::loop;
    f->render(c, 4096u);
    c.algorithm = Engine::PlaybackAlgorithm::grains;
    previous = f->render(c, 200u);
    c.algorithm = Engine::PlaybackAlgorithm::lanes;
    assert(std::abs(f->render(c) - previous) < 0.006f);
    // Structural edits after the silent midpoint must not restart the fade-up.
    previous = f->render(c, 600u);
    c.algorithm = Engine::PlaybackAlgorithm::sample;
    assert(std::abs(f->render(c) - previous) < 0.006f);
    assert(f->render(c, 8192u) > 0.59f);

    f = std::make_unique<CoreFixture>();
    for (std::size_t channel = 0u; channel < 2u; ++channel)
        for (std::size_t frame = 0u; frame < CoreFixture::size; ++frame)
            f->storage[channel][frame] = -0.6f + 1.2f * frame / CoreFixture::size;
    c = {}; c.algorithm = Engine::PlaybackAlgorithm::lanes; c.speed = 0.05f;
    f->render(c, 4096u);
    f->engine.seekNormalized(0.25f); f->render(c, 1000u);
    c.lanes = Engine::LanesMode::reverse;
    previous = f->render(c, 600u);
    c.lanes = Engine::LanesMode::forward;
    assert(std::abs(f->render(c) - previous) < 0.003f);

    f = std::make_unique<CoreFixture>();
    c = {}; c.motionSound = Engine::MotionSound::freeze; c.join = 1.0f;
    previous = f->render(c, 1800u);
    c.motorShape = Engine::MotorShape::plateau;
    for (std::size_t frame = 0u; frame < 4096u; ++frame) {
        if (frame == 100u) c.motorShape = Engine::MotorShape::exponential;
        if (frame == 500u) c.motorShape = Engine::MotorShape::rounded;
        const float sample = f->render(c);
        assert(std::abs(sample - previous) < 0.006f);
        previous = sample;
    }
}

void testShortCutGates()
{
    for (float rate : {44100.0f, 48000.0f, 96000.0f})
        for (float gate : {0.05f, 0.20f, 0.40f, 0.60f, 0.80f, 1.0f}) {
            auto f = std::make_unique<CoreFixture>(rate);
            Engine::Controls c;
            c.algorithm = Engine::PlaybackAlgorithm::cutups;
            c.cutRateHz = 4.0f; c.cutClock = Engine::CutClock::free;
            c.cutJoinMs = 100.0f; c.cutGate = gate;
            float previous = 0.0f, peak = 0.0f;
            for (std::size_t frame = 0u; frame < static_cast<std::size_t>(rate); ++frame) {
                const float sample = f->render(c);
                if (frame > 1000u) assert(std::abs(sample - previous) < 0.006f);
                peak = std::max(peak, sample);
                previous = sample;
            }
            assert(peak > 0.59f);
        }
}

void testLoFiEditContinuity()
{
    for (float rate : {44100.0f, 48000.0f, 96000.0f}) {
        s3g_daisy::ThruLoFi effect; effect.prepare(rate);
        float previous = 0.57f;
        for (std::size_t frame = 0u; frame < 12000u; ++frame) {
            if (frame == 100u) effect.request(1.0f, 16u);
            if (frame == 220u) effect.request(0.0f, 1u);
            if (frame == 650u) effect.request(0.75f, 7u);
            if (frame == 1500u) effect.request(0.0f, 1u);
            const auto out = effect.process({0.57f, -0.57f});
            assert(std::abs(out[0u] - previous) < 0.001f);
            assert(out[1u] == -out[0u]);
            previous = out[0u];
        }
        assert(previous == 0.57f); // exact full-resolution return
        effect.request(1.0f, 1u);
        for (std::size_t frame = 0u; frame < 2000u; ++frame)
            previous = effect.process({0.57f, 0.57f})[0u];
        assert(previous == std::round(0.57f * 8.0f) / 8.0f);
    }
}

void testWavesetsIntoEffects()
{
    // Check the edit boundary itself against a processor receiving exactly the
    // same Wavesets stream and retaining the previous control settings. Native
    // Wavesets/quantizer/reducer waveform edges are not labelled as edit clicks.
    for (int parameter = 0; parameter < 8; ++parameter) {
        auto source = std::make_unique<CoreFixture>();
        for (std::size_t channel = 0u; channel < 2u; ++channel)
            for (std::size_t frame = 0u; frame < CoreFixture::size; ++frame)
                source->storage[channel][frame] = 0.65f * std::sin(
                    6.28318530718f * 37.0f * frame / CoreFixture::size + channel * 0.2f);
        source->bank.analyze(source->storage[0u].data(), source->storage[1u].data(),
            CoreFixture::size, 44100.0f);
        source->engine.setPreparedWavesetBank(0u, &source->bank);
        Engine::Controls playback;
        playback.algorithm = Engine::PlaybackAlgorithm::wavesets;
        playback.wavesetGroup = 4.0f; playback.wavesetRepeats = 2.0f;
        auto changed = std::make_unique<ThruInstance>();
        auto reference = std::make_unique<ThruInstance>();
        assert(changed->prepare(nullptr)); assert(reference->prepare(nullptr));
        auto fx = changed->controls;
        // Fill delay history and put its mixer into an audible steady state.
        fx.effectMix = 0.5f; fx.effectFeedback = 0.5f;
        const auto original = fx;
        float sourcePeak = 0.0f;
        for (std::size_t block = 0u; block < 400u; ++block) {
            for (std::size_t frame = 0u; frame < kBlockFrames; ++frame) {
                source->render(playback);
                for (std::size_t channel = 0u; channel < 2u; ++channel) {
                    const float sample = source->output[channel];
                    sourcePeak = std::max(sourcePeak, std::abs(sample));
                    changed->voiceMix[channel][frame] = reference->voiceMix[channel][frame] = sample;
                }
            }
            if (block == 350u) {
                switch (parameter) {
                    case 0: fx.effectTone = -1.0f; break;
                    case 1: fx.effectDrive = 1.0f; break;
                    case 2: fx.effectBits = 1.0f; break;
                    case 3: fx.effectRate = 16.0f; break;
                    case 4: fx.effectDelayMs = 17.0f; break;
                    case 5: fx.effectFeedback = 0.9f; break;
                    case 6: fx.effectWidth = 0.0f; break;
                    case 7: fx.effectMix = 1.0f; break;
                }
            }
            changed->processEffects(kBlockFrames, fx);
            reference->processEffects(kBlockFrames, original);
            if (block == 350u)
                for (std::size_t channel = 0u; channel < 2u; ++channel)
                    assert(std::abs(changed->voiceMix[channel][0u]
                        - reference->voiceMix[channel][0u]) < 0.02f);
            for (std::size_t channel = 0u; channel < 2u; ++channel)
                for (std::size_t frame = 0u; frame < kBlockFrames; ++frame)
                    assert(std::isfinite(changed->voiceMix[channel][frame]));
        }
        assert(sourcePeak > 0.1f);
    }
}

void testTapeGestureDuration()
{
    auto edited = std::make_unique<ThruInstance>();
    auto reference = std::make_unique<ThruInstance>();
    assert(edited->prepare(nullptr)); assert(reference->prepare(nullptr));
    auto c = edited->controls;
    c.effectTapeMix = 1.0f; c.effectTapeHissDb = -84.0f;
    c.effectTapeMechanics = c.effectTapeAge = c.effectTapeCrinkle = 0.0f;
    c.effectTapeInertia = 0.16f;
    auto original = c;
    std::size_t position = 0u;
    for (std::size_t block = 0u; block < 1700u; ++block) {
        if (block == 512u) edited->stackScanPaused = reference->stackScanPaused = true;
        if (block == 519u) c.effectTapeInertia = 1.0f;
        if (block == 600u) edited->stackScanPaused = reference->stackScanPaused = false;
        for (std::size_t frame = 0u; frame < kBlockFrames; ++frame) {
            const float sample = 0.5f * std::sin(6.28318530718f * 220.0f * position++ / 44100.0f);
            for (std::size_t channel = 0u; channel < 2u; ++channel)
                edited->voiceMix[channel][frame] = reference->voiceMix[channel][frame] = sample;
        }
        edited->processEffects(kBlockFrames, c);
        reference->processEffects(kBlockFrames, original);
        for (std::size_t frame = 0u; frame < kBlockFrames; ++frame)
            assert(edited->voiceMix[0u][frame] == reference->voiceMix[0u][frame]);
    }
    assert(edited->tapeTransportProgress == 0.0f);
    assert(std::abs(edited->tapeTransportSeconds - 4.0f) < 0.001f);
    edited->stackScanPaused = true;
    edited->processEffects(kBlockFrames, c);
    assert(edited->tapeTransportProgress > 0.0f && edited->tapeTransportProgress < 0.001f);
}

void testPreviewIsolation()
{
    for(bool lookahead:{false,true}) {
    auto instance = std::make_unique<ThruInstance>();
    assert(instance->prepare(nullptr));
    if(!lookahead)setParam(instance.get(),"pattern_fade_lookahead","0");
    instance->controls.algorithm = Engine::PlaybackAlgorithm::sample;
    instance->controls.sampleMode = Engine::SampleMode::loop;
    for (std::size_t channel = 0u; channel < 2u; ++channel)
        std::fill_n(instance->engine.writableLane(0u, channel), 4096u, 0.4f);
    assert(instance->engine.adoptLane(0u, 4096u, 44100.0f));
    instance->noteOn(60, 100);
    std::array<std::int16_t, kBlockFrames * 2u> output {};
    for (std::size_t block = 0u; block < 160u; ++block)
        instance->render(output.data(), kBlockFrames);
    const float performance = instance->lastVoiceMixSample[0u];
    for (std::size_t channel = 0u; channel < 2u; ++channel)
        std::fill_n(instance->sampleStage.get() + channel * instance->laneCapacityFrames, 4096u, 0.2f);
    instance->sampleStageFrames = 4096u; instance->previewFrame = 0u;
    instance->previewActive = true;
    instance->previewLevel = instance->previewLevelState = 1.0f;
    instance->previewFadeInRemaining = 0u;
    instance->sampleLoadState.store(static_cast<int>(SampleLoadState::previewing));
    instance->render(output.data(), kBlockFrames);
    const float before = instance->lastVoiceMixSample[0u];
    assert(std::abs(before - performance - 0.2f) < 0.0001f);
    // This synchronous replacement path executes before any file decoding.
    instance->requestLibrarySample(0u, "/tmp/thru-test-missing-preview.wav", false, -1, true);
    // Compare at the same audible instant: lastVoiceMixSample is pre-delay,
    // while voiceMix contains the selected lookahead's pending output.
    std::size_t pending=lookahead?instance->fadeLookahead.frames():0;
    while(pending){const auto count=std::min<std::size_t>(pending,kBlockFrames);
        instance->render(output.data(),static_cast<int>(count));pending-=count;}
    instance->render(output.data(), kBlockFrames);
    assert(std::abs(instance->voiceMix[0u][0u] - before) < 0.0001f);
    instance->render(output.data(), kBlockFrames);
    instance->render(output.data(), kBlockFrames);
    assert(std::abs(instance->lastVoiceMixSample[0u] - performance) < 0.0001f);
    assert(instance->lastPreviewSample[0u] == 0.0f);
    }
    std::puts("Preview isolation: replacement retains the performance bus and preview tail at matching Off/12ms audible times: PASS");
}
#include "test_tape_alignment.inc"
#include "test_background.inc"
#include "test_reverb_routing.inc"
#include "test_cutups_scan.inc"
#include "test_split.inc"
#include "test_mode_state.inc"
#include "test_midi.inc"
#include "test_midi_notes.inc"
#include "test_bore.inc"
#include "test_midi_voice_modes.inc"
#include "test_midi_custom.inc"
#include "test_sample_lane_display.inc"
#include "test_slice_editor.inc"
#include "test_midi_mailbox.inc"
#include "test_bank_legato.inc"
#include "test_split_sends.inc"
#include "test_priority_duck.inc"
#include "test_split_silence.inc"
#include "test_editor_snapshot.inc"
#include "test_performance_tools.inc"
#include "test_shared_dual.inc"
#include "test_quad.inc"
#include "test_capture_gestures.inc"
#include "test_stack_paths.inc"
#include "test_pattern_fades.inc"
#include "test_chain_banks.inc"
#include "test_chain_workflow.inc"
#include "test_storage_projects.inc"
#include "test_spectral_engines.inc"
#include "test_clipboard.inc"
#include "test_imprint.inc"
#include "test_formant.inc"
#include "test_formant_controls.inc"
#include "test_voice_engines.inc"
#include "test_voice_play.inc"
#include "test_stochastic.inc"
#include "test_stochastic_listener.inc"
#include "test_pulsar.inc"
#include "test_pulsar_mod.inc"
#include "test_layers.inc"
#include "test_sequence.inc"
#include "test_sequence_generate.inc"
#include "test_sequence_types.inc"
#include "test_sequence_directions.inc"
#include "test_sequence_safety.inc"
#include "test_euclidean_shift.inc"
#include "test_sequence_paths.inc"
#include "test_sequence_route_repairs.inc"
#include "test_pulsar_recall.inc"
#include "test_drive.inc"
#include "test_fade_lookahead.inc"
#include "test_spline.inc"
#include "test_control_lfo.inc"
#include "test_playback_readouts.inc"
#include "test_table.inc"
#include "test_sequence_sound_locks.inc"
#include "test_scanned.inc"
#include "test_noise.inc"
#include "test_reson.inc"
#include "test_partials.inc"
#include "test_lowform.inc"
#include "test_synth_hybrid.inc"
#include "test_sequence_synth_mix.inc"
#include "test_reson_release.inc"
#include "test_reson_density.inc"
#include "test_page_actions.inc"
#include "test_naming.inc"
#include "test_source_motion.inc"
} // namespace

int main(int argc,char** argv)
{
    if(argc==2&&std::strcmp(argv[1],"--from-chain-migration")==0)goto from_chain_migration;
    if(argc==2&&std::strcmp(argv[1],"--from-editor")==0)goto from_editor;
    if(argc==2&&std::strcmp(argv[1],"--sample-builders")==0){testSynthBuildersNative();testSliceMarkersAndMaps();testSliceEditorPersistence();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--source-motion")==0){testSourceMotion();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--cutups-levels")==0){testCutupsLaneLevels();testCutupsScanClock();testCutupsHoldAndEdits();testCutupsModuleDisplay();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--naming")==0){testNaming();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--page-actions")==0){testPageActions();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--density-eight")==0){testResonDensityEightVoices();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--bore")==0){testBore();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--wind-input")==0){testWindInput();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--reson-density")==0){testResonDensity();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--reson-release")==0){testResonReleaseTails();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--synth-mix")==0){testSequenceSynthMix();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--lowform")==0){testLowform();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--hybrid")==0){testSynthHybridTransfer();testSynthFieldsWorkflow();testSynthManualSession();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--partials")==0){testPartials();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--reson")==0){testReson();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--noise")==0){testNoise();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--fm")==0){testFm();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--scanned")==0){testScanned();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--table-polyphony")==0){testTableSplinePolyphony();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--sequence-sound-locks")==0){testSequenceSoundLocks();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--after-shared")==0)goto after_shared;
    if(argc==2&&std::strcmp(argv[1],"--table-ui-compat")==0){testTable();testSharedDualLiveZoom();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--slice-edits")==0){testSliceSampleEditAlignment();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--table")==0){testTable();return 0;}
    testSourceMotion();testNaming();testPageActions();testResonDensity();testResonReleaseTails();testSequenceSynthMix();testLowform();testSynthHybridTransfer();testPartials();testReson();testNoise();testFm();testScanned();testTable();testSequenceSoundLocks();
    if(argc==2&&std::strcmp(argv[1],"--lfo")==0){testControlLfos();testPlaybackReadouts();testExpandedLfoDestinations();return 0;}
    testControlLfos();testPlaybackReadouts();testExpandedLfoDestinations();
    if(argc==2&&std::strcmp(argv[1],"--synth")==0){testSpline();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--project-worker")==0){testProjectBackgroundWorkflow();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--sequence-reset")==0){testSequenceClipReset();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--directions")==0){testSequenceDirections();testSequenceRecipeRecording();testAllRecipeGestures();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--authored-edits")==0){testSequencePersistentEdits();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--clear-recording")==0){testClearRecordedPerformance();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--typed-pads")==0){testTypedSequencePhysicalPads();testTypedPadsOverRecordedRecipes();testClearRecordedPerformance();testSequencePersistentEdits();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--route-repairs")==0){testSequenceRouteRepairs();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--paths")==0){testSequencePaths();testSequenceDirections();testSequenceRecipeRecording();testAllRecipeGestures();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--euclid-shift")==0){testEuclideanHitShift();testSequenceAuditRepairs();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--sequence-safety")==0){testSequenceAuditRepairs();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--types")==0){testSavedSequenceTypes();testCommonOutputMixer();testPriorityDuckingRoutingAndBypass();testPriorityDuckingAudio();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--generate")==0){testSequenceGenerate();return 0;}
    testSpline();
    testDriveFilterAndIdleContinuity();
    testFadeLookahead();
    if(argc==2 && std::strcmp(argv[1],"--lookahead")==0)return 0;
    if(argc==2 && std::strcmp(argv[1],"--preview")==0){testPreviewIsolation();return 0;}
    if(argc==2 && std::strcmp(argv[1],"--drive")==0)return 0;
    if(argc==2 && std::strcmp(argv[1],"--mode-cost")==0){testLayersSequenceModeCostIsolation();return 0;}
    if(argc==2 && std::strcmp(argv[1],"--fade-boundary")==0){testLayersSequenceModeCostIsolation();testPatternFadeChunkBoundary();testPatternFadePublication();return 0;}
    if(argc==2 && std::strcmp(argv[1],"--fade-handoff")==0){testLayersSequenceModeCostIsolation();testPatternFadeChunkBoundary();testPatternFadePublication();testPatternSchedulerReserve();testPatternBoundaryLaunchBudget();testPatternEarlyWorkerHandoff();testPatternWorkerFloatAndReport();testPatternCompactSnapshotAndRackSwap();testPatternWorkerSignal();testPatternVoiceBankHandoff();testPatternFadePlaybackAndHeldMidpoint();testManualPatternCrossfader();return 0;}
    if(argc==2 && std::strcmp(argv[1],"--editor-chunks")==0){testEditorChunkSnapshots();return 0;}
    if(argc==2 && std::strcmp(argv[1],"--sequence-budget")==0){testSequenceCallbackWorkBudget();return 0;}
    if(argc==2 && std::strcmp(argv[1],"--sequence-poll")==0){testSequencePollSnapshots();return 0;}
    if(argc==2 && std::strcmp(argv[1],"--sequence")==0){testSequence();return 0;}
    if(argc==2 && std::strcmp(argv[1],"--layers")==0){testLayers();testPatternFadePlaybackAndHeldMidpoint();testManualPatternCrossfader();return 0;}
    testSequence();
    testSequenceGenerate();testSavedSequenceTypes();testCommonOutputMixer();testTypedSequencePhysicalPads();testTypedPadsOverRecordedRecipes();testClearRecordedPerformance();testSequencePersistentEdits();testSequenceDirections();testSequenceRecipeRecording();testAllRecipeGestures();testSequenceAuditRepairs();testEuclideanHitShift();testSequencePaths();testSequenceRouteRepairs();
    testLayers();
    if(argc==2 && std::strcmp(argv[1],"--pulsar")==0) {
        testPulsarLongDuration();testPulsarExtendedSize();testPulsarWindowsAndClock();testPulsarEditsAndParts();testPulsarPersistenceAndMidi();return 0;
    }
    if(argc==2&&std::strcmp(argv[1],"--storage-projects")==0){testProjectPathBounds();testBankExitRecoveryAndDiscard();testDurableStorageCommits();testPortableProjects();testPortableProjects(false);testPortableProjects(true,1);testPortableProjects(true,2);testProjectBackgroundWorkflow();testProjectLoadedAndRecordedSources();return 0;}
    testProjectPathBounds();testBankExitRecoveryAndDiscard();testDurableStorageCommits();testPortableProjects();testPortableProjects(false);testPortableProjects(true,1);testPortableProjects(true,2);testProjectBackgroundWorkflow();testProjectLoadedAndRecordedSources();
    if(argc==2&&std::strcmp(argv[1],"--bank-guard")==0){testBankMinimumTake();testBankSilenceAndDurationGuards();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--custom-midi")==0){testCustomMidiRoutingAndPickup();testCustomMidiLearnAndConflicts();testCustomMidiBanksAndButtons();testCustomMidiStorage();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--slice-editor")==0){testSliceMarkersAndMaps();testSliceEditorVoicesAndUndo();testSliceEditorOverlap();testSliceEditorBackgroundZoom();testSliceEditorPersistence();testSliceSampleEditAlignment();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--release-fixes")==0){testMidiVoiceModesAcrossPadLayouts();testDirectEngineReservedRate();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--lane-display")==0){testSampleLaneIndicators();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--midi-slices")==0){testMidiSlices();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--midi-gates")==0){testSequencerMidiGates();testMidiPlayheadParity();return 0;}
    if(argc==2&&std::strcmp(argv[1],"--midi-notes")==0){testStandardNoteRoutingAndSustain();testStandardNoteExpression();testWindInput();testStandardNoteClock();testStandardNoteRecordingAndRecall();testStandardNoteBankAndEngines();testMidiSlices();testMidiVoiceModesAcrossPadLayouts();testDirectEngineReservedRate();testSampleLaneIndicators();testExclusiveMidiInbox();testSequencerMidiGates();testMidiPlayheadParity();return 0;}
    testCustomMidiRoutingAndPickup();testCustomMidiLearnAndConflicts();testCustomMidiBanksAndButtons();testCustomMidiStorage();
    testSliceMarkersAndMaps();testSliceEditorVoicesAndUndo();testSliceEditorOverlap();testSliceEditorBackgroundZoom();testSliceEditorPersistence();testSliceSampleEditAlignment();
    testBore();testStandardNoteRoutingAndSustain();testStandardNoteExpression();testWindInput();testStandardNoteClock();testStandardNoteRecordingAndRecall();testStandardNoteBankAndEngines();testMidiSlices();testMidiVoiceModesAcrossPadLayouts();testDirectEngineReservedRate();testSampleLaneIndicators();testExclusiveMidiInbox();testSequencerMidiGates();testMidiPlayheadParity();
    if(argc==2 && std::strcmp(argv[1],"--background")==0) {
        testBoundedBackgroundPersistence();
        std::puts("s3g Thru focused background persistence regression: PASS");
        return 0;
    }
    if(argc==2 && std::strcmp(argv[1],"--midi")==0) {
        testNrpnAndMidiViews();
        testMidiScopeRegistryAndScene();
        testE16RemoteControl();
        testSelectableMidiModesAndMonolit();
        testNativeE16AndMonolitMode();
        testNativeE16HeldNoteResponse();
        testNativeE16RingSnapshots();
        std::puts("s3g Thru focused MIDI regressions: PASS");
        return 0;
    }
    if(argc==2 && std::strcmp(argv[1],"--bank")==0) {
        testLegatoKeys();testBankCaptureAndRecall();testBankSaveRecovery();testBankPadControlsAndSources();testBankFourRecordingSources();testBankMinimumTake();testBankSilenceAndDurationGuards();return 0;
    }
    testLegatoKeys();testBankCaptureAndRecall();testBankSaveRecovery();testBankPadControlsAndSources();testBankFourRecordingSources();testBankMinimumTake();testBankSilenceAndDurationGuards();
    testPriorityDuckingControls();
    testPriorityDuckingRoutingAndBypass();
    testPriorityDuckingAudio();
    testPulsarSeededAudio();testPulsarClipAudioRecall();testPulsarRecordedIdentity();testPulsarSequenceIdentity();testPulsarSeedPersistence();testPulsarFadeRecall();
    testPulsarModulationSound();
    testPulsarModulationPersistence();
    testPulsarLongDuration();
    testPulsarExtendedSize();
    testPulsarWindowsAndClock();
    testPulsarEditsAndParts();
    testPulsarPersistenceAndMidi();
    testStochasticControlEdgesAndTransformation();
    testStochasticExtremeFilteringAndHistory();
    testStochasticHoldLatchAndRecording();
    testStochasticFormat26Import();
    testStochasticListenerMath();
    testStochasticListenerRoutingAndRecall();
    testStochasticWalk();
    testStochasticSourceAndPitch();
    testStochasticLiveEditsAndLayouts();
    testStochasticPersistenceAndMidi();
    testRotaryCircularBoundary();
    testRenderCpuAndWaitTelemetry();
    testFormantArticulationAllLayouts();
    testFormantTuneAndTracking();
    testFormantFreezeAcrossNotes();
    testFormantSingleFreezeCurveEdges();
    testFormantRoughSubAndEdits();
    testFormantFormat22AndRecall();
    testFormantPitchMarks();
    testFormantKeyboardAndEnvelope();
    testFormantLiveSafety();
    testFormantPersistenceAndFormat21();
    testSpectralSourceSampleRates();
    testImprintEnvelopeAndCarrier();
    testImprintPitchAndArticulation();
    testImprintStateAndFormat20();
    testChainRecordedClipDuplication();
    testAllEnginesAfterSpectralSwitching();
    testPatternFadeStarvationCanFinish();
    testClipClipboardSnapshotsAndUndo();
    testVoicePlayOrdersAndKeyboard();
    testVoicePlayVariationsAndPan();
    testVoicePlayPressure();
    testVoicePlayRecordingAndPersistence();
    testVoiceEngineMixedRenderingAndFades();
    testVoiceEngineAllocation();
    testVoiceEngineCaptureAndRecall();
    testVoiceEngineMidiAndWorkers();
    testPerformanceLoopGlobalsAndPartPressure();
    testSpectralReleaseAndDecay();
    testSpectralSnapshotWorker();
    testSpectralPatternSources();
    testSpectralFFTAndKeyboard();
    testMorphQuadAndEmptyPartner();
    testNewEngineEditsAndTextureSeed();
    testNewEngineParametersAndBanks();
    testChainEditingUndoAndCopies();
    testChainBrowsingAndQueuedLaunch();
    testPatternReturnSourceContinuity();
from_chain_migration:
    testFormerTransitionTakeMigration();
    testChainStopTransport();
    testSavedChainPlaybackBoundaries();
    testSavedChainBanksAndFadeRecall();
    testChainLaunchAndManualHandoff();
    testLegacyChainMigration();
    testRandomPatternTimingBoundsAndRecall();
    testRandomPatternTimingChosenOnce();
    testThirtySecondPatternFadeClock();
    testManualPatternCrossfader();
    testPatternFadePreparedWavesetBanks();
    testPatternFadeUnderrunBridge();
    testPatternFadeAudioAndReleases();
    testPatternFadeCurvesAndRecall();
    testLayersSequenceModeCostIsolation();testPatternFadeChunkBoundary();testPatternFadePublication();testPatternSchedulerReserve();testPatternBoundaryLaunchBudget();testPatternEarlyWorkerHandoff();testPatternWorkerFloatAndReport();testPatternCompactSnapshotAndRackSwap();testPatternWorkerSignal();testPatternVoiceBankHandoff();testPatternFadePlaybackAndHeldMidpoint();
    testAuthoredPathTakeUndoAfterReload();
    testAuthoredPathsStayWithTheirPart();
    testAuthoredPathMath();
    testAuthoredPathVoicesAndRecording();
    testAuthoredPathPartsAndPersistence();
    testPerformancePunchStrength();
    testLaneGrabAndCueManualControl();
    testSustainedEventsFollowLaneGrab();
    testCapturePersistenceAndRawMidi();
    testCaptureGestureOwnership();
    testCaptureGestureCurvesAndCues();
    testPartCaptureAndQuadRollOwnership();
    testQuadGeometryAndAudio();
    testQuadMixerAndMidi();
    testQuadRollsAndPublication();
    testQuadRecordingAndRecall();
    testSharedDualSourcesAndVoices();
    testSharedDualWindowsAndRecall();
after_shared:
    testSharedDualLiveZoom();
    testSharedDualBankRoundTrip();
    testHardwarePanic();
    testPreviewRoutesAndTransitions();
    testMixReadouts();
    testSaveStatusAndRecovery();
from_editor:
    testEditorSnapshot();testEditorChunkSnapshots();
    testSplitDisplayWindows();
    testSingleDisplayWindow();
    testSplitMuteRecovery();
    testSplitMixerLiveRecovery();
    testSplitPreviewDestination();
    testSplitSendReturns();
    testSplitBankRoundTrip();
    testNrpnAndMidiViews();
    testMidiScopeRegistryAndScene();
    testE16RemoteControl();
    testSelectableMidiModesAndMonolit();
    testNativeE16AndMonolitMode();
    testNativeE16HeldNoteResponse();
    testNativeE16RingSnapshots();
    testModeStatePreservation();
    testSplitInstruments();
    testSplitCuesRollsAndLoad();
    testSplitMixer();
    testSplitRecordingAndState();
    testCutupsLaneLevels();
    testCutupsScanClock();
    testCutupsHoldAndEdits();
    testCutupsModuleDisplay();
    testReverbAndRouting();
    testBoundedBackgroundPersistence();
    testBackgroundAnalysisOwnership();
    testBackgroundArchiveAndQueuedRecording();
    testCallbackWorkTelemetry();
    testAntialiasedDrive();
    testRetargetedReaders();
    testShortCutGates();
    testLoFiEditContinuity();
    testWavesetsIntoEffects();
    testTapeAlignedMixResponse();
    testTapeBypassTiming();
    testTapeLinkedMotionAndEdits();
    testTapeGestureDuration();
    testPreviewIsolation();
    std::puts("s3g Thru DSP transition regressions: PASS");
}
