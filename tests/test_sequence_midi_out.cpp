#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>

namespace {
struct Event { std::uint64_t frame; int status, note, velocity; };
ThruInstance* source;
std::vector<Event> messages;
std::vector<Event> transport;
int collect(const std::uint8_t* p, int n) {
    if (n==4 && p[0]==0xf) {
        assert((p[1]==0xfa || p[1]==0xf8 || p[1]==0xfc) && p[2]==0 && p[3]==0);
        transport.push_back({source->renderClockSamples.load(),p[1],0,0});
        return n;
    }
    assert(n == 4 && p[0] == (p[1] >> 4) && (p[0] == 8 || p[0] == 9));
    messages.push_back({source->renderClockSamples.load(), p[1], p[2], p[3]});
    return n;
}
void render(int frames) {
    std::array<int16_t,256> audio{};
    while (frames > 0) {
        const int count = std::min(128,frames);
        source->render(audio.data(),count);
        for (int i = 0; i < count*2; ++i) assert(audio[i] == 0);
        frames -= count;
    }
}
}
int main() {
    host_api_v1_t host{};
    host.api_version=1; host.sample_rate=44100; host.frames_per_block=128;
    host.midi_send_internal=collect;
    move_plugin_init_v2(&host);
    char folder[]="/tmp/thru-seq-midi.XXXXXX";
    assert(mkdtemp(folder));
    auto t=std::make_unique<ThruInstance>();source=t.get();
    assert(t->prepare(folder));t->stopBackgroundWork();
    t->setPerformanceMode(6);
    t->launchQuantize=LaunchQuantize::off;
    for(int p=0;p<2;++p) {
        t->selectSplitPart(p);
        setParam(t.get(),"seq_algorithm","23");
        assert(t->sequenceParameterValue("seq_midi_channel")==p+1);
        setParam(t.get(),"seq_midi_channel",p?"8":"3");
        setParam(t.get(),"seq_duration_mode","1");
        setParam(t.get(),"seq_time_ms",p?"200":"20");
        auto& step=t->sequenceLive.tracks[p].trigs[0];
        step.enabled=true;step.locks.mask=6;step.locks.values[1]=p?7:-5;step.locks.values[2]=p?101:80;
    }
    t->commitSequenceEdit();t->captureActiveClip(false);
    assert(!t->midiSyncSource && t->sequenceSendClock);
    setParam(t.get(),"tempo_bpm","120");
    t->setClipPlaying(true);render(1024);
    assert(messages.size()==3);
    assert(messages[0].status==0x92 && messages[0].velocity==80 && messages[0].note==t->settingsForPart(0).root-5);
    assert(messages[1].status==0x97 && messages[1].velocity==101 && messages[1].note==t->settingsForPart(1).root+7);
    assert(messages[2].status==0x82 && messages[2].frame-messages[0].frame==882);
    assert(transport.size()==3 && transport[0].status==0xfa && transport[1].status==0xf8 &&
           transport[0].frame==messages[0].frame && transport[2].frame-transport[1].frame==919);
    t->setClipPlaying(false);
    assert(transport.size()==4 && transport.back().status==0xfc);
    assert(messages.size()==4 && messages.back().status==0x87);
    render(128);assert(messages.size()==4);
    // Re-routing, audition, mute, clip launch, and duplicate note ownership.
    t->selectSplitPart(0);t->setClipPlaying(true);render(128);
    setParam(t.get(),"seq_midi_channel","5");assert(messages.back().status==0x82);
    t->setClipPlaying(false);t->sequenceEditStep=0;t->auditionSequenceStep();
    assert(messages.back().status==0x94);t->stopSequenceAudition();assert(messages.back().status==0x84);
    t->sequenceEditStep=-1;
    t->setClipPlaying(true);render(128);setParam(t.get(),"seq_mute","1");render(128);
    assert(messages.back().status==0x84);
    t->resetSequenceClock();assert(messages.back().status==0x87);
    t->setClipPlaying(false);setParam(t.get(),"seq_mute","0");render(128);
    messages.clear();t->startSequenceMidi(0,5,67,80,10,false);t->startSequenceMidi(1,5,67,81,40,false);
    t->releaseSequenceMidi(0);assert(messages.size()==3 && messages[1].status==0x84);
    t->releaseSequenceMidi(1);assert(messages.size()==4 && messages.back().status==0x84);
    t->patternRenderOnly=true;t->startSequenceMidi(0,5,67,80,10,false);
    assert(messages.size()==4);t->patternRenderOnly=false;
    // A real clip launch releases both destinations, while repeating a clip can keep phase.
    t->setClipPlaying(true);render(128);messages.clear();
    const int original=t->activeClip;t->captureActiveClip(false);
    t->activateStoredClip((original+1)%64,false);
    assert(messages.size()==2 && messages[0].status==0x84 && messages[1].status==0x87);
    t->activateStoredClip(original,false);t->setClipPlaying(false);
    // Forty-eight pulses in a second at 120 BPM, regardless of the number
    // of lanes. The stopped interval produces no pulses and no repeated Stop.
    transport.clear();t->setClipPlaying(true);render(44100);
    assert(transport.size()==49 && transport.front().status==0xfa);
    for(int tick=0;tick<48;++tick){
        assert(transport[tick+1].status==0xf8);
        assert(transport[tick+1].frame-transport[1].frame==std::uint64_t(std::ceil(tick*44100.0/48)));
    }
    setParam(t.get(),"seq_clock_out","0");assert(transport.back().status==0xfc);
    render(2048);t->setClipPlaying(false);assert(transport.size()==50);
    transport.clear();setParam(t.get(),"seq_clock_out","1");t->midiSyncSource=1;
    t->setClipPlaying(true);render(1024);t->setClipPlaying(false);assert(transport.empty());
    t->midiSyncSource=0;setParam(t.get(),"seq_clock_out","0");
    t->captureActiveClip(false);
    auto json=ThruInstance::composerSequence(*t->activeClipSlot());
    assert(json.at("tracks").arrayValue()[0].at("midiChannel").number()==5);
    auto imported=std::make_unique<ClipSlot>();
    ThruInstance::composerReadSequence(*imported,json);
    assert(imported->sequence.tracks[0].midiChannel==5 && imported->sequence.tracks[1].midiChannel==8);
    assert(t->writeMetadataFiles());t.reset();
    auto restored=std::make_unique<ThruInstance>();source=restored.get();
    assert(restored->prepare(folder));restored->stopBackgroundWork();
    assert(restored->sequenceLive.tracks[0].midiChannel==5 && restored->sequenceLive.tracks[1].midiChannel==8);
    assert(!restored->sequenceSendClock);
    setParam(restored.get(),"seq_algorithm","4");
    assert(restored->sequenceLive.tracks[0].midiChannel==0);
    // Edit two steps through the public hold/NOTE controls; check accepted bytes,
    // matching note-offs and the display trace across a loop and transport stop.
    setParam(restored.get(),"seq_algorithm","23");
    setParam(restored.get(),"seq_midi_channel","3");
    for(int other=1;other<4;++other){restored->selectSplitPart(other);setParam(restored.get(),"seq_active","0");}
    restored->selectSplitPart(0);
    setParam(restored.get(),"seq_length","2");setParam(restored.get(),"seq_rate","2");
    setParam(restored.get(),"seq_duration_mode","1");setParam(restored.get(),"seq_time_ms","60");
    for(int row=0;row<2;++row){
        setParam(restored.get(),"seq_hold",row?"1":"0");
        if(!restored->sequenceLive.tracks[0].trigs[row].enabled)setParam(restored.get(),"seq_toggle","1");
        setParam(restored.get(),"seq_note",row?"12":"0");
        setParam(restored.get(),"seq_hold","-1");
    }
    messages.clear();restored->setClipPlaying(true);render(44099);restored->setClipPlaying(false);
    const int root=restored->settingsForPart(0).root;
    assert(messages.size()==4);
    for(int row=0;row<2;++row){
        assert(messages[2*row].status==0x92 && messages[2*row].note==root+12*row);
        assert(messages[2*row+1].status==0x82 && messages[2*row+1].note==root+12*row);
    }
    const auto sent=((root+1)<<13)|(1+128+root+12);
    char cursor[256];assert(restored->sequenceCursorState(cursor,sizeof(cursor))>0);
    assert(std::stoi(std::strrchr(cursor,',')+1)==sent);
    setParam(restored.get(),"seq_midi_channel","4");
    assert(restored->sequenceMidiHistory[0].load()==0);
    restored.reset();g_host=nullptr;std::filesystem::remove_all(folder);
    std::puts("Sequence MIDI OUT routing, 24 PPQN, Start/Stop, polyphonic releases, audition and recall: PASS");
}
