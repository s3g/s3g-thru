    bool isQuad() const {return splitEnabled&&quadMode;}
    int partCount() const {return isQuad()?4:2;}
    int voicesPerPart() const {return isQuad()?2:4;}
    int partForVoiceSlot(std::size_t slot) const {return splitEnabled?static_cast<int>(slot)/voicesPerPart():0;}
    int cuesPerPart() const {return isQuad()?2:4;}
    int firstLaneForPart(int part) const {return isQuad()?part:part*2;}
    bool partOwnsLane(int part,std::size_t lane) const
    {return sharedDual||static_cast<int>(lane)==firstLaneForPart(part)||(!isQuad()&&static_cast<int>(lane)==firstLaneForPart(part)+1);}
    static std::size_t partLevelParameter(int p) {const LockParameter keys[]{LockParameter::splitLevelA,LockParameter::splitLevelB,LockParameter::splitLevelC,LockParameter::splitLevelD};return static_cast<std::size_t>(keys[p]);}
    static std::size_t partDelayParameter(int p) {const LockParameter keys[]{LockParameter::splitDelayA,LockParameter::splitDelayB,LockParameter::splitDelayC,LockParameter::splitDelayD};return static_cast<std::size_t>(keys[p]);}
    static std::size_t partReverbParameter(int p) {const LockParameter keys[]{LockParameter::splitReverbA,LockParameter::splitReverbB,LockParameter::splitReverbC,LockParameter::splitReverbD};return static_cast<std::size_t>(keys[p]);}
    int padForPart(int part,int local) const {return isQuad()?(1-part/2)*16+(part%2)*4+(local/4)*8+local%4:part*4+(local/4)*8+local%4;}
    int cueForPad(int pad) const {const int local=localPad(pad);return splitEnabled?(local<cuesPerPart()?partForInput(pad)*cuesPerPart()+local:-1):(pad<8?pad:-1);}

    int rollOwner(int sourcePad,bool recorded,int noteIndex) const
    {
        if(!splitEnabled)return 0;
        const auto* clip=activeClipSlot();
        if(recorded&&clip&&noteIndex>=0&&noteIndex<clip->clipNoteCount&&clip->clipNotes[noteIndex].part)
            return clip->clipNotes[noteIndex].part-1;
        return partForInput(sourcePad);
    }
    int displayedPad(int sourcePad,int part,bool recorded) const
    {
        if(sourcePad<0||sourcePad>=32)return sourcePad;
        return recorded&&splitEnabled&&partForInput(sourcePad)!=part
            ?padForPart(part,localPad(sourcePad)%(isQuad()?8:16)):sourcePad;
    }

    int displayedNotePad(int sourcePad,int part,bool recorded,int note) const
    {
        if(sourcePad>=0&&sourcePad<32)return displayedPad(sourcePad,part,recorded);
        const auto& own=settingsForPart(part);
        if(own.mode!=0&&!Engine::sourceFree(liveControlsForPart(part).algorithm))return -1;
        for(int pad=0;pad<32;++pad){
            if((splitEnabled&&partForInput(pad)!=part)||((layersLive.active||bankMode)&&pad%8>=4))continue;
            if(padToMidiNote(kFirstPadNote+pad)==note)return pad;
        }
        return -1;
    }

    static bool splitPartParameter(std::size_t index)
    {
        const auto p = static_cast<LockParameter>(index);
        if(index>=static_cast<std::size_t>(LockParameter::splitPriority) && index<kVersion31LockParameterCount)return false;
        if(index>=kVersion19LockParameterCount)return true;
        if (p == LockParameter::outputGain || index >= static_cast<std::size_t>(LockParameter::splitBlend)) return false;
        if (index >= static_cast<std::size_t>(LockParameter::effectTone)
            && index <= static_cast<std::size_t>(LockParameter::effectMix))
            return index <= static_cast<std::size_t>(LockParameter::effectRate);
        if (index >= static_cast<std::size_t>(LockParameter::effectTapeFormat)
            && index <= static_cast<std::size_t>(LockParameter::effectTapeInertia)) return false;
        if (index >= static_cast<std::size_t>(LockParameter::effectReverbAlgorithm)
            && index <= static_cast<std::size_t>(LockParameter::effectOrder)) return false;
        return true;
    }

    static bool splitMixerParameter(std::size_t index)
    {
        return (index >= static_cast<std::size_t>(LockParameter::splitBlend)
                && index < kVersion19LockParameterCount)
            || (index >= static_cast<std::size_t>(LockParameter::splitPriority) && index<kVersion31LockParameterCount);
    }

    PartSettings currentPartSettings() const
    {
        return {rootNote, padOctave, static_cast<int>(padScale), static_cast<int>(padMode),
            pressureMode, holdReleaseMs, stackScanPaused ? 1 : 0, glitchBufferLocked ? 1 : 0,
            splitEnabled ? splitParts[static_cast<std::size_t>(splitFocus)].settings.muted : 0,
            static_cast<int>(laneVariation),voiceEngineSettings,voiceMode,legacyControlLfos};
    }

    void applyPartSettings(const PartSettings& s)
    {
        legacyControlLfos=s.lfos;
        voiceMode=clampValue(s.voiceMode,0,2);
        voiceEngineSettings=s.engines;
        voiceEngineSettings.edit=std::min(voiceEngineSettings.edit,engineSlotCount()-1);
        if(voiceEngineSettings.enabled&&!sequenceMode())controls.algorithm=static_cast<Engine::PlaybackAlgorithm>(voiceEngineSettings.engines[voiceEngineSettings.edit]);
        rootNote = clampValue(s.root,24,96); padOctave = clampValue(s.octave,-3,3);
        padScale = static_cast<PadScale>(clampValue(s.scale,0,24));
        padMode = static_cast<PadMode>(clampValue(s.mode,0,3)); pressureMode = clampValue(s.pressure,0,4);
        holdReleaseMs = clampValue(s.holdMs,0,60000);
        stackScanPaused = s.stackHold != 0; glitchBufferLocked = s.glitchHold != 0;
        laneVariation = static_cast<LaneVariation>(clampValue(s.variation,0,4));
    }

    PartSettings settingsForPart(int part) const
    {
        auto own=currentPartSettings();
        return !splitEnabled || part == splitFocus ? own
            : splitParts[static_cast<std::size_t>(part)].settings;
    }

    const Engine::Controls& liveControlsForPart(int part) const
    {
        return !splitEnabled || part == splitFocus ? controls
            : splitParts[static_cast<std::size_t>(part)].controls;
    }

    void storeFocusedPart()
    {
        if (!splitEnabled) return;
        auto& target = splitParts[static_cast<std::size_t>(splitFocus)];
        target.controls = controls; target.settings = currentPartSettings();
        for(auto& part:splitParts) {
            float ignored=outputGain;
            for(std::size_t p=0;p<kLockParameterCount;++p)if(!splitPartParameter(p))
                applyLockedValue(part.controls,ignored,p,lockedValue(controls,outputGain,p));
        }
    }

    void loadPartEditor(int part)
    {
        normalizeVoiceEngineEditors();
        const auto& source = splitParts[static_cast<std::size_t>(part)];
        controls.sourceMotion=source.controls.sourceMotion;
        controls.stackPath=source.controls.stackPath;
        controls.reson.density=source.controls.reson.density;
        controls.table=source.controls.table;controls.scanned=source.controls.scanned;controls.fm=source.controls.fm;
        for (std::size_t p=0;p<kLockParameterCount;++p)
            if (splitPartParameter(p)) applyLockedValue(controls,outputGain,p,lockedValue(source.controls,outputGain,p));
        applyPartSettings(source.settings);
    }

    // Keep the physical preference when a layout temporarily restricts its
    // available lanes. Actual edits replace the preference; a clamp does not.
    float splitLaneOffset(int part) const {
        return sharedDual?0.f:isQuad()?float(part):float(part*2);
    }
    std::array<float,4> preferredSplitLanes() const {
        auto result=splitLanePreferences;
        if(splitEnabled)for(int part=0;part<partCount();++part) {
            const float lane=liveControlsForPart(part).manualLane;
            if(result[part]<0 || lane!=splitLaneApplied[part])
                result[part]=clampValue(lane+splitLaneOffset(part),0.f,3.f);
        }
        return result;
    }
    void acceptManualLaneEdit() {
        if(!splitEnabled)return;
        splitLaneApplied[splitFocus]=controls.manualLane;
        splitLanePreferences[splitFocus]=clampValue(controls.manualLane+splitLaneOffset(splitFocus),0.f,3.f);
    }
    void resetSplitLaneReferences() {
        for(int part=0;part<4;++part)splitLaneApplied[part]=splitParts[part].controls.manualLane;
    }

    void initializeSplitState()
    {
        splitSingleControls = controls; splitSingleSettings = currentPartSettings();
        for (auto& part : splitParts) { part.controls = controls; part.settings = splitSingleSettings; }
    }

    int partForInput(int sourcePad) const
    {
        return sourcePad >= 0 && sourcePad < 32 ? (isQuad()?(1-sourcePad/16)*2+(sourcePad%8>=4?1:0):(sourcePad%8>=4?1:0)) : midiPart;
    }

    int localPad(int sourcePad) const
    {
        if(layersLive.active && sourcePad>=0 && sourcePad<32)return sourcePad/8*4+sourcePad%4;
        return splitEnabled && sourcePad >= 0 && sourcePad < 32
            ? (isQuad()?sourcePad/8%2:sourcePad/8)*4+sourcePad%4 : sourcePad;
    }

    bool voiceOwnsLane(const PlaybackVoice& voice, std::size_t lane) const
    {
        return !splitEnabled || partOwnsLane(voice.part,lane);
    }

    void selectSplitPart(int part, bool notify = true)
    {
        part = clampValue(part,0,partCount()-1);
        if (!splitEnabled || part == splitFocus) return;
        if(notify) {cancelSequenceGenerate();closeSliceEditor();cancelPerformanceGestures();}
        if(sequenceMode()){sequenceSteps[splitFocus]=sequenceStep;sequenceChildren[splitFocus]=sequenceChild;sequenceStep=sequenceSteps[part];sequenceChild=sequenceChildren[part];}
        storeFocusedPart(); splitFocus = part; loadPartEditor(part);
        if (notify && !audioRecording() && !sharedDual) selectedLane = static_cast<std::size_t>(firstLaneForPart(part));
        if (notify) markPersistentStateDirty();
    }

    int performanceMode() const {return materialMode?s3g_thru_material::mode:sequenceMode()?6:layersLive.active?5:bankMode?4:splitEnabled?(quadMode?3:sharedDual?2:1):0;}

    int copyReturnMode() const {const int mode=performanceMode();return mode>0?mode:lastNonSingleMode;}

    void setSplitMode(bool enabled) {setPerformanceMode(enabled?(quadMode?3:sharedDual?2:1):0);}

    void setPerformanceMode(int mode)
    {
        const bool enabled=(mode>=1&&mode<=4)||mode==6,shared=mode==2||mode==4,quad=mode==3||mode==6;
        if (mode == performanceMode()) return;
        if (materialFolderLoadPending()) { setError("Wait for the Material folder"); return; }
        if(audioRecording()||clipRecording){setError("Stop recording before changing mode");return;}
        if(partCapturePublishing){setError("Wait for capture publication");return;}
        if(liveCaptureJob.load(std::memory_order_acquire)){setError("Wait for Live Memory save");return;}
        if(bankJob.load(std::memory_order_acquire)){setError("Wait for Bank sample job");return;}
        cancelSequenceGenerate();
        const int previousMode=performanceMode();
        if(composerUndoPerformance){undoAvailable=false;}composerUndoPerformance=false;composerHistoryClip=-1;composerHistoryUndone=false;
        if(mode>0)lastNonSingleMode=mode;
        else if(previousMode>0)lastNonSingleMode=previousMode;
        closeSliceEditor();
        clearMaterialSelection();
        if (materialMode) releaseMaterialVoices();
        const bool wasMulti=splitEnabled,wasQuad=quadMode;
        voiceEngineTraversal={};
        stochasticPartMeters={};
        captureActiveClip(false);clipPlaying=false;releaseClipVoices();
        splitMixerOverrides.fill(false);beginPreviewTransitionTail();previewActive=false;
        if(enabled) {
            if(!wasMulti){splitSingleControls=controls;splitSingleSettings=currentPartSettings();}
            if(!splitInitialized) {
                for(auto& part:splitParts) {
                    part.controls=controls;part.settings=splitSingleSettings;
                    part.controls.manualLane=clampValue(part.controls.manualLane,0.0f,shared?3.0f:quad?0.0f:1.0f);
                    part.controls.effectOrder=7;part.controls.effectMix=part.controls.effectReverbMix=1.0f;
                }
                splitInitialized=true;
            }
            if(quad&&!quadInitialized) {
                for(int p=2;p<4;++p){splitParts[p].controls=controls;splitParts[p].settings=currentPartSettings();splitParts[p].settings.muted=0;}
                quadInitialized=true;
            }
            for(int part=0;part<4;++part) {
                auto& lane=splitParts[part].controls.manualLane;
                const float offset=shared?0.f:quad?float(part):float(part*2);
                const float physical=splitLanePreferences[part]>=0?splitLanePreferences[part]
                    :lane+(sharedDual?0.f:wasQuad?float(part):float(part*2));
                lane=clampValue(physical-offset,0.f,shared?3.f:quad?0.f:1.f);
                if(splitLanePreferences[part]<0)
                    splitLanePreferences[part]=clampValue(lane+offset,0.f,3.f);
                splitLaneApplied[part]=lane;
            }
            sharedDual=shared;quadMode=quad;splitEnabled=true;
            if(!wasMulti)splitFocus=0;
            splitFocus=clampValue(splitFocus,0,partCount()-1);
            float ignored=outputGain;
            for(std::size_t p=0;p<kLockParameterCount;++p)if(!splitPartParameter(p))
                applyLockedValue(controls,ignored,p,lockedValue(splitParts[0].controls,outputGain,p));
            loadPartEditor(splitFocus);
            if(!sharedDual&&!partOwnsLane(splitFocus,selectedLane))selectedLane=firstLaneForPart(splitFocus);
            splitBlendState=controls.splitBlend;splitCurveState=static_cast<float>(controls.splitCurve);
        } else if(wasMulti) {
            storeFocusedPart();splitEnabled=false;splitFocus=0;controls=splitSingleControls;applyPartSettings(splitSingleSettings);
        } else {
            // Single and Layers use the same four-lane source instrument.
            // Keep its current controls instead of restoring a stale split cache.
            splitEnabled=false;splitFocus=0;
        }
        if(mode==6&&!sequenceLive.initialized){for(auto& lane:sequenceLive.tracks){lane.timeMode=true;lane.timeMs=1000;}sequenceLive.initialized=true;}
        sequenceLive.active=mode==6;syncOutputMixerMode(mode);sequenceEditStep=-1;sequencePads=0;sequenceUndoLane=sequenceUndoStep=-1;resetSequenceClock();
        if(sequenceMode())ensureSequenceClip();
        bankMode=mode==4;
        materialMode = mode == s3g_thru_material::mode;
        restoreMaterialProgram();
        layersLive.active=mode==5;
        if(layersLive.active){initializeLayers();padMode=PadMode::keys;}
        layersRecorded=layersLive;layersOverrides.reset();clearLayersTouches();if(layersLive.active)layersRack.prime(layersLive);
        for(auto& insert:splitInserts)insert.reset();
        splitRollWrite={};splitRollFrames={};refreshPlaybackVoices();
        for(auto& roll:rolls){roll.active=roll.held=false;roll.envelope=roll.target=0;}
        captureActiveClip(true);markPersistentStateDirty();clearError();
        if(bankMode)requestBankSourcesIfNeeded();
    }

    void copySplitPart(int source)
    {
        if (!splitEnabled) return;
        source = clampValue(source,0,partCount()-1); storeFocusedPart();
        const int target = isQuad()?(source+1)%4:1-source;
        auto& to = splitParts[static_cast<std::size_t>(target)];
        const auto& from = splitParts[static_cast<std::size_t>(source)];
        for (std::size_t p=0;p<kLockParameterCount;++p)
            if (splitPartParameter(p)) applyLockedValue(to.controls,outputGain,p,lockedValue(from.controls,outputGain,p));
        if(!sharedDual)for(int lane=0;lane<(isQuad()?1:2);++lane)to.controls.laneGains[firstLaneForPart(target)+lane]=from.controls.laneGains[firstLaneForPart(source)+lane];
        if(clipRecording)for(std::size_t p=0;p<StackPath::valueCount;++p)
            if(to.controls.stackPath.value(p)!=from.controls.stackPath.value(p)) {
                if(clipLastPointIndices[kClipStackPathOffset+(target+1)*50u+25u+p]<0)
                    captureClipPoint(ClipPointType::stackPath,25u+p,target+1,to.controls.stackPath.value(p),0);
                if(clipReplacing && clipCaptureTimeMs()>0 && clipLastPointIndices[kClipStackPathOffset+(target+1)*50u+p]<0)
                    captureClipPoint(ClipPointType::stackPath,p,target+1,to.controls.stackPath.value(p),0);
                captureClipPoint(ClipPointType::stackPath,p,target+1,from.controls.stackPath.value(p));
            }
        // Travel follows the copied instrument; destination Live routing stays
        // local, so a part copy cannot create a feedback connection.
        std::array<std::size_t,8> sourceCurves{};
        for(int field=0;field<8;++field){
            to.controls.sourceMotion.v[field]=from.controls.sourceMotion.v[field];
            const auto group=target*s3g_thru_source::fields+field;
            sourceMotionOverrides.set(group);sourceCurves[field]=kClipSourceOffset+group;
            captureClipPoint(ClipPointType::sourceParameter,field,target,to.controls.sourceMotion.v[field]);
        }
        if(sequenceMode()&&!clipRecording)replaceSequenceAutomation(sourceCurves,true);
        // TABLE patches follow the destination's physical lane ownership.
        std::array<std::size_t,4*s3g_thru_table::fields> copiedTableCurves;
        copiedTableCurves.fill(kClipCurveLaneCount);
        const int tableCount=sharedDual?4:isQuad()?1:2;
        const int sourceFirst=sharedDual?0:firstLaneForPart(source),targetFirst=sharedDual?0:firstLaneForPart(target);
        for(int lane=0;lane<tableCount;++lane){const int physical=targetFirst+lane;
            to.controls.table.patches[physical]=from.controls.table.patches[sourceFirst+lane];
            for(int field=0;field<s3g_thru_table::fields;++field){const auto group=(target*4+physical)*s3g_thru_table::fields+field;
                tableOverrides.set(group);copiedTableCurves[lane*s3g_thru_table::fields+field]=kClipTableOffset+group;
                captureClipPoint(ClipPointType::tableParameter,field,target*4+physical,to.controls.table.patches[physical].v[field]);}}
        if(sequenceMode()&&!clipRecording)replaceSequenceAutomation(copiedTableCurves,true);
        std::array<std::size_t,4*s3g_thru_scanned::fields> copiedScannedCurves;copiedScannedCurves.fill(kClipCurveLaneCount);
        for(int lane=0;lane<tableCount;++lane){const int physical=targetFirst+lane;
          to.controls.scanned.patches[physical]=from.controls.scanned.patches[sourceFirst+lane];
          for(int field=0;field<s3g_thru_scanned::fields;++field){const auto group=(target*4+physical)*s3g_thru_scanned::fields+field;
            scannedOverrides.set(group);copiedScannedCurves[lane*s3g_thru_scanned::fields+field]=kClipScannedOffset+group;
            captureClipPoint(ClipPointType::scannedParameter,field,target*4+physical,to.controls.scanned.patches[physical].v[field]);}}
        if(sequenceMode()&&!clipRecording)replaceSequenceAutomation(copiedScannedCurves,true);
        std::array<std::size_t,4*s3g_thru_fm::fields> copiedFmCurves;copiedFmCurves.fill(kClipCurveLaneCount);
        for(int lane=0;lane<tableCount;++lane){const int physical=targetFirst+lane;
          to.controls.fm.patches[physical]=from.controls.fm.patches[sourceFirst+lane];
          for(int field=0;field<s3g_thru_fm::fields;++field){const auto group=(target*4+physical)*s3g_thru_fm::fields+field;
            fmOverrides.set(group);copiedFmCurves[lane*s3g_thru_fm::fields+field]=kClipFmOffset+group;
            captureClipPoint(ClipPointType::fmParameter,field,target*4+physical,to.controls.fm.patches[physical].v[field]);}}
        if(sequenceMode()&&!clipRecording)replaceSequenceAutomation(copiedFmCurves,true);
        std::array<std::size_t,4*s3g_thru_noise::fields> copiedNoiseCurves;copiedNoiseCurves.fill(kClipCurveLaneCount);
        for(int lane=0;lane<tableCount;++lane){const int physical=targetFirst+lane;
          to.controls.noise.patches[physical]=from.controls.noise.patches[sourceFirst+lane];
          for(int field=0;field<s3g_thru_noise::fields;++field){const auto group=(target*4+physical)*s3g_thru_noise::fields+field;
            noiseOverrides.set(group);copiedNoiseCurves[lane*s3g_thru_noise::fields+field]=kClipNoiseOffset+group;
            captureClipPoint(ClipPointType::noiseParameter,field,target*4+physical,to.controls.noise.patches[physical].v[field]);}}
        if(sequenceMode()&&!clipRecording)replaceSequenceAutomation(copiedNoiseCurves,true);
        std::array<std::size_t,4*s3g_thru_partials::fields> copiedPartialsCurves;copiedPartialsCurves.fill(kClipCurveLaneCount);
        for(int lane=0;lane<tableCount;++lane){const int physical=targetFirst+lane;
          to.controls.partials.patches[physical]=from.controls.partials.patches[sourceFirst+lane];
          for(int field=0;field<s3g_thru_partials::fields;++field){const auto group=(target*4+physical)*s3g_thru_partials::fields+field;
            partialsOverrides.set(group);copiedPartialsCurves[lane*s3g_thru_partials::fields+field]=kClipPartialsOffset+group;
            captureClipPoint(ClipPointType::partialsParameter,field,target*4+physical,to.controls.partials.patches[physical].v[field]);}}
        if(sequenceMode()&&!clipRecording)replaceSequenceAutomation(copiedPartialsCurves,true);
        std::array<std::size_t,4*s3g_thru_reson::fields> copiedResonCurves;copiedResonCurves.fill(kClipCurveLaneCount);
        for(int lane=0;lane<tableCount;++lane){const int physical=targetFirst+lane;
          to.controls.reson.patches[physical]=from.controls.reson.patches[sourceFirst+lane];
          for(int field=0;field<s3g_thru_reson::fields;++field){const auto group=(target*4+physical)*s3g_thru_reson::fields+field;
            resonOverrides.set(group);copiedResonCurves[lane*s3g_thru_reson::fields+field]=kClipResonOffset+group;
            captureClipPoint(ClipPointType::resonParameter,field,target*4+physical,to.controls.reson.patches[physical].v[field]);}}
        if(sequenceMode()&&!clipRecording)replaceSequenceAutomation(copiedResonCurves,true);
        to.controls.reson.density=from.controls.reson.density;resonDensityOverrides.set(target);
        if(sequenceMode()&&!clipRecording)replaceSequenceAutomation(std::array<std::size_t,1>{kClipResonDensityOffset+std::size_t(target)},true);
        captureClipPoint(ClipPointType::resonDensity,0,target,to.controls.reson.density);
        std::array<std::size_t,4*s3g_thru_lowform::fields> copiedLowformCurves;copiedLowformCurves.fill(kClipCurveLaneCount);
        for(int lane=0;lane<tableCount;++lane){const int physical=targetFirst+lane;
          to.controls.lowform.patches[physical]=from.controls.lowform.patches[sourceFirst+lane];
          for(int field=0;field<s3g_thru_lowform::fields;++field){const auto group=(target*4+physical)*s3g_thru_lowform::fields+field;
            lowformOverrides.set(group);copiedLowformCurves[lane*s3g_thru_lowform::fields+field]=kClipLowformOffset+group;
            captureClipPoint(ClipPointType::lowformParameter,field,target*4+physical,to.controls.lowform.patches[physical].v[field]);}}
        if(sequenceMode()&&!clipRecording)replaceSequenceAutomation(copiedLowformCurves,true);
        std::array<std::size_t,4*s3g_thru_bore::fields> copiedBoreCurves;copiedBoreCurves.fill(kClipCurveLaneCount);
        for(int lane=0;lane<tableCount;++lane){
          const int physical=targetFirst+lane;
          auto& patch=to.controls.bore.patches[physical];
          patch=from.controls.bore.patches[sourceFirst+lane];
          for(int field=0;field<s3g_thru_bore::fields;++field){
            const auto index=(target*4+physical)*s3g_thru_bore::fields+field;
            boreOverrides.set(index);copiedBoreCurves[lane*s3g_thru_bore::fields+field]=kClipBoreOffset+index;
            captureClipPoint(ClipPointType::boreParameter,field,target*4+physical,patch.v[field]);
          }
        }
        if(sequenceMode()&&!clipRecording)replaceSequenceAutomation(copiedBoreCurves,true);
        to.controls.stackPath=from.controls.stackPath;
        // Copy the sound, preserving the destination's intentional mute.
        const int destinationMute = to.settings.muted;
        to.settings = from.settings;
        to.settings.muted = destinationMute;
        voiceEngineTraversal[target]={};
        if (target == splitFocus) loadPartEditor(target);
        if(auto* clip=activeClipSlot())captureTablePrograms(*clip);
        if (clipRecording) {
            for (std::size_t p=0;p<kLockParameterCount;++p) if (splitPartParameter(p))
                captureClipPoint(ClipPointType::partParameter,p,target,lockedValue(to.controls,outputGain,p));
        }
        markPersistentStateDirty();
    }

    void releaseSplitPart(int part)
    {
        clearMidiKeyState(part);
        if (!splitEnabled) { allNotesOff(); return; }
        for (auto& voice : voices) if (voice.active && voice.part == part) {
            if (!voice.clipOwned) captureClipNoteOff(voice.note,voice.sourcePad,part);
            voice.held = false; beginVoiceRelease(voice); clearPadMappingForVoice(voice);
        }
        for (auto& roll : rolls) if (roll.active && roll.part == part) {
            if (!roll.clipOwned) captureClipNoteOff(roll.note,roll.sourcePad,part);
            roll.held = false; roll.target = 0;
        }
        for (std::size_t pad=0;pad<32;++pad) if (partForInput(static_cast<int>(pad)) == part) {
            padMappedNotes[pad] = latchedPadNotes[pad] = -1; latchedPadDeadlines[pad] = 0u;
        }
    }

    void captureSplitClip(ClipSlot& clip)
    {
        clip.lfos=controlLfoPool;
        captureTablePrograms(clip);
        syncOutputMixerMode(performanceMode());
        storeFocusedPart();
        splitLanePreferences=preferredSplitLanes();
        clip.splitLanePreferences=splitLanePreferences;
        captureCurrentStackPaths(clip);
        clip.layers=layersLive;
        clip.sequence=sequenceLive;
        clip.bankMode=bankMode;clip.bankSlots=bankSlots;
        clip.materialMode = materialMode;
        clip.materialSettings = materialSettings;
        if (materialMode) materialPrograms[selectedLane] = captureMaterialProgram();
        clip.materialPrograms = materialPrograms;
        clip.bankMasterRate=bankMasterRate;clip.bankRecordSource=bankRecordSource;
        clip.splitEnabled = splitEnabled; clip.sharedDual=sharedDual;clip.quadMode=quadMode;clip.quadInitialized=quadInitialized; clip.splitInitialized = splitInitialized; clip.splitFocus = splitFocus;
        clip.singleSettings = splitEnabled ? splitSingleSettings : currentPartSettings();
        if (!splitEnabled) splitSingleControls = controls;
        for (std::size_t p=0;p<kLockParameterCount;++p) {
            clip.baseValues[p] = lockedValue(splitEnabled ? splitSingleControls : controls,outputGain,p);
            for (int part=0;part<4;++part) {
                const auto& c = splitParts[static_cast<std::size_t>(part)].controls;
                clip.splitValues[static_cast<std::size_t>(part)][p] = lockedValue(
                    splitEnabled && !splitPartParameter(p) ? controls : c,outputGain,p);
            }
        }
        for (int part=0;part<4;++part) clip.splitSettings[static_cast<std::size_t>(part)] = splitParts[static_cast<std::size_t>(part)].settings;
    }

    void restoreSplitClip(const ClipSlot& clip)
    {
        controlLfoPool=clip.lfos;
        splitLanePreferences=clip.splitLanePreferences;
        layersLive=layersRecorded=clip.layers;layersOverrides.reset();clearLayersTouches();
        if(sequenceLive.mixerMode!=clip.sequence.mixerMode)resetOutputMixerRuntime();
        sequenceLive=sequencePlayback=clip.sequence;
        sequenceTypeSourceStamp.fill(0);sequenceTypeStatus={};
        publishSequenceRates();
        bankMode=clip.bankMode;bankSlots=clip.bankSlots;
        if (materialMode) releaseMaterialVoices();
        materialMode = clip.materialMode;
        materialSettings = clip.materialSettings;
        materialPrograms = clip.materialPrograms;
        materialAutomatedParameters.reset();
        clearMaterialSelection();
        bankMasterRate=clip.bankMasterRate;bankRecordSource=clip.bankRecordSource;
        stackPathLastEdit=-1;
        voiceEngineTraversal={};
        stochasticPartMeters={};
        cancelPerformanceGestures();
        for(auto& values:performanceLive)values[8]=0;
        splitSingleControls = controls;splitSingleControls.stackPath=clip.stackPaths[0];splitSingleSettings = clip.singleSettings;
        splitEnabled = clip.splitEnabled; sharedDual=clip.sharedDual;quadMode=clip.quadMode;quadInitialized=clip.quadInitialized; splitInitialized = clip.splitInitialized; splitFocus = clampValue(clip.splitFocus,0,partCount()-1);
        for (int part=0;part<4;++part) {
            auto& target = splitParts[static_cast<std::size_t>(part)]; target.controls = controls;target.controls.stackPath=clip.stackPaths[part+1];
            float ignoredGain=outputGain;
            for (std::size_t p=0;p<kLockParameterCount;++p)
                applyLockedValue(target.controls,ignoredGain,p,clip.splitValues[static_cast<std::size_t>(part)][p]);
            target.settings = clip.splitSettings[static_cast<std::size_t>(part)];
        }
        if (splitEnabled) {
            // Shared return/mixer values have a canonical copy in part A.
            for (std::size_t p=0;p<kLockParameterCount;++p) if (!splitPartParameter(p))
                applyLockedValue(controls,outputGain,p,clip.splitValues[0][p]);
            loadPartEditor(splitFocus);
        } else {controls.stackPath=clip.stackPaths[0];applyPartSettings(clip.singleSettings);}
        restoreMaterialProgram();
        restoreTablePrograms(clip);
        resetSplitLaneReferences();
        for(int part=0;part<4;++part)splitClipControls[part]=liveControlsForPart(part);
    }

    std::array<float,2> parameterDisplayWindow(const Engine::Controls& c,int part=0) const
    {
        if(c.algorithm==Engine::PlaybackAlgorithm::slices&&c.sampleRegionMode!=Engine::RegionMode::equal)return {0,1};
        if(Engine::sourceFree(c.algorithm))return {0,1};
        const auto first=splitEnabled&&!sharedDual?static_cast<std::size_t>(firstLaneForPart(part)):0u;
        const auto last=splitEnabled&&!sharedDual?first+(isQuad()?1u:2u):kLaneCount;
        std::size_t frames=0u;
        for(auto lane=first;lane<last;++lane)frames=std::max(frames,engine.laneFrames(lane));
        const float minimum=frames?std::min(4.0f,static_cast<float>(frames))/static_cast<float>(frames):0.0f;
        const float width=clampValue(c.field,std::max(.02f,minimum),1.0f);
        const float center=clampValue(c.locus,width*.5f,1-width*.5f);
        return {center-width*.5f,center+width*.5f};
    }

    std::array<float,2> displayWindow(int part=0) const
    {
        auto c=splitEnabled
            ?(clipPlaying?splitClipControls[static_cast<std::size_t>(part)]:liveControlsForPart(part))
            :(clipPlaying?clipControls:controls);
        applyControlLfoWindow(c,part,!sequenceMode());
        auto result=parameterDisplayWindow(c,part);
        if(c.algorithm==Engine::PlaybackAlgorithm::slices&&c.sampleRegionMode!=Engine::RegionMode::equal)return result;
        bool active=false;
        for(const auto& voice:voices) {
            if(!voice.active||(splitEnabled&&voice.part!=part)||(!voice.held&&voice.envelope<=.00001f))continue;
            const float low=voice.engine.normalizedFieldStart(),high=voice.engine.normalizedFieldEnd();
            if(high<=low)continue;
            if(!active){result={low,high};active=true;}
            else {result[0]=std::min(result[0],low);result[1]=std::max(result[1],high);}
            const auto include=[&](float position){if(position>=0){result[0]=std::min(result[0],position);result[1]=std::max(result[1],position);}};
            include(voice.engine.normalizedPosition());
            if(voice.engine.playbackAlgorithm()==Engine::PlaybackAlgorithm::cutups) {
                const auto display=voice.engine.cutupsDisplayState();
                if(display.gain>.00001f)include(display.position);
                if(display.outgoingGain>.00001f)include(display.outgoingPosition);
            } else if(voice.engine.playbackAlgorithm()==Engine::PlaybackAlgorithm::wavesets) {
                const auto display=voice.engine.wavesetDisplayState();
                include(display.sourcePosition);include(display.secondarySourcePosition);
            }
        }
        result[0]=clampValue(result[0],0.0f,1.0f);result[1]=clampValue(result[1],0.0f,1.0f);
        return result;
    }

    std::array<float,2> sharedDisplayWindow() const
    {
        // Shared sources need one edit window. Following the focused controls
        // keeps POS/FLD responsive even when the other program, recorded voices,
        // or releasing readers still use a wider or different source region.
        auto c=liveControlsForPart(splitFocus);applyControlLfoWindow(c,splitFocus,!sequenceMode());
        return parameterDisplayWindow(c,splitFocus);
    }

    int formatSplitState(char* buffer,int capacity) const
    {
        int at=std::snprintf(buffer,capacity,"{\"mode\":%d,\"enabled\":%d,\"shared\":%d,\"quad\":%d,\"bank\":%d,\"focus\":%d,\"blend\":%.5f,\"parts\":[",performanceMode(),splitEnabled?1:0,sharedDual?1:0,quadMode?1:0,bankMode?1:0,splitFocus,splitBlendState);
        for(int p=0;p<partCount();++p) {
            if(at<0||at>=capacity)return -1;
            const auto ui=settingsForPart(p);const auto& c=liveControlsForPart(p);
            auto view=c;applyControlLfoWindow(view,p,!sequenceMode());
            const auto window=isQuad()?parameterDisplayWindow(view,p):displayWindow(p);
            const PlaybackVoice* head=nullptr;
            for(const auto& v:voices)if(v.active&&v.held&&v.part==p&&(!head||v.age>head->age))head=&v;
            const int n=std::snprintf(buffer+at,capacity-at,"%s{\"algorithm\":%d,\"engine_list\":%d,\"root\":%d,\"octave\":%d,\"scale\":%d,\"mode\":%d,\"hold\":%d,\"mute\":%d,\"live\":%d,\"position\":%.5f,\"window\":[%.7f,%.7f]}",p?",":"",static_cast<int>(c.algorithm),ui.engines.enabled?1:0,ui.root,ui.octave,ui.scale,ui.mode,ui.stackHold,ui.muted,sourceMotionEngine(c.algorithm)&&sourceProgram(p).v[8]!=0?1:0,head?head->engine.normalizedPosition():0,window[0],window[1]);
            if(n<0||n>=capacity-at)return -1;
            at+=n;
        }
        if(at<0||at+3>=capacity)return -1;
        return at+std::snprintf(buffer+at,capacity-at,"]}");
    }

    void clearSplitHoldKeys(int part)
    {
        for(std::size_t key=0;key<liveStackHoldPhaseValid.size();++key) {
            const int owner=key<32u?partForInput(static_cast<int>(key)):static_cast<int>((key-32u)/128u);
            if(owner==part)liveStackHoldPhaseValid[key]=false;
        }
    }

    void touchSplitMixerParameter(std::size_t parameter)
    {
        if (splitEnabled && clipPlaying && parameter < kLockParameterCount
            && splitMixerParameter(parameter)) splitMixerOverrides[parameter] = true;
    }

    Engine::Controls effectiveSplitMixer(const Engine::Controls& recorded) const
    {
        Engine::Controls mixer = clipPlaying ? recorded : controls;
        if (clipPlaying) {
            float ignored = outputGain;
            for (std::size_t i=0;i<splitMixerOverrides.size();++i)
                if (splitMixerOverrides[i])
                    applyLockedValue(mixer,ignored,i,lockedValue(controls,outputGain,i));
        }
        return mixer;
    }

    template<std::size_t N>
    void processSplitBuses(std::size_t frames, const std::array<Engine::Controls,N>& live,
                           const Engine::Controls& recorded)
    {
        Engine::Controls mixer = effectiveSplitMixer(recorded);
        applyPerformanceSends(mixer);
        applyControlLfoMixer(mixer);
        applySequenceLaneMixer(mixer);
        for (std::size_t part=0;part<static_cast<std::size_t>(partCount());++part) {
            for (std::size_t frame=0;frame<frames;++frame) {
                const float power = splitEnvelopePower[part][frame];
                const float target = polyphonyCompensation && power>1 ? 1/std::sqrt(power) : 1;
                splitPolyGain[part] += (target-splitPolyGain[part])
                    * (target<splitPolyGain[part] ? polyphonyAttackCoefficient : polyphonyReleaseCoefficient);
                const auto& densityControls=clipPlaying?splitClipControls[part]:live[part];
                const float g=resonDensity[part].process(resonBus[part][0][frame]*splitPolyGain[part],resonBus[part][1][frame]*splitPolyGain[part],densityControls.reson.density);
                if(g!=1)for(int ch=0;ch<2;++ch)splitBus[part][ch][frame]+=resonBus[part][ch][frame]*(g-1);
                for(auto& channel:splitBus[part])channel[frame]*=splitPolyGain[part];
            }
            rememberSplitRollHistory(part,frames);
            processAudioRolls(frames,static_cast<int>(part));
            auto insertControls=clipPlaying?splitClipControls[part]:live[part];
            applyPerformanceInsert(insertControls,static_cast<int>(part));
            applyControlLfoControls(insertControls,int(part),s3g_thru_lfo::Domain::insert);
            applySequenceLaneInsert(insertControls,int(part));
            splitInserts[part].process(frames,splitBus[part],insertControls);
        }
        auto renderedStripMix=sequenceMode()?sequencePlayback.mix:sequenceLive.mix;
        if(controlLfoRouted)for(int part=0;part<partCount();++part)renderedStripMix.strips[part].pan=controlLfoPan(part,renderedStripMix.strips[part].pan);
        applySequenceLaneStrips(renderedStripMix);
        sequenceStripProcessor.process(frames,splitBus,renderedStripMix,sampleRate,partCount());
        for(std::size_t part=0;part<static_cast<std::size_t>(partCount());++part) {
            if(partCaptureRecording && recordSource==static_cast<int>(part)+2)
                for(std::size_t channel=0;channel<2;++channel)
                    std::copy_n(splitBus[part][channel].data(),frames,partCaptureBus[channel].data());
        }
        const float targetBlend = mixer.splitBlend;
        const float levels[4] {mixer.splitLevelA,mixer.splitLevelB,mixer.splitLevelC,mixer.splitLevelD};
        const float delay[4] {mixer.splitDelayA,mixer.splitDelayB,mixer.splitDelayC,mixer.splitDelayD};
        const float rev[4] {mixer.splitReverbA,mixer.splitReverbB,mixer.splitReverbC,mixer.splitReverbD};
        std::array<float,4u> peaks {};
        // Sequence adapts Opps's protected-lane priority to all four Quad
        // buses. Existing dual-mode priority retains its original semantics.
        const bool sequencePriority=isQuad();
        const auto& sequenceMix=sequenceMode()?sequencePlayback.mix:sequenceLive.mix;
        const bool priorityBypassed=isQuad()&&!sequencePriority;
        const int priorityKey=sequencePriority
            ?sequenceMix.priority-1
            :priorityBypassed?-1:mixer.splitPriority<-.001f?0
                :mixer.splitPriority>.001f?1:-1;
        const int priorityIdentity=priorityKey+(sequencePriority?4:0);
        if(priorityIdentity!=splitDuckKey) {
            splitDuckKey=priorityIdentity;splitDuckEnvelope=0;
            splitDuckHpfInput={};splitDuckHpfOutput={};
            splitDuckHoldRemaining={};
        }
        const float priorityHpf=std::exp(-6.28318530718f
            * clampValue(sequencePriority?sequenceMix.hpfHz:mixer.splitDuckHpfHz,20.0f,2000.0f)/sampleRate);
        const float priorityEnvelopeAttack=1-std::exp(-1/(sampleRate*.002f));
        const float priorityEnvelopeRelease=1-std::exp(-1/(sampleRate*.080f));
        const auto priorityHoldFrames=static_cast<std::uint32_t>(sampleRate
            * clampValue(sequencePriority?sequenceMix.holdMs:mixer.splitDuckHoldMs,0.0f,1000.0f)*.001f);
        const float priorityAttack=1-std::exp(-1/(sampleRate
            * clampValue(sequencePriority?sequenceMix.attackMs:mixer.splitDuckAttackMs,1.0f,250.0f)*.001f));
        const float priorityRelease=1-std::exp(-1/(sampleRate
            * clampValue(sequencePriority?sequenceMix.releaseMs:mixer.splitDuckReleaseMs,10.0f,3000.0f)*.001f));
        const float priorityKnee=clampValue(sequencePriority?sequenceMix.kneeDb:mixer.splitDuckKneeDb,0.0f,24.0f);
        const float priorityDepth=sequencePriority?sequenceMix.depthDb:std::abs(mixer.splitPriority);
        const float priorityThreshold=sequencePriority?sequenceMix.thresholdDb:mixer.splitDuckThresholdDb;
        for(std::size_t frame=0;frame<frames;++frame) {
            splitBlendState+=(targetBlend-splitBlendState)*effectMixSlew;
            if(std::abs(targetBlend-splitBlendState)<1e-6f)splitBlendState=targetBlend;
            splitCurveState+=(static_cast<float>(mixer.splitCurve)-splitCurveState)*effectControlSlew;
            const float linear[2] {1-splitBlendState,splitBlendState};
            float power[2] {};
            // Quad/Sequence use fixed per-lane gains; the dual crossfade curve
            // does not participate in their mix.
            if(!isQuad()){power[0]=std::cos(splitBlendState*1.57079632679f);power[1]=std::sin(splitBlendState*1.57079632679f);}
            float gains[4] {};
            for(std::size_t part=0;part<static_cast<std::size_t>(partCount());++part) {
                const float level=(sequenceMode()?sequenceMuted[part]:settingsForPart(static_cast<int>(part)).muted)?0:levels[part];
                splitLevelState[part]+=(level-splitLevelState[part])*effectMixSlew;
                splitDelayState[part]+=(delay[part]-splitDelayState[part])*effectMixSlew;
                splitReverbState[part]+=(rev[part]-splitReverbState[part])*effectMixSlew;
                gains[part]=(isQuad()?.5f:std::max(0.0f,linear[part]+(power[part]-linear[part])*splitCurveState))*splitLevelState[part];
            }

            // A single stereo-linked detector drives the subordinate part.
            // Detection is post-insert/part-level but pre-crossfade, so the
            // musical balance control cannot alter the compressor response.
            float targetDuck[4] {1,1,1,1};
            if(priorityKey>=0) {
                float detector=0;
                for(std::size_t channel=0;channel<2;++channel) {
                    const float input=splitBus[priorityKey][channel][frame]*splitLevelState[priorityKey];
                    const float filtered=priorityHpf*(splitDuckHpfOutput[channel]
                        + input-splitDuckHpfInput[channel]);
                    splitDuckHpfInput[channel]=input;
                    splitDuckHpfOutput[channel]=filtered;
                    detector=std::max(detector,std::abs(filtered));
                }
                const float envelopeCoefficient=detector>splitDuckEnvelope
                    ?priorityEnvelopeAttack:priorityEnvelopeRelease;
                splitDuckEnvelope+=(detector-splitDuckEnvelope)*envelopeCoefficient;
                const float levelDb=20*std::log10(std::max(splitDuckEnvelope,1e-8f));
                const float over=levelDb-priorityThreshold;
                float compressedOver=0;
                if(priorityKnee<=.001f)compressedOver=std::max(0.0f,over);
                else if(over>=priorityKnee*.5f)compressedOver=over;
                else if(over>-priorityKnee*.5f) {
                    const float inside=over+priorityKnee*.5f;
                    compressedOver=inside*inside/(2*priorityKnee);
                }
                const float reduction=std::min(priorityDepth,
                    compressedOver*.75f); // 4:1 response, limited by PRIO.
                const float gain=std::pow(10.0f,-reduction/20.0f);
                for(int p=0;p<partCount();++p)if(p!=priorityKey)targetDuck[p]=gain;
            } else {
                splitDuckEnvelope*=.999f;
            }
            for(std::size_t part=0;part<static_cast<std::size_t>(partCount());++part) {
                if(targetDuck[part]<splitDuckGainState[part]) {
                    splitDuckGainState[part]+=(targetDuck[part]-splitDuckGainState[part])*priorityAttack;
                    splitDuckHoldRemaining[part]=priorityHoldFrames;
                } else if(splitDuckHoldRemaining[part])--splitDuckHoldRemaining[part];
                else splitDuckGainState[part]+=(targetDuck[part]-splitDuckGainState[part])*priorityRelease;
                if(std::abs(1-splitDuckGainState[part])<1e-6f&&targetDuck[part]==1)
                    splitDuckGainState[part]=1;
            }
            for(std::size_t part=0;part<static_cast<std::size_t>(partCount());++part)
                splitFrameGain[part][frame]=gains[part]
                    *(!priorityBypassed?splitDuckGainState[part]:1.0f);
            for(std::size_t channel=0;channel<2;++channel) {
                float dry=0,sendDelay=0,sendReverb=0;
                for(int p=0;p<partCount();++p) {
                    const float unducked=splitBus[p][channel][frame]*gains[p];
                    const float duck=!priorityBypassed?splitDuckGainState[p]:1.0f;
                    const float value=unducked*duck;
                    const float sendValue=sequencePriority||mixer.splitDuckRoute?value:unducked;
                    peaks[p]=std::max(peaks[p],std::abs(value));
                    dry+=value;sendDelay+=sendValue*splitDelayState[p];sendReverb+=sendValue*splitReverbState[p];
                }
                voiceMix[channel][frame]=dry;
                splitDelayInput[channel][frame]=sendDelay;splitReverbInput[channel][frame]=sendReverb;
            }
        }
        const float decay=std::exp(-static_cast<float>(frames)/(sampleRate*.15f));
        for(std::size_t part=0;part<static_cast<std::size_t>(partCount());++part)splitMeter[part]=std::max(peaks[part],splitMeter[part]*decay);
    }

    // Readouts use the actual post-insert/post-Blend bus, excluding shared tails.
    int mixStatus(char* buffer,int length) const
    {
        const auto mixer=effectiveSplitMixer(clipPlaying?clipControls:controls);
        int count[4]{},reason[4]{};bool sounding[4]{};
        for(const auto& v:voices)if(v.active){++count[v.part];sounding[v.part]=true;}
        for(const auto& roll:rolls)if(roll.active)sounding[clampValue(roll.part,0,3)]=true;
        for(int p=0;p<partCount();++p) {
            if(splitParts[p].settings.muted)reason[p]=1;
            else if(lockedValue(mixer,outputGain,partLevelParameter(p))<=1e-6f)reason[p]=2;
            else if(!isQuad()&&(p?mixer.splitBlend:1-mixer.splitBlend)<=1e-6f)reason[p]=3;
            else {bool loaded=false;for(std::size_t lane=0;lane<4;++lane)loaded|=engine.laneLoaded(lane)&&partOwnsLane(p,lane);
                if(!loaded)reason[p]=4;else if(!sounding[p])reason[p]=5;}
        }
        if(isQuad())return std::snprintf(buffer,length,"%.4f,%.4f,%.4f,%.4f,%d,%d,%d,%d,%d,%d,%d,%d",splitMeter[0],splitMeter[1],splitMeter[2],splitMeter[3],count[0],count[1],count[2],count[3],reason[0],reason[1],reason[2],reason[3]);
        return std::snprintf(buffer,length,"%.4f,%.4f,%d,%d,%d,%d",splitMeter[0],splitMeter[1],count[0],count[1],reason[0],reason[1]);
    }

    void rememberSplitRollHistory(std::size_t part, std::size_t frames)
    {
        float* left=splitRollHistory.get()+part*2u*rollCapacityFrames;
        float* right=left+rollCapacityFrames;
        for(std::size_t frame=0;frame<frames;++frame) {
            left[splitRollWrite[part]]=splitBus[part][0][frame];
            right[splitRollWrite[part]]=splitBus[part][1][frame];
            splitRollWrite[part]=(splitRollWrite[part]+1)%rollCapacityFrames;
        }
        splitRollFrames[part]=std::min(rollCapacityFrames,splitRollFrames[part]+frames);
    }

    static bool splitParameterInterpolates(std::size_t index)
    {
        switch(static_cast<LockParameter>(index)) {
            case LockParameter::algorithm: case LockParameter::motionMode: case LockParameter::motionSound:
            case LockParameter::lanesMode: case LockParameter::lanePath: case LockParameter::lanesStretch:
            case LockParameter::grainMode: case LockParameter::grainWindow: case LockParameter::cutupsMode:
            case LockParameter::motorShape: case LockParameter::laneBlend: case LockParameter::lanePathShape:
            case LockParameter::grainBias: case LockParameter::grainTiming: case LockParameter::grainProcess:
            case LockParameter::grainAdvance: case LockParameter::cutClock: case LockParameter::cutDivision:
            case LockParameter::cutLaneOrder: case LockParameter::cutPolyPath: case LockParameter::cutLaneAdvance:
            case LockParameter::cutRegionMode: case LockParameter::sampleMode: case LockParameter::sampleRegionMode:
            case LockParameter::motionRateBasis: case LockParameter::segmentTrigger: case LockParameter::segmentOverlap:
            case LockParameter::glitchMode: case LockParameter::glitchClock: case LockParameter::glitchDivision:
            case LockParameter::longGrainMode: case LockParameter::longGrainShape: case LockParameter::longGrainBias:
            case LockParameter::longGrainAdvance: case LockParameter::wavesetGroup: case LockParameter::wavesetRepeats:
            case LockParameter::wavesetStride: case LockParameter::wavesetAdvance: case LockParameter::wavesetDirection:
            case LockParameter::wavesetProcess: case LockParameter::wavesetDetail: case LockParameter::splitCurve:
            case LockParameter::formantFreeze: case LockParameter::stochasticSourceHold: case LockParameter::stochasticHoldPosition:
            case LockParameter::formantFreezePosition:
                return false;
            default:return true;
        }
    }

    static std::array<int,10> settingsValues(const PartSettings& s)
    { return {s.root,s.octave+3,s.scale,s.mode,s.pressure,s.holdMs,s.stackHold,s.glitchHold,s.muted,s.variation}; }

    static bool decodeSettings(const std::array<int,10>& v, PartSettings& s)
    {
        if(v[0]<24||v[0]>96||v[1]<0||v[1]>6||v[2]<0||v[2]>24||v[3]<0||v[3]>3
           ||v[4]<0||v[4]>4||v[5]<0||v[5]>60000||v[6]<0||v[6]>1||v[7]<0||v[7]>1||v[8]<0||v[8]>1||v[9]<0||v[9]>4)return false;
        s={v[0],v[1]-3,v[2],v[3],v[4],v[5],v[6],v[7],v[8],v[9]};return true;
    }

    static bool writePartSettings(std::FILE* file,const PartSettings& s)
    {
        for(int value:settingsValues(s))if(!writeU32(file,static_cast<std::uint32_t>(value)))return false;
        return true;
    }
    static bool readPartSettings(std::FILE* file,PartSettings& s)
    {
        std::array<int,10> values{};
        for(auto& value:values){std::uint32_t n=0;if(!readU32(file,n)||n>60000)return false;value=static_cast<int>(n);}
        return decodeSettings(values,s);
    }
    static bool writeSplitExtension(std::FILE* file,const std::array<ClipSlot,kClipSlotCount>& clips)
    {
        if(!writeU32(file,0x53504c33u))return false;
        for(const auto& clip:clips) {
            if(!writeU32(file,(clip.splitEnabled?1u:0u)|(clip.sharedDual?2u:0u)|(clip.quadMode?4u:0u)|(clip.quadInitialized?8u:0u))||!writeU32(file,clip.splitInitialized?1u:0u)
               ||!writeU32(file,static_cast<std::uint32_t>(clip.splitFocus))||!writePartSettings(file,clip.singleSettings))return false;
            for(std::size_t part=0;part<4;++part) {
                for(std::size_t p=0;p<kVersion19LockParameterCount;++p)if(!writeF32(file,clip.splitValues[part][p]))return false;
                if(!writePartSettings(file,clip.splitSettings[part]))return false;
            }
        }
        return true;
    }
    static bool readSplitExtension(std::FILE* file,std::array<ClipSlot,kClipSlotCount>& clips)
    {
        std::uint32_t magic=0;if(!readU32(file,magic)||(magic!=0x53504c31u&&magic!=0x53504c32u&&magic!=0x53504c33u))return false;
        const bool quadFormat=magic==0x53504c33u;
        for(auto& clip:clips) {
            std::uint32_t mode=0,initialized=0,focus=0;
            if(!readU32(file,mode)||mode>(quadFormat?15u:magic==0x53504c31u?1u:3u)||((mode&6u)==6u)||!readU32(file,initialized)||initialized>1||!readU32(file,focus)||focus>(quadFormat&&(mode&5u)==5u?3u:1u)||!readPartSettings(file,clip.singleSettings))return false;
            clip.splitEnabled=mode&1u;clip.sharedDual=mode&2u;clip.quadMode=mode&4u;clip.quadInitialized=mode&8u;clip.splitInitialized=initialized!=0;clip.splitFocus=focus;
            for(std::size_t part=0;part<(quadFormat?4u:2u);++part) {
                clip.splitValues[part]=clip.baseValues;
                for(std::size_t p=0;p<(quadFormat?kVersion19LockParameterCount:kVersion14LockParameterCount);++p)if(!readF32(file,clip.splitValues[part][p]))return false;
                if(!readPartSettings(file,clip.splitSettings[part]))return false;
            }
            if(!quadFormat)for(int part=2;part<4;++part){clip.splitValues[part]=clip.splitValues[0];clip.splitSettings[part]=clip.splitSettings[0];}
        }
        return true;
    }

    int appendSplitJson(char* buffer,int capacity,int length) const
    {
        PersistentStateSnapshot snapshot; snapshot.capture(*this);
        return snapshot.appendSplitJson(buffer,capacity,length);
    }

    bool restoreSplitJson(const char* json)
    {
        float enabled=0,initialized=0,focus=0,shared=0,quad=0,quadInit=0,parts=2;
        if(!jsonNumber(json,"split_enabled",enabled))return true;
        jsonNumber(json,"split_shared",shared);jsonNumber(json,"split_quad",quad);jsonNumber(json,"quad_initialized",quadInit);jsonNumber(json,"split_parts",parts);
        if((parts!=2&&parts!=4)||(quad>=.5f&&shared>=.5f))return false;
        float parameterCount=0;jsonNumber(json,"split_params_count",parameterCount);
        const std::size_t storedCount=parts==4?(parameterCount==244?kLockParameterCount:parameterCount==242?kVersion31LockParameterCount:parameterCount==234?kVersion30LockParameterCount:parameterCount==226?kVersion29LockParameterCount:parameterCount==216?kVersion28LockParameterCount:parameterCount==215?kVersion27LockParameterCount:parameterCount==213?kVersion26LockParameterCount:parameterCount==205?kVersion25LockParameterCount:parameterCount==199?kVersion22LockParameterCount:parameterCount==196?kVersion21LockParameterCount:parameterCount==195?kVersion20LockParameterCount:kVersion19LockParameterCount):kVersion14LockParameterCount;
        jsonNumber(json,"split_initialized",initialized);jsonNumber(json,"split_focus",focus);
        std::array<Engine::Controls,5> restored{};std::array<PartSettings,5> settings{};
        const char* names[]{"\"split_single\":[","\"split_a\":[","\"split_b\":[","\"split_c\":[","\"split_d\":["};
        for(std::size_t group=0;group<static_cast<std::size_t>(parts+1);++group) {
            const char* text=std::strstr(json,names[group]);if(!text)return false;text+=std::strlen(names[group]);
            float ignoredGain=outputGain;
            for(std::size_t p=0;p<storedCount;++p) {
                char* end=nullptr;const float value=std::strtof(text,&end);
                if(end==text||!std::isfinite(value)||*end!=',')return false;
                applyLockedValue(restored[group],ignoredGain,p,value);text=end+1;
            }
            std::array<int,10> v{};
            for(std::size_t i=0;i<v.size();++i) {
                char* end=nullptr;const long value=std::strtol(text,&end,10);
                if(end==text||value<0||value>60000||*end!=(i+1<v.size()?',':']'))return false;
                v[i]=static_cast<int>(value);text=end+1;
            }
            if(!decodeSettings(v,settings[group])||!readVoiceEngineJson(json,static_cast<int>(group),settings[group].engines)||!readVoicePlayJson(json,static_cast<int>(group),settings[group].engines))return false;
        }
        if(parts==2)for(int group=3;group<5;++group){restored[group]=restored[1];settings[group]=settings[1];}
        const char* pathNames[]{"stack_path_single","stack_path_a","stack_path_b","stack_path_c","stack_path_d"};
        for(int group=0;group<5;++group)if(!readStackPathJson(json,pathNames[group],restored[group].stackPath))return false;
        for(int group=0;group<5;++group) {
            char key[40]{};float value=0;std::snprintf(key,sizeof(key),"%s_voice_mode",names[group]);
            if(jsonNumber(json,key,value))settings[group].voiceMode=clampValue(static_cast<int>(value),0,2);
        }
        std::array<float,4> preferences {-1,-1,-1,-1};
        const char* preferred=std::strstr(json,"\"split_lane_preferences\":[");
        if(preferred) {
            preferred+=std::strlen("\"split_lane_preferences\":[");
            for(std::size_t i=0;i<preferences.size();++i) {
                char* end=nullptr;const float v=std::strtof(preferred,&end);
                if(end==preferred||!std::isfinite(v)||(v!=-1.f&&(v<0.f||v>3.f))||*end!=(i+1==preferences.size()?']':','))return false;
                preferences[i]=v;preferred=end+1;
            }
        }
        float bank=0;jsonNumber(json,"bank_mode",bank);bankMode=bank>=.5f && enabled>=.5f && shared>=.5f && quad<.5f;
        float baseRate=1,source=0,sourceVersion=1;jsonNumber(json,"bank_master_rate",baseRate);
        bankMasterRate=clampValue(baseRate,.125f,8.f);bankRecordSource=2;
        if(jsonNumber(json,"bank_record_source",source)) {
            jsonNumber(json,"bank_source_version",sourceVersion);
            bankRecordSource=sourceVersion>=2?clampValue(static_cast<int>(source),0,3):(source>=.5f?0:2);
        }
        float returnMode=bankMode?4.f:quad>=.5f?3.f:shared>=.5f?2.f:1.f;
        if(jsonNumber(json,"split_return_mode",returnMode)&&(!std::isfinite(returnMode)||returnMode<1||returnMode>s3g_thru_material::mode||std::floor(returnMode)!=returnMode))return false;
        lastNonSingleMode=static_cast<int>(returnMode);
        splitMixerOverrides.fill(false);voiceEngineTraversal={};
        splitLanePreferences=preferences;
        splitSingleControls=restored[0];splitSingleSettings=settings[0];
        for(std::size_t p=0;p<4;++p){splitParts[p].controls=restored[p+1];splitParts[p].settings=settings[p+1];}
        splitEnabled=enabled>=.5f;sharedDual=shared>=.5f;quadMode=quad>=.5f;quadInitialized=quadInit>=.5f;splitInitialized=initialized>=.5f;splitFocus=clampValue(static_cast<int>(focus),0,partCount()-1);
        if(!splitEnabled){voiceMode=settings[0].voiceMode;voiceEngineSettings=settings[0].engines;controls.stackPath=restored[0].stackPath;for(std::size_t p=kVersion19LockParameterCount;p<kLockParameterCount;++p)applyLockedValue(controls,outputGain,p,lockedValue(restored[0],outputGain,p));}
        if(splitEnabled) {
            float ignored=outputGain;
            for(std::size_t p=0;p<kLockParameterCount;++p)if(!splitPartParameter(p))applyLockedValue(controls,ignored,p,lockedValue(restored[1],outputGain,p));
            loadPartEditor(splitFocus);
        }
        resetSplitLaneReferences();
        for(int part=0;part<4;++part)splitClipControls[part]=liveControlsForPart(part);
        return true;
    }

    static bool writeSplitLanePreferences(std::FILE* file,const std::array<ClipSlot,kClipSlotCount>& clips) {
        if(!writeU32(file,0x31504c53u))return false; // SLP1
        for(const auto& clip:clips)for(float value:clip.splitLanePreferences)
            if(!writeF32(file,value))return false;
        return true;
    }
    static bool readSplitLanePreferences(std::FILE* file,std::array<ClipSlot,kClipSlotCount>& clips) {
        std::uint32_t magic=0;
        if(!readU32(file,magic)||magic!=0x31504c53u)return false;
        for(auto& clip:clips)for(float& value:clip.splitLanePreferences)
            if(!readF32(file,value)||(value!=-1.f&&(value<0.f||value>3.f)))return false;
        return true;
    }
