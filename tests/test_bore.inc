void testBoreRelease(const char* jet) {
    using s3g_thru_bore::breath;
    auto t=std::make_unique<ThruInstance>();
    assert(t->prepare(nullptr));
    setParam(t.get(),"algorithm","Bore");
    setParam(t.get(),"bore_jet_mix",jet);
    setParam(t.get(),"bore_spectral_mix","0");
    setParam(t.get(),"bore_breath_bend","0");
    setParam(t.get(),"wind_enabled","1");
    setParam(t.get(),"pattern_fade_lookahead","0");
    setParam(t.get(),"voice_mode","0");
    setParam(t.get(),"amp_attack","80");
    setParam(t.get(),"amp_decay","70");
    setParam(t.get(),"amp_sustain","60");
    setParam(t.get(),"amp_release","900");
    const auto audio=[&](int blocks) {
        std::array<float,kBlockFrames*2> out{};
        double energy=0;
        for(int i=0;i<blocks;++i) {
            t->render(nullptr,kBlockFrames,out.data());
            if(i>=blocks/2)for(float sample:out)energy+=sample*sample;
        }
        return std::sqrt(energy/double((blocks-blocks/2)*out.size()));
    };
    midiCc(*t,1,2,0);
    noteMidi(*t,1,60);
    auto* first=externalVoice(*t,0,60);
    assert(first&&audio(65)<.001);
    assert(first->envelopeStage==AmpEnvelopeStage::idle);
    midiCc(*t,1,2,110);
    audio(9);
    assert(first->envelopeStage==AmpEnvelopeStage::attack&&first->envelope>.05f&&first->envelope<.8f);
    const double steady=audio(90);
    assert(steady>.01&&first->envelopeStage==AmpEnvelopeStage::sustain);
    assert(std::abs(first->envelope-.6f)<.005f);

    // A zero CC and Note Off may arrive together, before the next render.
    midiCc(*t,1,2,0);
    noteMidi(*t,1,60,0);
    const double tail=audio(105);
    assert(first->active&&!first->held&&first->envelopeStage==AmpEnvelopeStage::release);
    assert(tail>steady*.35);
    const float heldExcitation=first->boreExcitation;
    midiCc(*t,1,2,72);
    noteMidi(*t,1,67);
    auto* second=externalVoice(*t,0,67);
    assert(second&&second!=first);
    audio(80);
    assert(first->active&&second->held&&first->boreExcitation==heldExcitation);
    midiCc(*t,1,2,0); // Some wind controllers can drop pressure while the note remains held.
    assert(audio(160)>.005);
    assert(!first->active&&second->held&&second->envelopeStage==AmpEnvelopeStage::release);
    audio(200);
    assert(audio(15)<.001);
    assert(second->active&&second->held&&second->envelopeStage==AmpEnvelopeStage::idle);
    midiCc(*t,1,2,95);
    audio(9);
    assert(second->envelopeStage==AmpEnvelopeStage::attack&&second->boreTarget[breath]>.7f);
    assert(audio(80)>.01);
    setParam(t.get(),"amp_release","25");
    noteMidi(*t,1,67,0);
    assert(audio(40)<.001&&!second->active);
    std::puts("BORE envelope: breath-gated attack, sustain, zero-pressure/Note Off tails, independent polyphony and short release PASS");
}

void testBoreJetOscillation() {
    using namespace s3g_thru_bore;
    const float gains[4]{1,1,1,1};
    for(float mix:{50.f,100.f})for(float hz:{110.f,440.f,880.f}) {
        Instrument instrument;
        instrument.setPatchRange(0,0);
        Program program;
        program.patches[0].v[jetMix]=mix;
        program.patches[0].v[spectralMix]=0;
        program.patches[0].v[breathBend]=0;
        Gesture pressure=neutral;
        pressure[breath]=.15f;
        const auto tick=[&]{
            const auto output=instrument.tick(program,pressure,0,hz,44100,12,gains,42);
            return .5f*(output[0]+output[1]);
        };
        double quiet=0;
        for(int frame=0;frame<4096;++frame){const float x=tick();quiet+=x*x;}
        pressure[breath]=.75f;
        for(int frame=0;frame<8192;++frame)tick();
        std::array<float,4096> tone{};
        for(float& sample:tone){sample=tick();assert(std::isfinite(sample)&&std::abs(sample)<1.5f);}
        const int period=int(std::lround(44100.f/hz));
        double energy=0,repeat=0;
        for(int frame=period; frame<int(tone.size()); ++frame) {
            energy+=tone[frame]*tone[frame];
            repeat+=tone[frame]*tone[frame-period];
        }
        assert(quiet<.05*energy&&energy>10&&repeat>energy*.9);
        float previous=tone.back();
        for(int frame=0;frame<4096;++frame) {
            program.patches[0].v[jetMix]=frame<1024?0:100;
            const float next=tick();
            assert(std::abs(next-previous)<.5f);
            previous=next;
        }
    }
    std::puts("BORE JET: breath threshold, sustained MIDI pitch and smooth exciter changes PASS");
}

void testBoreSpectrum() {
    using namespace s3g_thru_bore;
    constexpr float rate=44100;
    constexpr float hz=220;
    constexpr float gains[4]{1,1,1,1};
    Program program;
    auto& patch=program.patches[0].v;
    patch[spectralMix]=100;
    patch[freeze]=100;
    patch[blur]=patch[partialDrift]=patch[frozenAir]=patch[memoryMorph]=0;
    patch[pitchTrack]=100;
    Instrument bore;
    bore.setPatchRange(0,0);
    auto gesture=neutral;
    const auto tick=[&]{return bore.tick(program,gesture,0,hz,rate,12,gains,42);};
    // Let the bore speak and capture its harmonic balance at neutral pressure.
    for(int frame=0;frame<22050;++frame)tick();
    const auto checkPitch=[&](float expected) {
        std::array<double,2> inPhase{},quadrature{};
        for(int frame=0;frame<int(rate);++frame) {
            const auto stereo=tick();
            const float sample=(stereo[0]+stereo[1])*.5f;
            for(unsigned i=0;i<inPhase.size();++i) {
                const float frequency=expected*(i==0?1.f:.5f);
                const float phase=6.2831853f*frequency*frame/rate;
                inPhase[i]+=sample*std::cos(phase);
                quadrature[i]+=sample*std::sin(phase);
            }
        }
        const double fundamental=std::hypot(inPhase[0],quadrature[0]);
        const double subharmonic=std::hypot(inPhase[1],quadrature[1]);
        assert(fundamental>400&&fundamental>40*subharmonic);
    };
    checkPitch(hz);
    gesture[breath]=1;
    for(int frame=0;frame<22050;++frame)tick();
    checkPitch(2*hz);
    patch[breathBend]=-12;
    for(int frame=0;frame<22050;++frame)tick();
    checkPitch(hz/2);
    patch[breathBend]=0;
    gesture=neutral;
    const auto stereoEnergy=[&] {
        for(int frame=0;frame<8192;++frame)tick();
        double energy=0;
        for(int frame=0;frame<8192;++frame) {
            const auto stereo=tick();
            energy+=(stereo[0]-stereo[1])*(stereo[0]-stereo[1]);
        }
        return energy;
    };
    const double center=stereoEnergy();
    gesture[roll]=1;
    const double rolled=stereoEnergy();
    assert(rolled>center*2);
    gesture[yaw]=1;
    gesture[tilt]=1;
    assert(std::abs(stereoEnergy()-rolled)>rolled*.1);

    // The frozen layer keeps the captured spectrum after the test source stops.
    Spectrum spectrum;
    gesture=neutral;
    double heldEnergy=0;
    for(int i=0;i<44100;++i) {
        if(i%Spectrum::controlPeriod==0)
            spectrum.prepare(patch,gesture,rate,hz/rate,.5f,0,42);
        const float input=i<11025?.25f*std::sin(6.2831853f*hz*i/rate):0;
        const auto wet=spectrum.tick(input,hz/rate);
        if(i>=33075)heldEnergy+=wet[0]*wet[0];
    }
    assert(heldEnergy>100);
    std::puts("BORE SPECTRAL: pressure bend in both directions, motion, and persistent captured spectrum PASS");
}

void testBoreMemory() {
    using namespace s3g_thru_bore;
    constexpr float rate=44100;
    constexpr float pi2=6.283185307f;
    constexpr unsigned halfSecond=22080;
    constexpr float first=220,second=330;
    auto patch=Patch{}.v;
    patch[freeze]=100;
    patch[pitchTrack]=patch[partialDrift]=patch[blur]=patch[frozenAir]=0;
    patch[memoryMorph]=patch[yawDepth]=100;
    auto gesture=neutral;
    Spectrum spectrum;
    float phase=0;
    const auto render=[&](float hz,unsigned frames) {
        std::array<double,2> leftInPhase{},leftQuadrature{};
        for(unsigned i=0;i<frames;++i) {
            if(i%Spectrum::controlPeriod==0)
                spectrum.prepare(patch,gesture,rate,hz/rate,.5f,0,42);
            phase+=pi2*hz/rate;
            if(phase>=pi2)phase-=pi2;
            const auto stereo=spectrum.tick(.25f*std::sin(phase),hz/rate);
            assert(std::isfinite(stereo[0])&&std::isfinite(stereo[1]));
            if(i<frames/2)continue;
            for(unsigned j=0;j<leftInPhase.size();++j) {
                const float reference=pi2*(j==0?first:second)*i/rate;
                leftInPhase[j]+=stereo[0]*std::sin(reference);
                leftQuadrature[j]+=stereo[0]*std::cos(reference);
            }
        }
        return std::array<double,2>{std::hypot(leftInPhase[0],leftQuadrature[0]),
                                    std::hypot(leftInPhase[1],leftQuadrature[1])};
    };
    render(first,halfSecond);
    const auto pinned=render(second,halfSecond);
    assert(pinned[0]>500&&pinned[0]>20*pinned[1]);
    gesture[yaw]=1;
    const auto morphed=render(second,halfSecond);
    assert(morphed[1]>500&&morphed[1]>20*morphed[0]);
    gesture[yaw]=.5f;
    const auto returned=render(second,halfSecond);
    assert(returned[0]>500&&returned[0]>20*returned[1]);

    // Drift changes the upper partials while keeping the captured
    // fundamental in tune. Frozen air persists when the incoming noise stops.
    Spectrum still,drifting,airy;
    patch[memoryMorph]=0;
    auto driftPatch=patch;
    driftPatch[partialDrift]=100;
    auto airPatch=patch;
    airPatch[frozenAir]=100;
    gesture[roll]=.95f;
    std::uint32_t noise=11553;
    double driftDifference=0,airDifference=0;
    std::array<double,2> stillFundamental{},driftingFundamental{};
    for(unsigned i=0;i<44100;++i) {
        const float pitch=first/rate;
        if(i%Spectrum::controlPeriod==0) {
            still.prepare(patch,gesture,rate,pitch,.5f,0,99);
            drifting.prepare(driftPatch,gesture,rate,pitch,.5f,0,99);
            airy.prepare(airPatch,gesture,rate,pitch,.5f,0,99);
        }
        noise^=noise<<13;noise^=noise>>17;noise^=noise<<5;
        const float turbulence=float(noise>>8)*(1.f/8388608.f)-1.f;
        const float phase=pi2*pitch*i;
        const float source=.17f*std::sin(phase)+.15f*std::sin(phase*3);
        const float airLevel=i<11025?.25f:0.f;
        const float a=still.tick(source,pitch,turbulence,airLevel)[0];
        const float b=drifting.tick(source,pitch,turbulence,airLevel)[0];
        const float c=airy.tick(source,pitch,turbulence,airLevel)[0];
        if(i<22050)continue;
        assert(std::isfinite(a)&&std::isfinite(b)&&std::isfinite(c));
        driftDifference+=(a-b)*(a-b);
        airDifference+=(a-c)*(a-c);
        stillFundamental[0]+=a*std::sin(phase);
        stillFundamental[1]+=a*std::cos(phase);
        driftingFundamental[0]+=b*std::sin(phase);
        driftingFundamental[1]+=b*std::cos(phase);
    }
    const double stillLevel=std::hypot(stillFundamental[0],stillFundamental[1]);
    const double driftLevel=std::hypot(driftingFundamental[0],driftingFundamental[1]);
    assert(std::abs(driftLevel-stillLevel)<.05*stillLevel);
    assert(driftDifference>20&&airDifference>2);
    std::puts("BORE MEMORY: pinned capture, reversible yaw morph, independent partial drift and frozen air PASS");
}

void testBoreOctave() {
    using namespace s3g_thru_bore;
    constexpr float rate=44100;
    constexpr float pi2=6.283185307f;
    constexpr float gains[4]{1,1,1,1};
    for(float mix:{0.f,100.f}) {
        Instrument instrument;
        instrument.setPatchRange(0,0);
        Program program;
        auto& patch=program.patches[0].v;
        patch[spectralMix]=mix;
        patch[jetMix]=100;
        patch[pitchTrack]=patch[blur]=patch[breathBend]=patch[partialDrift]=patch[frozenAir]=0;
        patch[freeze]=100;
        patch[octave]=-1;
        float pitch=220;
        auto gesture=neutral;
        gesture[breath]=.77f;
        const auto tick=[&]{
            const auto out=instrument.tick(program,gesture,0,pitch,rate,12,gains,42);
            assert(std::isfinite(out[0])&&std::isfinite(out[1]));
            return (out[0]+out[1])*.5f;
        };
        for(int i=0;i<11025;++i)tick();
        for(int oct:{1,-1,2,-2,0}) {
            assert(set(program.patches[0],octave,float(oct)));
            // The live bore follows the new note. The frozen layer keeps
            // its original 220 Hz reference as OCT moves up and down.
            pitch=330;
            const float expected=std::ldexp(mix==0?pitch:220.f,oct);
            float previous=tick();
            for(int i=0;i<11025;++i) {
                const float sample=tick();
                assert(std::abs(previous-sample)<.6f);
                previous=sample;
            }
            std::array<float,4096> samples{};
            double energy=0;
            for(float& x:samples){x=tick();energy+=x*x;}
            double peak=0;
            for(int offset=-4;offset<=4;++offset) {
                const float frequency=expected*(1+.005f*offset);
                double a=0,b=0;
                for(unsigned i=0;i<samples.size();++i) {
                    const float phase=pi2*frequency*i/rate;
                    a+=samples[i]*std::sin(phase);
                    b+=samples[i]*std::cos(phase);
                }
                peak=std::max(peak,std::hypot(a,b));
            }
            assert(energy>1&&peak>.25*std::sqrt(energy*samples.size()));
        }
    }
    std::puts("BORE OCT: live bore and pinned spectrum transpose independently of note changes, with smooth held-note edits PASS");
}

void testBore() {
    using namespace s3g_thru_bore;
    auto t=std::make_unique<ThruInstance>();
    assert(t->prepare(nullptr));
    auto setParamValue=[&](const char* key,const char* value){setParam(t.get(),key,value);};
    auto near=[](float a,float b){assert(std::abs(a-b)<.002f);};
    // Yaw remains audible in a one-patch part with identical excitation and pitch.
    {
        Instrument centered,turned;
        centered.setPatchRange(1,1);turned.setPatchRange(1,1);
        const Program program;
        Gesture turn=neutral;
        turn[yaw]=1.f;
        const float gains[4]{1.f,1.f,1.f,1.f};
        double difference=0;
        for(int i=0;i<8192;++i) {
            const auto a=centered.tick(program,neutral,1.f,220.f,44100.f,12.f,gains,42);
            const auto b=turned.tick(program,turn,1.f,220.f,44100.f,12.f,gains,42);
            difference+=std::abs(a[0]-b[0]);
        }
        assert(difference>1.);
        near(centered.position,1.f);near(turned.position,1.f);
    }
    auto meters=[&]() {
        char packet[1024]{};
        assert(t->formatTableScopes(packet,sizeof(packet))>0);
        auto scope=s3g_thru_json::parse(packet);
        return scope.at("bore").arrayValue();
    };
    auto audio=[&](int blocks) {
        std::array<std::int16_t,kBlockFrames*2> out{};
        double energy=0;
        for(int i=0;i<blocks;++i){
            t->render(out.data(),kBlockFrames);
            if(i>=blocks/2)for(auto sample:out)energy+=float(sample)/32768*(float(sample)/32768);
        }
        return std::sqrt(energy/double((blocks-blocks/2)*out.size()));
    };
    assert(t->engine.loadedLaneMask()==0);
    setParamValue("pattern_fade_lookahead","0");setParamValue("algorithm","Bore");
    assert(t->controls.algorithm==Engine::PlaybackAlgorithm::bore);
    setParamValue("lane_path","6");setParamValue("manual_lane","2.5");
    setParamValue("wind_enabled","1");setParamValue("wind_amp","0");
    setParamValue("voice_mode","2");
    setParamValue("bore_reed","57");
    setParamValue("bore_jet_mix","75");
    near(t->controls.bore.patches[0].v[reed],57);
    assert(t->boreMidiCc(0xb0,16,MOVE_MIDI_SOURCE_EXTERNAL));
    assert(!t->boreMidiCc(0xb1,16,MOVE_MIDI_SOURCE_EXTERNAL));
    assert(!t->boreMidiCc(0xb0,16,MOVE_MIDI_SOURCE_INTERNAL));
    midiCc(*t,1,2,0);midiCc(*t,1,16,50);
    const auto idle=meters();
    assert(idle.size()==6&&idle[0].number()==t->activeClip&&idle[1].number()==0);
    near(idle[2].number(),0.f);near(idle[3].number(),50.f/127);near(idle[4].number(),.5f);
    noteMidi(*t,1,60);
    auto* voice=externalVoice(*t,0,60);assert(voice);
    assert(audio(82)<.001);
    t->beginClipRecording();assert(t->activeClipSlot()->clipNoteCount==1);
    midiCc(*t,1,2,103);midiCc(*t,1,16,50);midiCc(*t,1,17,81);
    const double sounding=audio(130);assert(sounding>.012);
    near(voice->boreValue[breath],103.f/127);
    near(voice->boreValue[roll],50.f/127);
    near(voice->boreValue[tilt],81.f/127);
    assert(t->windOutputGain(*voice)==1);
    const float envelope=voice->envelope;noteMidi(*t,1,67);
    assert(externalVoice(*t,0,67)==voice&&voice->envelope==envelope);
    noteMidi(*t,1,67,0);assert(voice->held&&voice->note==60);
    const float selectedPatch=voice->engine.normalizedLanePosition();
    near(selectedPatch,.5f);
    midiCc(*t,1,18,127);audio(80);
    near(voice->boreValue[yaw],1);
    near(voice->engine.normalizedLanePosition(),selectedPatch);
    const auto held=meters();
    near(held[2].number(),103.f/127);near(held[3].number(),50.f/127);
    near(held[4].number(),81.f/127);near(held[5].number(),1.f);
    midiCc(*t,1,19,127);
    const double closed=audio(100);assert(closed<sounding*.8);
    midiCc(*t,1,19,0);setParamValue("bore_air","29");
    setParamValue("bore_breath_bend","-17");
    setParamValue("bore_pitch_track","12");
    setParamValue("bore_octave","-1");audio(40);
    noteMidi(*t,1,60,0);audio(30);
    t->finishClipRecording();t->setClipPlaying(false);t->allNotesOff();
    const auto& clip=*t->activeClipSlot();
    assert(clip.clipPointCounts[midiExpressionLane(0,kBoreExpressionStart+roll)]>0);
    assert(clip.clipPointCounts[midiExpressionLane(0,kBoreExpressionStart+closure)]>=2);
    assert(clip.clipPointCounts[kClipBoreOffset+air]>=2);
    const auto encoded=ThruInstance::composerClip(clip,0);
    auto copy=std::make_unique<ClipSlot>();ThruInstance::composerDefaultClip(*copy);
    ThruInstance::composerReadClip(*copy,encoded,120);
    near(copy->borePrograms[0].patches[0].v[reed],57);
    near(copy->borePrograms[0].patches[0].v[jetMix],75);
    near(copy->borePrograms[0].patches[0].v[breathBend],-17);
    near(copy->borePrograms[0].patches[0].v[pitchTrack],12);
    assert(copy->clipPointCounts[kClipBoreOffset+pitchTrack]>=2);
    near(copy->borePrograms[0].patches[0].v[octave],-1);
    assert(copy->clipPointCounts[kClipBoreOffset+octave]>=2);
    assert(copy->clipPointCounts[kClipBoreOffset+breathBend]>=2);
    near(copy->borePrograms[0].patches[1].v[reed],70);
    near(copy->borePrograms[0].patches[2].v[reed],32);
    near(copy->borePrograms[0].patches[3].v[reed],82);
    assert(copy->clipPointCounts[midiExpressionLane(0,kBoreExpressionStart+yaw)]>=2);

    // Existing portable, native and JSON patch formats keep their dry tone.
    for(int count:{legacyFields,jetFields,spectralFields,memoryFields}) {
        auto legacyPack=encoded;
        for(auto& part:legacyPack["parts"].arrayValue()) {
            for(int field=count;field<fields;++field)part["parameters"].objectValue().erase(keys[field]);
            for(auto& patch:part["borePatches"].arrayValue())patch.arrayValue().resize(count);
        }
        auto& curves=legacyPack["automation"].arrayValue();
        curves.erase(std::remove_if(curves.begin(),curves.end(),[count](const auto& curve){
            const auto& target=curve.at("target");
            return target.at("type").string()=="bore-parameter"&&target.at("index").number()>=count;
        }),curves.end());
        auto legacyClip=std::make_unique<ClipSlot>();ThruInstance::composerDefaultClip(*legacyClip);
        ThruInstance::composerReadClip(*legacyClip,legacyPack,120);

        auto* legacyFile=std::tmpfile();assert(legacyFile&&writeU32(legacyFile,0x31455242u));
        std::string legacyJson="{\"bore_programs\":[";
        for(std::size_t i=0;i<kClipSlotCount;++i)
            for(const auto& program:clip.borePrograms)
                for(const auto& patch:program.patches)
                    for(int field=0;field<count;++field) {
                        assert(writeF32(legacyFile,patch.v[field]));
                        if(i==0){if(legacyJson.back()!='[')legacyJson+=',';legacyJson+=std::to_string(patch.v[field]);}
                    }
        std::rewind(legacyFile);
        auto legacyBank=std::make_unique<std::array<ClipSlot,kClipSlotCount>>();
        const auto version=count==memoryFields?78u:count==spectralFields?77u:count==jetFields?76u:75u;
        assert(ThruInstance::readBorePrograms(legacyFile,*legacyBank,version)&&std::fgetc(legacyFile)==EOF);
        assert(std::fclose(legacyFile)==0);
        legacyJson+="]}";
        auto legacyState=std::make_unique<ThruInstance>();
        assert(legacyState->restoreBoreJson(legacyJson.c_str()));
        for(const auto* patch:{&legacyClip->borePrograms[0].patches[0],
                               &(*legacyBank)[0].borePrograms[0].patches[0],
                               &legacyState->controls.bore.patches[0]}) {
            near(patch->v[reed],57);
            near(patch->v[jetMix],count>=jetFields?75:0);
            near(patch->v[spectralMix],count>=spectralFields?92:0);
            near(patch->v[breathBend],count>=spectralFields?-17:0);
            near(patch->v[pitchTrack],count==memoryFields?12:100);
            near(patch->v[partialDrift],count==memoryFields?55:0);
            near(patch->v[frozenAir],count==memoryFields?40:0);
            near(patch->v[memoryMorph],count==memoryFields?85:0);
            near(patch->v[octave],0);
        }

        auto& legacyTouch=(*legacyBank)[0];
        legacyTouch.clipDurationMs=50;
        legacyTouch.touchCount=1;
        legacyTouch.touchSpans[0]={std::uint16_t(kClipBoreOffset+15*count+tube),0,0,50};
        auto* touchFile=std::tmpfile();assert(touchFile);
        assert(ThruInstance::writeTouchExtension(touchFile,*legacyBank));
        std::rewind(touchFile);
        assert(ThruInstance::readTouchExtension(touchFile,*legacyBank,version));
        assert(legacyTouch.touchSpans[0].lane==kClipBoreOffset+15*fields+tube);
        assert(std::fclose(touchFile)==0);
    }

    char folder[]="/tmp/thru-bore-test-XXXXXX";assert(mkdtemp(folder));
    auto saved=std::make_unique<ThruInstance>();assert(saved->prepare(folder));saved->stopBackgroundWork();
    *saved->activeClipSlot()=*copy;
    saved->activeClipOccupied=saved->activeClipSlot()->occupied=true;
    saved->restoreBorePrograms(*copy);
    assert(saved->writeMetadataFiles());saved.reset();
    saved=std::make_unique<ThruInstance>();assert(saved->prepare(folder));saved->stopBackgroundWork();
    assert(saved->activeClipSlot()->clipPointCounts[midiExpressionLane(0,kBoreExpressionStart+closure)]>=2);
    near(saved->activeClipSlot()->borePrograms[0].patches[0].v[reed],57);
    near(saved->activeClipSlot()->borePrograms[0].patches[0].v[jetMix],75);
    near(saved->activeClipSlot()->borePrograms[0].patches[0].v[octave],-1);
    // Quad part D writes patch owner 15. It must survive the native
    // archive's distinct Layers and synth automation validation.
    saved->setPerformanceMode(3);
    saved->selectSplitPart(3);
    setParam(saved.get(),"algorithm","Bore");
    saved->beginClipRecording();
    noteMidi(*saved,4,60);
    renderSplit(*saved,21);
    setParam(saved.get(),"bore_tube","73");
    renderSplit(*saved,21);
    noteMidi(*saved,4,60,0);
    saved->finishClipRecording();saved->setClipPlaying(false);
    assert(saved->activeClipSlot()->clipPointCounts[kClipBoreOffset+15*fields+tube]>=2);
    assert(saved->writeMetadataFiles());saved.reset();
    saved=std::make_unique<ThruInstance>();assert(saved->prepare(folder));saved->stopBackgroundWork();
    assert(saved->activeClipSlot()->clipPointCounts[kClipBoreOffset+15*fields+tube]>=2);
    near(saved->activeClipSlot()->borePrograms[4].patches[3].v[tube],73);
    saved.reset();removeBackgroundTestDirectory(folder);

    setParamValue("wind_enabled","0");
    t->triggerClipVoice(clip,0);t->applyClipCurves(clip,clip.clipDurationMs*.6);
    auto recorded=std::find_if(t->voices.begin(),t->voices.end(),[](const auto& v){return v.active&&v.held&&v.clipOwned;});
    assert(recorded!=t->voices.end());
    assert(recorded->boreTarget[roll]<.49f);

    t->setPerformanceMode(6);
    setParamValue("algorithm","Bore");
    setParamValue("wind_enabled","1");
    assert(!t->boreMidiCc(0xb0,16,MOVE_MIDI_SOURCE_EXTERNAL));
    t->startSequenceVoice(0,0,0,.25,true);
    assert(audio(26)>.004);
    std::puts("BORE: source-free audio, four gesture meters, yaw turbulence independent of patch position, legato, bell, clip and project recall, Sequence fallback PASS");
    testBoreRelease("0");
    testBoreRelease("100");
    testBoreJetOscillation();
    testBoreSpectrum();
    testBoreMemory();
    testBoreOctave();
}
