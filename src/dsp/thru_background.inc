#include "thru_state_snapshot.inc"

    enum BackgroundJob { backgroundIdle, backgroundCopying, backgroundRequested,
                         backgroundWorking, backgroundComplete };
    struct PersistenceSnapshot {
        std::array<ClipSlot, kClipSlotCount> clips;
        SavedChainBanks banks;
        PersistentStateSnapshot state;
        int chainBank=0,chainPlayBank=0;
        std::array<char, kStateTextSize> json {};
        std::array<char,kPersistencePathSize> directory {};
        std::uint64_t revision = 0u, generation = 0u, observedGeneration = 0u;
        float tempo = 120.0f, swing = 0.5f;
        LaunchQuantize quantize = LaunchQuantize::off;
        std::size_t grainLimit = 8u;
        int active = 0, chainPosition = 0, chainEdit = 0;
        bool success = false;
    };
    struct LaneSnapshot {
        std::size_t lane = 0u, frames = 0u, copied = 0u;
        std::size_t sourceFrames = 0u, firstFrame = 0u;
        bool editorZoom = false, material = false;
        s3g_thru::SliceMap materialMarkers{};
        s3g_thru_material::Layout materialLayout{};
        s3g_thru_material::Arrangement materialArrangement{};
        std::uint64_t materialProject = 0;
        std::uint32_t viewToken = 0;
        float viewLow = 0, viewHigh = 1;
        std::uint64_t revision = 0u;
        float rate = 44100.0f;
        bool archive = false, success = false, collision = false;
        int clip = -1;
        std::array<char, kPersistencePathSize> path {};
        RegionMap regions;
        WaveBins minimum {}, maximum {};
    };
    std::unique_ptr<PersistenceSnapshot> persistenceSnapshot;
    std::unique_ptr<float[]> backgroundAudio;
    LaneSnapshot laneSnapshot;
    pthread_t backgroundThread {};
    std::atomic<bool> backgroundRunning {false};
    std::atomic<int> persistenceJob {backgroundIdle}, laneJob {backgroundIdle};
    bool backgroundStarted = false, maintenanceRequested = false;
    std::uint64_t persistentRevision = 1u, lastPersistentEditFrame = 0u;
    std::size_t persistenceCopyOffset = 0u;
    std::uint64_t nextPersistenceGeneration = 1u;
    std::uint64_t laneRetryFrame = 0u, saveRetryFrame = 0u;
    bool saveFailed = false;
    bool recordStartPending = false;
    std::size_t pendingRecordLane = 0u;
    std::atomic<std::uint64_t> maximumControlMicros {0u}, maximumQueryMicros {0u};
    std::atomic<std::uint64_t> maximumWorkMicros {0u}, workOverruns {0u};
    std::atomic<std::uint64_t> pendingCallbackNanos {0u};
    std::atomic<std::uint64_t> maximumRenderCpuMicros {0u}, maximumRenderWaitMicros {0u}, renderCpuOverruns {0u};
    std::atomic<bool> renderCpuClockAvailable {false};
    // Optional stage timing, enabled only while the on-device report is open.
    bool renderProfileEnabled=false,renderProfileActive=false,renderAudioStarted=false;
    std::uint64_t renderProfileLast=0,renderProfilePeakTotal=0,renderProfileMissTotal=0;
    std::array<std::uint64_t,6> renderProfileCurrent{},renderProfilePeak{},renderProfileMiss{};
    void resetRenderProfile(){renderProfilePeakTotal=renderProfileMissTotal=0;renderProfilePeak={};renderProfileMiss={};}
    void beginRenderProfile(){
        if(!renderProfileEnabled)return;
        timespec now{};clock_gettime(CLOCK_MONOTONIC,&now);
        renderProfileLast=std::uint64_t(now.tv_sec)*1000000000u+std::uint64_t(now.tv_nsec);
        renderProfileCurrent={};
    }
    void markRenderProfile(int section){
        if(!renderProfileEnabled)return;
        timespec now{};clock_gettime(CLOCK_MONOTONIC,&now);
        const auto stamp=std::uint64_t(now.tv_sec)*1000000000u+std::uint64_t(now.tv_nsec);
        renderProfileCurrent[std::size_t(section)]+=stamp-renderProfileLast;renderProfileLast=stamp;
    }
    void mergeRenderProfile(const std::array<std::uint64_t,6>& child){
        if(!renderProfileEnabled)return;
        timespec now{};clock_gettime(CLOCK_MONOTONIC,&now);
        const auto stamp=std::uint64_t(now.tv_sec)*1000000000u+std::uint64_t(now.tv_nsec);
        const auto elapsed=stamp-renderProfileLast;
        std::uint64_t measured=0;
        for(std::size_t i=0;i<child.size();++i){renderProfileCurrent[i]+=child[i];measured+=child[i];}
        // Attribute wrapper overhead without counting the child render twice.
        if(elapsed>measured)renderProfileCurrent[2]+=elapsed-measured;
        renderProfileLast=stamp;
    }
    void finishRenderProfile(){
        if(!renderProfileEnabled)return;
        std::uint64_t total=0;for(auto ns:renderProfileCurrent)total+=ns;
        if(total>renderProfilePeakTotal){renderProfilePeakTotal=total;renderProfilePeak=renderProfileCurrent;}
    }


    void observePersistenceGeneration(std::uint64_t generation)
    {
        const auto next = generation == ~std::uint64_t {0u} ? generation : generation + 1u;
        nextPersistenceGeneration = std::max(nextPersistenceGeneration, next);
    }

    std::uint64_t reservePersistenceGeneration()
    {
        if (nextPersistenceGeneration == ~std::uint64_t {0u}) {
            setError("Saved generation counter exhausted");
            return 0u;
        }
        return nextPersistenceGeneration++;
    }

    static void* backgroundEntry(void* opaque)
    {
        auto& self = *static_cast<ThruInstance*>(opaque);
        s3g_daisy::configureBackgroundThread();
        while (self.backgroundRunning.load(std::memory_order_acquire)
            || self.laneJob.load(std::memory_order_acquire) == backgroundRequested
            || self.persistenceJob.load(std::memory_order_acquire) == backgroundRequested
            || self.bankJob.load(std::memory_order_acquire)==2
            || self.customSaveJob.load(std::memory_order_acquire)==1
            || self.projectJob.load(std::memory_order_acquire)==projectRequested
            || self.namingJob.load(std::memory_order_acquire)==2
            || self.liveCaptureJob.load(std::memory_order_acquire)==1) {
            if(self.processComposerProjectsWorker())continue;
            if(self.serviceComposerOpeningWorker())continue;
            if(self.projectReleaseNext.exchange(false,std::memory_order_acq_rel)){self.projectNext.reset();continue;}
            if(self.processLiveCapture())continue;
            if(self.processBankJob())continue;
            if (self.laneJob.load(std::memory_order_acquire) == backgroundRequested) {
                self.laneJob.store(backgroundWorking, std::memory_order_release);
                auto& job = self.laneSnapshot;
                const float* left = self.backgroundAudio.get();
                const float* right = left + self.laneCapacityFrames;
                if (job.material) {
                    try {
                        s3g_thru_synth::SourceAudio source;
                        source.rate = job.rate;
                        source.left.assign(left, left + job.frames);
                        source.right.assign(right, right + job.frames);
                        source.slices = job.materialMarkers;
                        job.materialArrangement = s3g_thru_build::arrangeMaterial(source, [&] {
                            return !self.backgroundRunning.load(std::memory_order_relaxed);
                        }, job.materialLayout);
                        job.success = true;
                    } catch (...) {
                        job.materialArrangement = {};
                        job.success = false;
                    }
                    self.laneJob.store(backgroundComplete, std::memory_order_release);
                    continue;
                }
                if (!job.editorZoom) analyzeRegions(left, right, job.frames, job.rate, job.regions);
                analyzeWaveform(left, right, job.frames, job.minimum, job.maximum);
                job.success = true;
                if (job.archive) {
                    std::array<char, kPersistencePathSize> temporary {};
                    const int length = std::snprintf(temporary.data(), temporary.size(),
                        "%s.tmp", job.path.data());
                    job.success = length > 0 && static_cast<std::size_t>(length) < temporary.size()
                        && writeStereoWavFile(left, right, job.frames, job.rate,
                            job.path.data(), temporary.data(), true, &job.collision);
                }
                self.laneJob.store(backgroundComplete, std::memory_order_release);
                continue;
            }
            if(self.customSaveJob.load(std::memory_order_acquire)==1) {
                self.customSaveJob.store(2,std::memory_order_release);
                auto& job=*self.customSaveSnapshot;job.success=self.writeCustomMidiFile(job.state);
                self.customSaveJob.store(3,std::memory_order_release);continue;
            }
            if (self.persistenceJob.load(std::memory_order_acquire) == backgroundRequested) {
                self.persistenceJob.store(backgroundWorking, std::memory_order_release);
                auto& job = *self.persistenceSnapshot;
                // Floating-point/text formatting is intentionally off the
                // audio callback, using only the job's immutable owned image.
                const int length=job.state.serializeState(job.json.data(),job.json.size(),job.generation);
                job.success=length>0&&std::size_t(length)<job.json.size()
                    &&self.writeMetadataFiles(&job);
                self.persistenceJob.store(backgroundComplete, std::memory_order_release);
                continue;
            }
            if(self.processProjectJob())continue;
            if(self.processNamingJob())continue;
            if((!self.projectLocked()||self.composerProjectsPacket.load(std::memory_order_acquire))&&self.processComposerWorker())continue;
            if(self.processComposerProjectsWorker())continue;
            const timespec delay {0, 1000000};
            nanosleep(&delay, nullptr);
        }
        return nullptr;
    }

    bool startBackgroundWork()
    {
        backgroundAudio.reset(new (std::nothrow) float[laneCapacityFrames * 2u]);
        if (persistenceEnabled) {persistenceSnapshot.reset(new (std::nothrow) PersistenceSnapshot);customSaveSnapshot.reset(new(std::nothrow) CustomSaveSnapshot);}
        if (!backgroundAudio || (persistenceEnabled && (!persistenceSnapshot||!customSaveSnapshot))) return false;
        backgroundRunning.store(true, std::memory_order_release);
        if (!s3g_daisy::startBackgroundThread(backgroundThread, backgroundEntry, this)) {
            backgroundRunning.store(false, std::memory_order_release);
            return false;
        }
        backgroundStarted = true;
        return true;
    }

    void stopBackgroundWork()
    {
        if (!backgroundStarted) return;
        if(projectJob.load()!=projectIdle)projectCancel.store(true,std::memory_order_release);
        if(projectJob.load()==projectWaiting)projectJob.store(projectIdle);
        backgroundRunning.store(false, std::memory_order_release);
        pthread_join(backgroundThread, nullptr);
        backgroundStarted = false;
        consumeBackgroundResults();
    }

    void consumeBackgroundResults()
    {
        consumeBankJob();consumeCustomMidiSave();consumeProjectJob();
        if (laneJob.load(std::memory_order_acquire) == backgroundComplete) {
            const auto& job = laneSnapshot;
            const bool current = job.revision == wavesetSourceRevisions[job.lane]
                && engine.laneFrames(job.lane) == job.sourceFrames
                && (recordingLaneMask & (1u << job.lane)) == 0u
                && (pendingClearMask & (1u << job.lane)) == 0u;
            if (job.material) {
                if (current && materialMode && job.clip == activeClip
                    && job.materialProject == projectSerial
                    && job.materialLayout == materialPrograms[job.lane].layout) {
                    retireUnmappedMaterialPads(job.lane, job.materialArrangement);
                    materialMaps[job.lane] = {
                        job.materialArrangement, job.revision, job.clip, job.materialProject,
                        true, !job.success, job.materialLayout, nextMaterialMapToken()
                    };
                }
            } else {
                if (current && job.editorZoom && sliceEditor.active
                    && selectedLane==job.lane && sliceEditor.viewRequest==job.viewToken) {
                    sliceEditor.minimum=job.minimum;sliceEditor.maximum=job.maximum;
                    sliceEditor.readyLow=job.viewLow;sliceEditor.readyHigh=job.viewHigh;
                    sliceEditor.viewLane=job.lane;sliceEditor.viewRevision=job.revision;
                    sliceEditor.viewComplete=job.viewToken;
                }
                if (current && !job.editorZoom) {
                    installRegionMap(job.lane, job.regions, false);
                    pendingRegionAnalysisMask &= ~(1u << job.lane);
                    waveMinimum[job.lane] = job.minimum;
                    waveMaximum[job.lane] = job.maximum;
                    waveDirtyMask &= ~(1u << job.lane);
                    waveTextDirty = true;
                    if (job.archive && job.success
                        && pendingCaptureClips[job.lane] == job.clip) {
                        pendingCaptureSaveMask &= ~(1u << job.lane);
                        pendingCaptureClips[job.lane] = -1;
                    }
                }
                if (!job.success) {
                    if (current && job.archive && job.collision) {
                        // A restored counter or external file may collide. Allocate
                        // another monotonic name without querying storage here.
                        std::array<char, kPersistencePathSize> path {};
                        const char* suffix = std::strrchr(job.path.data(), '-');
                        std::array<char, 32u> kind {};
                        const char* extension = suffix ? std::strrchr(suffix, '.') : nullptr;
                        std::snprintf(kind.data(), kind.size(), "%.*s",
                            extension ? static_cast<int>(extension - suffix - 1) : 5,
                            suffix ? suffix + 1 : "retry");
                        std::uint64_t id = 0u;
                        if (allocateCapturePath(job.clip, job.lane, kind.data(), path.data(), path.size(), &id)) {
                            currentLaneSourcePaths[job.lane] = path;
                            clipSlots[static_cast<std::size_t>(job.clip)].laneSourcePaths[job.lane] = path;
                            if (std::strncmp(laneSourceLabels[job.lane].data(), "TAKE ", 5u) == 0) {
                                std::snprintf(laneSourceLabels[job.lane].data(), laneSourceLabels[job.lane].size(),
                                    "TAKE %010llu", static_cast<unsigned long long>(id));
                                clipSlots[static_cast<std::size_t>(job.clip)].laneSourceLabels[job.lane]
                                    = laneSourceLabels[job.lane];
                            }
                            markPersistentStateDirty();
                        }
                    } else {
                        laneRetryFrame = renderClockSamples.load(std::memory_order_relaxed)
                            + static_cast<std::uint64_t>(sampleRate * 2.0f);
                        saveFailed=true;
                        setError("Recording save failed; take retained in memory");
                    }
                }
            }
            laneJob.store(backgroundIdle, std::memory_order_release);
        }
        if (persistenceJob.load(std::memory_order_acquire) == backgroundComplete) {
            const auto& job = *persistenceSnapshot;
            if (job.success) {
                persistenceGeneration = std::max(persistenceGeneration, job.generation);
                if (job.revision == persistentRevision) persistentStateDirty = false;
            } else {
                saveFailed=true;
                setError("Background save failed; previous saved set retained");
                saveRetryFrame = renderClockSamples.load(std::memory_order_relaxed)
                    + static_cast<std::uint64_t>(sampleRate * 2.0f);
            }
            persistenceJob.store(backgroundIdle, std::memory_order_release);
        }
    }

    void serviceBackgroundWork()
    {
        if (!backgroundStarted) return;
        if (clipFinishPending && clipRecording) finishClipRecording();
        consumeBackgroundResults();
        serviceComposerProjects();
        if(projectApplying)return;
        if(!projectLocked()){serviceNaming();serviceComposer();}
        if(projectImportInstalled.load(std::memory_order_acquire))return;
        serviceCustomMidiSave();
        auto state = laneJob.load(std::memory_order_acquire);
        if (state == backgroundCopying
            && (laneSnapshot.revision != wavesetSourceRevisions[laneSnapshot.lane]
                || engine.laneFrames(laneSnapshot.lane) != laneSnapshot.sourceFrames
                || (laneSnapshot.material && (!materialMode || laneSnapshot.clip != activeClip
                    || laneSnapshot.materialProject != projectSerial
                    || laneSnapshot.materialLayout != materialPrograms[laneSnapshot.lane].layout))
                || (laneSnapshot.editorZoom && (!sliceEditor.active || selectedLane!=laneSnapshot.lane || sliceEditor.viewRequest!=laneSnapshot.viewToken))
                || (recordingLaneMask & (1u << laneSnapshot.lane)) != 0u
                || (pendingClearMask & (1u << laneSnapshot.lane)) != 0u)) {
            laneJob.store(backgroundIdle, std::memory_order_release);
            state = backgroundIdle;
        }
        if (state == backgroundIdle
            && renderClockSamples.load(std::memory_order_relaxed) >= laneRetryFrame) {
            const std::uint32_t wanted = pendingCaptureSaveMask != 0u
                ? pendingCaptureSaveMask : (waveDirtyMask | pendingRegionAnalysisMask);
            for (std::size_t lane = 0u; lane < kLaneCount; ++lane) {
                const auto bit = 1u << lane;
                if ((wanted & bit) == 0u || (recordingLaneMask & bit) != 0u
                    || (pendingClearMask & bit) != 0u) continue;
                if (!engine.laneLoaded(lane)) {
                    waveMinimum[lane].fill(0); waveMaximum[lane].fill(0);
                    waveDirtyMask &= ~bit; pendingRegionAnalysisMask &= ~bit;
                    waveTextDirty = true;
                    continue;
                }
                laneSnapshot.lane = lane;
                laneSnapshot.frames = engine.laneFrames(lane);
                laneSnapshot.sourceFrames=laneSnapshot.frames;laneSnapshot.firstFrame=0;laneSnapshot.editorZoom=false;laneSnapshot.material=false;
                laneSnapshot.rate = engine.laneSampleRate(lane);
                laneSnapshot.revision = wavesetSourceRevisions[lane];
                laneSnapshot.copied = 0u;
                laneSnapshot.archive = persistenceEnabled && (pendingCaptureSaveMask & bit) != 0u;
                laneSnapshot.collision = false;
                laneSnapshot.clip = pendingCaptureClips[lane];
                laneSnapshot.path = currentLaneSourcePaths[lane];
                laneJob.store(backgroundCopying, std::memory_order_release);
                state = backgroundCopying;
                break;
            }
        }
        if (state == backgroundIdle && sliceEditor.active && sliceEditorAllowed()
            && sliceEditor.viewRequest!=sliceEditor.viewComplete) {
            auto& job=laneSnapshot;
            job.lane=selectedLane;job.sourceFrames=engine.laneFrames(selectedLane);
            job.firstFrame=std::min(job.sourceFrames-1,static_cast<std::size_t>(sliceEditor.viewLow*job.sourceFrames));
            const auto end=std::min(job.sourceFrames,std::max(job.firstFrame+1,
                static_cast<std::size_t>(std::ceil(sliceEditor.viewHigh*job.sourceFrames))));
            job.frames=end-job.firstFrame;job.copied=0;job.editorZoom=true;job.material=false;
            job.viewToken=sliceEditor.viewRequest;job.revision=wavesetSourceRevisions[selectedLane];
            job.viewLow=static_cast<float>(job.firstFrame)/job.sourceFrames;
            job.viewHigh=static_cast<float>(end)/job.sourceFrames;
            job.rate=engine.laneSampleRate(selectedLane);job.archive=job.collision=false;job.clip=-1;
            laneJob.store(backgroundCopying,std::memory_order_release);state=backgroundCopying;
        }
        if (state == backgroundIdle && materialMode && !sampleLoadBusy()
            && !clipPreparationInFlight() && !projectLocked()) {
            // The selected lane is ready first. Other loaded lanes can prepare
            // in the background so selecting one during play feels immediate.
            for (std::size_t offset = 0; offset < kLaneCount; ++offset) {
                const auto lane = (selectedLane + offset) % kLaneCount;
                if (!materialSourceReady(lane)) continue;
                auto& job = laneSnapshot;
                job.lane = lane;
                job.sourceFrames = job.frames = engine.laneFrames(lane);
                job.firstFrame = job.copied = 0;
                job.editorZoom = job.archive = job.collision = false;
                job.material = true;
                job.rate = engine.laneSampleRate(lane);
                job.revision = wavesetSourceRevisions[lane];
                job.clip = activeClip;
                job.materialProject = projectSerial;
                job.materialMarkers = fileSliceMaps[lane];
                job.materialLayout = materialPrograms[lane].layout;
                laneJob.store(backgroundCopying, std::memory_order_release);
                state = backgroundCopying;
                break;
            }
        }
        if (state == backgroundCopying) {
            auto& job = laneSnapshot;
            const std::size_t count = std::min<std::size_t>(4096u, job.frames - job.copied);
            std::copy_n(engine.laneData(job.lane, 0u) + job.firstFrame + job.copied, count,
                backgroundAudio.get() + job.copied);
            std::copy_n(engine.laneData(job.lane, 1u) + job.firstFrame + job.copied, count,
                backgroundAudio.get() + laneCapacityFrames + job.copied);
            job.copied += count;
            if (job.copied == job.frames) laneJob.store(backgroundRequested, std::memory_order_release);
        }
        // Never snapshot a bank while its notes/curves are being recorded or
        // before referenced archive files exist. Restart stale copies, retaining
        // the newest live state rather than publishing a torn generation.
        auto saveState = persistenceJob.load(std::memory_order_acquire);
        if (saveState == backgroundCopying
            && (persistenceSnapshot->revision != persistentRevision
                || clipRecording || audioRecording() || pendingCaptureSaveMask != 0u)) {
            persistenceJob.store(backgroundIdle, std::memory_order_release);
            saveState = backgroundIdle;
        }
        const auto clock = renderClockSamples.load(std::memory_order_relaxed);
        if (saveState == backgroundIdle && !projectLoadBlocked && !composerOwned.load(std::memory_order_acquire) && (!namingBusy()||namingJob.load()==1) && persistenceSnapshot && maintenanceRequested
            && persistentStateDirty && !clipRecording && !audioRecording()
            && pendingCaptureSaveMask == 0u
            && clock >= saveRetryFrame
            && clock - lastPersistentEditFrame >= static_cast<std::uint64_t>(sampleRate * 0.100f)) {
            captureActiveClip(false);
            auto& job = *persistenceSnapshot;
            job.revision = persistentRevision; job.generation = reservePersistenceGeneration();
            job.chainPlayBank=chainPlayBank;job.chainBank=chainBankIndex; job.tempo = tempoBpm; job.swing = tempoSwing;
            job.quantize = launchQuantize; job.grainLimit = grainVoiceLimit;
            job.active = activeClip; job.chainPosition = chainPosition; job.chainEdit = chainEditSlot;
            if (job.generation != 0u) {
                job.state.capture(*this);
                job.json[0]=0; // No JSON formatting before the worker takes ownership.
                persistenceCopyOffset = 0u;
                persistenceJob.store(backgroundCopying, std::memory_order_release);
                saveState = backgroundCopying;
            } else {saveFailed=true;setError("Background save snapshot could not be serialized");}
        }
        if (saveState == backgroundCopying) {
            static_assert(std::is_trivially_copyable<ClipSlot>::value,
                "background clip snapshots require plain owned value storage");
            // Fixed 16 KiB maximum per render callback, independent of how
            // many clips/points are stored. No allocation, locks or file I/O.
            const std::size_t total=sizeof(clipSlots)+sizeof(chainBanks);
            const bool copyingClips=persistenceCopyOffset<sizeof(clipSlots);
            const std::size_t offset=copyingClips?persistenceCopyOffset:persistenceCopyOffset-sizeof(clipSlots);
            const std::size_t size=copyingClips?sizeof(clipSlots):sizeof(chainBanks);
            const std::size_t count=std::min<std::size_t>(16384u,size-offset);
            auto* destination=copyingClips?reinterpret_cast<char*>(persistenceSnapshot->clips.data()):reinterpret_cast<char*>(persistenceSnapshot->banks.data());
            const auto* source=copyingClips?reinterpret_cast<const char*>(clipSlots.data()):reinterpret_cast<const char*>(chainBanks.data());
            std::memcpy(destination+offset,source+offset,count);persistenceCopyOffset+=count;
            if(persistenceCopyOffset==total)persistenceJob.store(backgroundRequested,std::memory_order_release);
        }
        if(saveFailed && pendingCaptureSaveMask==0u && !persistentStateDirty
            && persistenceJob.load(std::memory_order_acquire)==backgroundIdle)saveFailed=false;
        if (waveTextDirty) rebuildWaveText();
        serviceProjectJob();
        if (recordStartPending && pendingCaptureSaveMask == 0u && !projectLocked()) {
            recordStartPending = false;
            selectedLane = pendingRecordLane;
            startRecording();
        }
    }

    int saveStatus() const
    {
        if(projectLoadBlocked)return 4;
        if(!persistenceEnabled)return 0; // No persistent data directory.
        if(saveFailed || bankSaveFailed || customSaveFailed || !backgroundStarted)return 4;
        if(audioRecording() || clipRecording || bankJob.load(std::memory_order_acquire)==1)return 1;
        if(customDirty||customSaveJob.load(std::memory_order_acquire)!=0||bankJob.load(std::memory_order_acquire)>1 || partCapturePublishing || pendingCaptureSaveMask || persistentStateDirty || recordStartPending
            || persistenceJob.load(std::memory_order_acquire)!=backgroundIdle)return 2;
        return 3; // All referenced audio and the latest metadata are committed.
    }

    bool serviceMaintenance()
    {
        maintenanceRequested = true;
        return pendingCaptureSaveMask == 0u;
    }
