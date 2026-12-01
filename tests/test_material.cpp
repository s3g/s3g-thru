#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <fstream>
#include "test_clip_format_helpers.h"
#include <thread>

using s3g_thru_material::Cell;
using s3g_thru_material::gridIndex;

static void loadLane(ThruInstance& thru, std::size_t lane, int slices,
                     bool marked = true, double frequencyStep = .006)
{
    constexpr std::size_t sliceFrames = 2048;
    const auto frames = slices * sliceFrames;
    for (std::size_t i = 0; i < frames; ++i) {
        const double phase = double(i) * (.035 + frequencyStep * (i / sliceFrames));
        thru.engine.writableLane(lane, 0)[i] = .25f * std::sin(phase);
        thru.engine.writableLane(lane, 1)[i] = .12f * std::cos(phase);
    }
    assert(thru.engine.adoptLane(lane, frames, 44100));
    auto& markers = thru.fileSliceMaps[lane];
    markers = {};
    if (marked) {
        markers.count = slices;
        for (int i = 0; i <= slices; ++i) markers.points[i] = float(i) / slices;
    }
    ++thru.wavesetSourceRevisions[lane];
    thru.refreshPlaybackVoices();
}

static void waitForMap(ThruInstance& thru, std::size_t lane)
{
    std::array<int16_t, 256> output{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!thru.materialMapCurrent(lane) && std::chrono::steady_clock::now() < deadline) {
        thru.render(output.data(), 128);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    assert(thru.materialMapCurrent(lane));
    assert(!thru.materialMaps[lane].failed);
}

static int padForSlice(const ThruInstance& thru, int lane, float start)
{
    for (int pad = 0; pad < 32; ++pad) {
        const auto& cell = thru.materialMaps[lane].arrangement.grid[gridIndex(pad)];
        if (cell.occupied() && std::abs(cell.start - start) < 1e-6f) return pad;
    }
    return -1;
}

static void engineAndClipTest(ThruInstance& thru)
{
    using A = Engine::PlaybackAlgorithm;
    constexpr int lane = 2;
    // At the minimum FIELD, none of these centered windows contain a full cycle.
    loadLane(thru, lane, 128, true, .0004);
    setParam(&thru, "record_lane", "3");
    waitForMap(thru, lane);
    const auto& map = thru.materialMaps[lane].arrangement;
    assert(map.count == 128);
    auto neighbors = map.neighbors[0];
    std::sort(neighbors.begin(), neighbors.end());
    for (unsigned i = 0; i < neighbors.size(); ++i) assert(neighbors[i] == i);

    setParam(&thru, "algorithm", "4");
    setParam(&thru, "algorithm", "17");
    assert(thru.controls.algorithm == A::sample);
    setParam(&thru, "field", "1");
    setParam(&thru, "sample_mode", "2");
    setParam(&thru, "speed", "1");
    setParam(&thru, "material_spread", "0");
    const auto press = [&](int pad) { thru.padNoteOn(kFirstPadNote + pad, 100); };
    const auto release = [&](int pad) { thru.padNoteOff(kFirstPadNote + pad); };
    constexpr int upperLeft = 24, next = 25;
    std::array<float,256> raw{};
    const auto render = [&](int blocks) {
        double energy = 0;
        for (int i = 0; i < blocks; ++i) {
            thru.render(nullptr,128,raw.data());
            for (auto x : raw) { assert(std::isfinite(x)); energy += std::abs(x); }
        }
        return energy;
    };
    setParam(&thru,"amp_attack","2");
    setParam(&thru,"amp_release","10");
    setParam(&thru,"texture_rate","24");
    setParam(&thru,"texture_scatter","0");
    setParam(&thru,"cut_clock","0");
    setParam(&thru,"cut_rate","32");
    setParam(&thru,"cut_repeats","3");
    setParam(&thru,"glitch_slice","8");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!(thru.wavesetReadyMask.load() & (1u << lane))
           && std::chrono::steady_clock::now() < deadline) {
        render(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    assert(thru.wavesetReadyMask.load() & (1u << lane));
    for (auto alg : {A::sample,A::grains,A::longGrains,A::pulsar,
                     A::texture,A::cutups,A::glitch,A::wavesets}) {
        setParam(&thru,"algorithm",std::to_string(int(alg)).c_str());
        press(upperLeft);
        assert(render(4) > .1);
        auto* voice = thru.heldMaterialLegato();
        assert(voice && voice->assignedAlgorithm == int(alg)
               && voice->material.cursor.slice == map.neighbors[0][0]);
        assert(voice->engine.playbackAlgorithm()==alg);
        const auto age = voice->age;
        press(next);
        assert(thru.heldMaterialLegato() == voice && voice->age == age
               && voice->material.cursor.focus == 1);
        const auto overlaps = voice->engine.wavesetOverlapStartCount();
        if (alg == A::cutups) {
            render(18); // Two more cuts on the original slice before the group wraps.
            assert(voice->material.cursor.selectedFocus == 0);
        }
        if (alg == A::wavesets) {
            setParam(&thru, "field", "0");
            render(24);
            assert(voice->material.cursor.selectedFocus == 0);
            assert(voice->engine.wavesetDisplayState().active);
            assert(!voice->engine.wavesetFallbackActive());
            setParam(&thru, "field", "1");
        }
        for (int count=0; voice->material.cursor.selectedFocus!=1 && count<1000; ++count) render(1);
        assert(voice->material.cursor.slice==map.neighbors[1][0]);
        const auto& playing = map.slices[voice->material.cursor.slice];
        const float position = voice->engine.normalizedPosition();
        if (alg == A::wavesets) {
            assert(voice->engine.wavesetOverlapStartCount() > overlaps);
            assert(position >= playing.start && position <= playing.end);
        }
        release(next);
        assert(voice->material.cursor.focus==0);
        setParam(&thru, "lane_3_gain", "0");
        render(120);
        float mutedPeak = 0;
        for (std::size_t channel = 0; channel < 2; ++channel)
            for (float sample : voice->output[channel])
                mutedPeak = std::max(mutedPeak, std::abs(sample));
        assert(mutedPeak < 1.e-5f);
        setParam(&thru, "lane_3_gain", "1");
        assert(render(32) > .1);
        release(upperLeft);
        render(8);
        assert(!thru.heldMaterialLegato());
    }

    setParam(&thru, "field", "0");
    press(upperLeft);
    render(16);
    assert(thru.heldMaterialLegato());
    assert(thru.heldMaterialLegato()->material.cursor.slice == -1);
    assert(!thru.heldMaterialLegato()->engine.wavesetDisplayState().active);
    setParam(&thru, "field", "1");
    assert(render(8) > .1);
    assert(thru.heldMaterialLegato()->engine.wavesetDisplayState().active);
    release(upperLeft);
    render(8);

    const auto shift = [&](bool held) {
        const std::uint8_t event[]{0xb0,49,std::uint8_t(held?127:0)};
        onMidi(&thru,event,3,MOVE_MIDI_SOURCE_INTERNAL);
    };
    const auto latch = [&](int pad) {
        shift(true);
        press(pad);
        shift(false);
        release(pad);
    };
    constexpr auto gateA = std::uint32_t{1} << upperLeft;
    constexpr auto gateB = std::uint32_t{1} << next;
    const auto pads = [&](int expectedLane, std::uint32_t expectedHeld, std::uint32_t expectedClip) {
        char value[128]{};
        assert(getParamValue(&thru,"material_pad_state",value,sizeof(value))>0);
        int clip=0,lane=0;
        unsigned held=0,playing=0;
        assert(std::sscanf(value,"%d,%d,%u,%u",&clip,&lane,&held,&playing)==4);
        assert(clip==thru.activeClip&&lane==expectedLane&&held==expectedHeld&&playing==expectedClip);
    };
    setParam(&thru, "algorithm", "2");
    latch(upperLeft);
    assert(render(8)>.1 && thru.heldMaterialLegato());
    pads(3,gateA,0);
    latch(next);
    pads(3,gateA|gateB,0);
    assert(thru.heldMaterialLegato()->material.cursor.focus==1);
    latch(next);
    pads(3,gateA,0);
    assert(thru.heldMaterialLegato()->material.cursor.focus==0);
    setParam(&thru,"hold_release_ms","22");
    render(24);
    pads(3,0,0);
    assert(!thru.heldMaterialLegato());
    setParam(&thru,"hold_release_ms","0");
    latch(upperLeft);
    latch(next);
    setParam(&thru,"record_lane","1");
    pads(1,0,0);
    assert(!thru.heldMaterialLegato());
    setParam(&thru,"record_lane","3");
    render(16);

    // A one-shot may be latched to hear its full length. It retires at the end.
    setParam(&thru,"algorithm","4");
    setParam(&thru,"sample_mode","0");
    latch(upperLeft);
    pads(3,gateA,0);
    render(32);
    pads(3,0,0);

    setParam(&thru, "algorithm", "2");
    setParam(&thru, "material_spread", "37");
    latch(upperLeft);
    render(5);
    thru.beginClipRecording();
    assert(thru.clipRecording);
    render(17);
    latch(next);
    const std::uint8_t pressure[]{0xa0, std::uint8_t(kFirstPadNote + next),127};
    onMidi(&thru,pressure,3,MOVE_MIDI_SOURCE_INTERNAL);
    assert(thru.heldMaterialLegato()->material.cursor.pressure==1.f);
    const std::uint8_t zeroPressure[]{0xa0, std::uint8_t(kFirstPadNote + next),0};
    onMidi(&thru,zeroPressure,3,MOVE_MIDI_SOURCE_INTERNAL);
    assert(thru.heldMaterialLegato()->material.cursor.pressure==1.f);
    render(39);
    latch(next);
    render(66);
    latch(upperLeft);
    render(64);
    thru.finishClipRecording();
    const auto* clip = thru.activeClipSlot();
    assert(!thru.clipRecording && clip->clipNoteCount==2);
    assert(clip->clipNotes[0].materialLane==lane && clip->clipNotes[0].materialLegato);
    assert(clip->clipNotes[1].materialLane==lane && clip->clipNotes[1].materialLegato);
    assert(clip->clipNotes[0].startMs==0 && clip->clipNotes[1].startMs>0
           && clip->clipNotes[0].durationMs>clip->clipNotes[1].startMs);
    thru.setClipPlaying(false);
    setParam(&thru,"record_lane","1");
    thru.setClipPlaying(true);
    assert(render(4)>.1);
    const auto recorded = [&]() -> const PlaybackVoice* {
        for (const auto& voice : thru.voices) if(voice.active && voice.held && voice.clipOwned
            && voice.material.lane==lane)return &voice;
        return nullptr;
    };
    const auto* voice=recorded();
    assert(thru.selectedLane==0 && voice && voice->material.cursor.focus==0);
    pads(1,0,0);
    setParam(&thru,"record_lane","3");
    pads(3,0,gateA);
    const auto age=voice->age;
    render(25);
    assert(recorded()==voice && voice->age==age && voice->material.cursor.focus==1
           && voice->material.cursor.pressure>.9f);
    pads(3,0,gateA|gateB);
    render(42);
    assert(recorded()==voice && voice->material.cursor.focus==0);
    pads(3,0,gateA);
    latch(next);
    thru.setClipPlaying(false);
    pads(3,gateB,0);
    latch(next);
    pads(3,0,0);
    render(20);

    // A note that crosses the loop boundary appears there after a repeat.
    auto wrapped=std::make_unique<ClipSlot>();
    wrapped->materialMode=true;
    wrapped->clipDurationMs=1000;
    wrapped->clipNoteCount=1;
    auto& event=wrapped->clipNotes[0];
    event.startMs=950;event.durationMs=100;event.materialLane=2;event.sourcePad=next;
    thru.pulsarClipCycle=0;
    thru.processClipEvents(*wrapped,20,20);
    assert(thru.materialClipPads[2]==0);
    thru.pulsarClipCycle=1;
    thru.processClipEvents(*wrapped,20,20);
    assert(thru.materialClipPads[2]==gateB);
    thru.releaseClipVoices();
    std::cout << "Material: Shift latch, release timer, overlapping recorded pad LEDs, lane changes and clip stop PASS\n";

    std::cout << "Material engines: all eight engines, native boundary handoffs, strict Wavesets windows, pressure, recorded lane and replay PASS\n";
}

static void laneProgramsTest(ThruInstance& thru)
{
    using A = Engine::PlaybackAlgorithm;
    setParam(&thru, "record_lane", "1");
    setParam(&thru, "algorithm", "11");
    setParam(&thru, "texture_rate", "7");
    setParam(&thru, "field", ".25");
    setParam(&thru, "material_spread", "11");
    setParam(&thru, "lane_1_gain", ".25");
    setParam(&thru, "seq_pan_1", "-.6");
    setParam(&thru, "record_lane", "2");
    setParam(&thru, "algorithm", "11");
    setParam(&thru, "texture_rate", "19");
    setParam(&thru, "field", ".8");
    setParam(&thru, "material_spread", "79");
    setParam(&thru, "lane_2_gain", ".75");
    setParam(&thru, "seq_pan_2", ".6");
    setParam(&thru, "record_lane", "4");
    setParam(&thru, "algorithm", "8");
    setParam(&thru, "record_lane", "1");
    assert(thru.controls.algorithm == A::texture && thru.controls.textureRate == 7
           && thru.controls.field == .25f && thru.materialSettings.spread == 11);
    setParam(&thru, "record_lane", "2");
    assert(thru.controls.algorithm == A::texture && thru.controls.textureRate == 19
           && thru.controls.field == .8f && thru.materialSettings.spread == 79);

    // The live panel uses the same lane selector and rejects an edit queued
    // against the previous lane.
    std::snprintf(thru.composerPanelOwner.data(), thru.composerPanelOwner.size(), "material-test");
    thru.composerLease.store(std::numeric_limits<std::uint64_t>::max());
    const std::string clip = std::to_string(thru.activeClip);
    const auto browserEdit = [&](unsigned request, const std::string& command, bool accepted) {
        const std::string wire = "material-test|" + std::to_string(request) + "|" + command;
        setParam(&thru, "composer_edit", wire.c_str());
        assert(thru.composerEditReceipts[request].load() == (request * 2u + accepted));
    };
    browserEdit(1, "v|" + clip + "|0|0", true);
    assert(thru.controls.textureRate == 7 && thru.selectedLane == 0);
    const auto* rate = s3g_thru_pack::parameter("texture_rate");
    assert(rate);
    const std::string address = "p|" + clip + "|0|" + std::to_string(rate->id);
    browserEdit(2, address + "|18|1|-1", false);
    assert(thru.controls.textureRate == 7);
    browserEdit(3, address + "|9|0|-1", true);
    assert(thru.controls.textureRate == 9);
    browserEdit(4, address + "|7|0|-1", true);
    assert(thru.controls.textureRate == 7);
    const auto* pan = s3g_thru_pack::parameter("seq_pan_2");
    assert(pan);
    browserEdit(5, "p|" + clip + "|0|" + std::to_string(pan->id) + "|0.7|0|-1", true);
    assert(thru.materialPrograms[0].pan == -.6f && thru.materialPrograms[1].pan == .7f);
    assert(thru.controls.laneGains[0]==.25f && thru.controls.laneGains[1]==.75f && thru.outputGain==1);
    thru.composerLease.store(0);
    setParam(&thru, "seq_pan_3", "-1");
    setParam(&thru, "lane_3_gain", ".5");

    // A recorded note's engine and defaults belong to the recorded lane,
    // even while another lane and engine are selected for live editing.
    setParam(&thru, "record_lane", "4");
    assert(thru.controls.algorithm == A::wavesets);
    thru.setClipPlaying(true);
    std::array<int16_t, 256> output{};
    for (int i = 0; i < 8; ++i) thru.render(output.data(), 128);
    const PlaybackVoice* recorded = nullptr;
    for (const auto& voice : thru.voices) if (voice.active && voice.held && voice.clipOwned) {
        recorded = &voice;
        break;
    }
    assert(recorded && recorded->material.lane == 2 && recorded->assignedAlgorithm == int(A::grains));
    auto program = thru.effectiveControls(*recorded);
    assert(program.algorithm == A::grains && program.field == 1 && program.laneGains[2] == .5f);
    assert(recorded->panState == -1);
    double left=0, right=0;
    for (int block=0;block<8;++block) {
        thru.render(output.data(),128);
        for (std::size_t frame=0;frame<128;++frame) {
            left+=std::abs(thru.voiceMix[0][frame]);
            right+=std::abs(thru.voiceMix[1][frame]);
        }
    }
    assert(left>.1 && right < left * .001);
    thru.setClipPlaying(false);
    setParam(&thru, "record_lane", "3");
    assert(thru.controls.algorithm == A::grains && thru.materialSettings.spread == 37);

    // Launch a separate clip, edit a lane, then recall each clip's program.
    const int initial=thru.activeClip;
    thru.loadClip(6);
    setParam(&thru, "record_lane", "1");
    setParam(&thru, "algorithm", "6");
    setParam(&thru, "seq_pan_1", ".9");
    setParam(&thru, "lane_1_gain", ".1");
    assert(thru.controls.algorithm == A::glitch);
    thru.loadClip(initial);
    assert(thru.controls.algorithm == A::texture && thru.controls.textureRate == 7);
    assert(thru.controls.laneGains[0]==.25f && thru.materialPrograms[0].pan==-.6f);
    thru.loadClip(6);
    assert(thru.controls.algorithm == A::glitch);
    assert(thru.controls.laneGains[0]==.1f && thru.materialPrograms[0].pan==.9f);
    thru.loadClip(initial);
    setParam(&thru, "record_lane", "3");
    assert(thru.controls.algorithm == A::grains && thru.materialSettings.spread == 37);
    thru.captureActiveClip(false);
    std::cout << "Material programs: independent engines, same-engine controls, level, stereo pan, recorded lane and clip recall PASS\n";
}

int main()
{
    char temp[] = "/tmp/thru-material.XXXXXX";
    assert(mkdtemp(temp));
    auto thru = std::make_unique<ThruInstance>();
    assert(thru->prepare(temp));
    thru->setPatternLookahead(0);
    loadLane(*thru, 0, 8);
    loadLane(*thru, 1, 4, false);
    setParam(thru.get(), "split_mode", "7");
    assert(thru->materialMode && thru->performanceMode() == 7 && !thru->splitEnabled);
    assert(thru->activeClipSlot()->materialMode);
    waitForMap(*thru, 0);
    waitForMap(*thru, 1);
    assert(std::any_of(thru->materialMaps[1].arrangement.grid.begin(), thru->materialMaps[1].arrangement.grid.end(),
                       [](const Cell& c) { return c.occupied(); }));
    const int first = padForSlice(*thru, 0, 0);
    const int last = padForSlice(*thru, 0, .875f);
    assert(first >= 0 && last >= 0 && first / 8 < last / 8);
    for (int step = 0; step < 8; ++step) {
        const int pad = padForSlice(*thru, 0, step / 8.f);
        assert(pad >= 0 && thru->materialMaps[0].arrangement.grid[gridIndex(pad)].end == (step + 1) / 8.f);
    }

    // Sample one-shots retain polyphony and use the selected bounds.
    setParam(thru.get(), "algorithm", "17");
    setParam(thru.get(), "field", "1");
    setParam(thru.get(), "amp_release", "10");
    thru->voiceMode = 2;
    const auto press = [&](int pad) { thru->padNoteOn(kFirstPadNote + pad, 100); };
    const auto release = [&](int pad) { thru->padNoteOff(kFirstPadNote + pad); };
    press(first);
    press(last);
    std::array<int16_t, 256> output{};
    double left = 0, right = 0, difference = 0;
    for (int block = 0; block < 9; ++block) {
        thru->render(output.data(), 128);
        for (std::size_t i = 0; i < output.size(); i += 2) {
            left += std::abs(output[i]);
            right += std::abs(output[i + 1]);
            difference += std::abs(output[i] - output[i + 1]);
        }
    }
    assert(left > 1000 && right > 1000 && difference > 1000);
    int voices = 0;
    for (const auto& voice : thru->voices) if (voice.active && voice.material.lane == 0) {
        ++voices;
        const float pos = voice.engine.normalizedPosition();
        assert(pos >= thru->materialMaps[0].arrangement.slices[voice.material.cursor.slice].start - .001f && pos <= thru->materialMaps[0].arrangement.slices[voice.material.cursor.slice].end + .001f);
    }
    assert(voices == 2);
    char state[4096];
    assert(getParamValue(thru.get(), "ui_poll_material", state, sizeof(state)) > 0);
    assert(std::strstr(state, "material_state"));
    release(first);
    for (int block = 0; block < 21; ++block) thru->render(output.data(), 128);
    assert(std::none_of(thru->voices.begin(), thru->voices.end(),
                        [](const auto& voice) { return voice.active; }));
    release(last);

    ++thru->wavesetSourceRevisions[0];
    press(first);
    assert(std::none_of(thru->voices.begin(), thru->voices.end(),
                        [](const auto& voice) { return voice.active; }));
    waitForMap(*thru, 0);
    setParam(thru.get(), "record_lane", "2");
    const auto laneTwo = thru->materialMaps[1].arrangement.grid;
    for (int pad = 0; pad < 32; ++pad) {
        if (laneTwo[gridIndex(pad)].occupied()) {
            press(pad);
            break;
        }
    }
    assert(std::any_of(thru->voices.begin(), thru->voices.end(),
                       [](const auto& v) { return v.active && v.material.lane == 1; }));
    engineAndClipTest(*thru);
    laneProgramsTest(*thru);
    thru->stopBackgroundWork();
    const auto json = ThruInstance::composerClip(*thru->activeClipSlot(), 0);
    const auto pack = ThruInstance::composerObject({
        {"format","s3g-thrupack"},{"version",1},{"title","Material"},{"tempo",120},
        {"assets",s3g_thru_pack::J::array()},{"clips",s3g_thru_pack::J::Array{json}},
        {"chains",s3g_thru_pack::J::array()}});
    s3g_thru_pack::validate(pack);
    auto imported = std::make_unique<ClipSlot>();
    ThruInstance::composerReadClip(*imported, json, 120);
    assert(imported->materialMode && !imported->splitEnabled);
    assert(imported->materialSettings.spread == 37 && imported->clipNoteCount == 2);
    assert(imported->clipNotes[1].materialLane == 2 && imported->clipNotes[1].materialLegato);
    assert(imported->materialPrograms[0].values[int(LockParameter::algorithm)] == 11);
    assert(imported->materialPrograms[1].values[int(LockParameter::textureRate)] == 19);
    assert(imported->materialPrograms[3].values[int(LockParameter::algorithm)] == 8);
    assert(imported->materialPrograms[1].spread == 79);
    assert(imported->materialPrograms[1].pan == .7f);
    assert(imported->baseValues[int(LockParameter::lane2Gain)] == .75f);
    assert(thru->savePersistentState());
    thru.reset();
    auto restored = std::make_unique<ThruInstance>();
    assert(restored->prepare(temp));
    restored->stopBackgroundWork();
    assert(restored->performanceMode() == 7 && restored->activeClipSlot()->materialMode);
    assert(restored->materialSettings.spread == 37 && restored->activeClipSlot()->clipNoteCount == 2);
    assert(restored->activeClipSlot()->clipNotes[1].materialLane == 2
           && restored->activeClipSlot()->clipNotes[1].materialLegato);
    setParam(restored.get(), "record_lane", "2");
    assert(restored->controls.algorithm == Engine::PlaybackAlgorithm::texture
           && restored->controls.textureRate == 19 && restored->materialSettings.spread == 79);
    assert(restored->materialPrograms[1].pan == .7f && restored->controls.laneGains[1] == .75f);
    setParam(restored.get(), "record_lane", "4");
    assert(restored->controls.algorithm == Engine::PlaybackAlgorithm::wavesets);

    // A genuine v70 clip bank inherits its previous shared program.
    const auto path=std::filesystem::path(temp)/"thru-clips.bin";
    std::vector<unsigned char> bytes;
    {
        std::ifstream file(path, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
    assert(bytes.size()>12 && bytes[8]==72);
    bytes.resize(bytes.size()-4);
    const auto writeLegacy = [](const std::filesystem::path& path, const auto& bytes) {
        std::FILE* file=std::fopen(path.c_str(),"wb");
        assert(file && writeBytes(file, bytes.data(), bytes.size()));
        std::uint32_t checksum=2166136261u;
        for(const auto byte:bytes){checksum^=byte;checksum*=16777619u;}
        assert(writeU32(file,checksum) && std::fclose(file)==0);
    };
    // Remove only the new pan field to exercise the test.26 program layout.
    const auto u32 = [&](std::size_t at) {
        assert(at+4<=bytes.size());
        std::uint32_t value=0;
        for(int i=0;i<4;++i)value|=std::uint32_t(bytes[at+i])<<(8*i);
        return value;
    };
    const auto footer=bytes.size()-4;
    const auto extension=footer-u32(footer);
    auto prior=std::vector<unsigned char>(bytes.begin(),bytes.begin()+extension+4);
    auto position=extension+4;
    const auto append = [&](std::size_t count) {
        assert(position+count<=footer);
        prior.insert(prior.end(),bytes.begin()+position,bytes.begin()+position+count);
        position+=count;
    };
    for(std::size_t lane=0;lane<kClipSlotCount*kLaneCount;++lane){
        const bool program=u32(position)!=0;
        append(4);
        if(!program)continue;
        append(4); // Spread.
        position+=4; // Pan was absent in v71.
        append(4+8*u32(position));
    }
    assert(position==footer);
    const auto previousSize=prior.size()-extension;
    for(int i=0;i<4;++i)prior.push_back(static_cast<unsigned char>(previousSize>>(8*i)));
    prior[8]=71;
    const auto legacy71=std::filesystem::path(temp)/"legacy71.bin";
    writeLegacy(legacy71,prior);
    assert(restored->readClipFileFromPath(legacy71.c_str()));
    restored->activateStoredClip(0,false);
    setParam(restored.get(),"record_lane","2");
    assert(restored->controls.algorithm==Engine::PlaybackAlgorithm::texture);
    assert(restored->controls.textureRate==19 && restored->controls.laneGains[1]==.75f);
    assert(restored->materialPrograms[1].pan==0);

    stripMaterialPrograms(bytes);
    const auto legacy=std::filesystem::path(temp)/"legacy70.bin";
    writeLegacy(legacy,bytes);
    assert(restored->readClipFileFromPath(legacy.c_str()));
    restored->activateStoredClip(0,false);
    for(int lane=1;lane<=4;++lane){
        setParam(restored.get(),"record_lane",std::to_string(lane).c_str());
        assert(restored->controls.algorithm==Engine::PlaybackAlgorithm::grains);
        assert(restored->materialSettings.spread==37);
        assert(restored->materialPrograms[lane-1].pan==0);
    }
    restored.reset();
    std::filesystem::remove_all(temp);
    std::cout << "Material: worker maps, marker bounds, stereo voices and release, source invalidation, lane selection and clip persistence PASS\n";
}
