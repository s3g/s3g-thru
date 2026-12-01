    struct MaterialMap {
        s3g_thru_material::Arrangement arrangement{};
        std::uint64_t revision = 0;
        int clip = -1;
        std::uint64_t project = 0;
        bool finished = false, failed = false;
        s3g_thru_material::Layout layout{};
        std::uint32_t token = 0;
    };
    std::array<MaterialMap, kLaneCount> materialMaps{};
    std::uint32_t materialMapSerial = 0;
    std::uint32_t materialBrowserPads = 0;
    std::uint32_t nextMaterialMapToken()
    {
        materialMapSerial = materialMapSerial < 2147483647u ? materialMapSerial + 1 : 1;
        return materialMapSerial;
    }
    std::array<std::uint32_t, kLaneCount> materialMapTokens() const
    {
        std::array<std::uint32_t, kLaneCount> tokens{};
        for (std::size_t lane = 0; lane < kLaneCount; ++lane)
            if (materialMapAvailable(lane)) tokens[lane] = materialMaps[lane].token;
        return tokens;
    }
    s3g_thru_material::Settings materialSettings{};
    std::array<MaterialLaneProgram, kLaneCount> materialPrograms{};
    std::bitset<kLockParameterCount> materialAutomatedParameters;
    struct MaterialTouch { std::uint64_t age = 0; float pressure = 0; };
    std::array<MaterialTouch, s3g_thru_material::cellCount> materialTouches{};
    std::uint64_t materialTouchAge = 0;
    std::array<std::uint32_t, kLaneCount> materialClipPads{};
    int materialLastPad = -1;
    int materialLastLane = -1;

    bool materialMapMatchesSource(std::size_t lane) const
    {
        const auto& map = materialMaps[lane];
        return map.finished && map.clip == activeClip && map.project == projectSerial
            && map.revision == wavesetSourceRevisions[lane];
    }

    bool materialMapCurrent(std::size_t lane) const
    {
        return materialMapMatchesSource(lane)
            && materialMaps[lane].layout == materialPrograms[lane].layout;
    }

    bool materialMapAvailable(std::size_t lane) const
    {
        return materialMode && engine.laneLoaded(lane) && materialMapMatchesSource(lane)
            && !((recordingLaneMask | pendingClearMask | pendingClipSourceMask) & (1u << lane));
    }

    void retireUnmappedMaterialPads(std::size_t lane,
                                   const s3g_thru_material::Arrangement& next)
    {
        if (lane != selectedLane || !materialMapAvailable(lane)) return;
        const auto& previous = materialMaps[lane].arrangement;
        // Keep the old slice for any release or overlapping tail that still
        // needs to render after the grid changes. The corpus shares its indices.
        for (auto& voice : voices) {
            auto& source = voice.material;
            auto& cursor = source.cursor;
            if (voice.active && source.lane == int(lane) && source.clip == activeClip
                && source.project == projectSerial && source.revision == wavesetSourceRevisions[lane]
                && cursor.slice < 0 && cursor.focus >= 0 && previous.grid[cursor.focus].occupied())
                cursor.select(previous, 0);
        }
        for (int pad = 0; pad < 32; ++pad) {
            const int cell = s3g_thru_material::gridIndex(pad);
            if (!previous.grid[cell].occupied() || next.grid[cell].occupied()) continue;
            if (latchedPadNotes[pad] >= 0) releaseLatchedPad(pad, true);
            else releaseMaterialPadGate(pad);
        }
        if (materialLastLane == int(lane) && materialLastPad >= 0
            && !next.grid[materialLastPad].occupied()) clearMaterialSelection();
    }

    bool materialSourceReady(std::size_t lane) const
    {
        const auto bit = 1u << lane;
        return engine.laneLoaded(lane)
            && !(recordingLaneMask & bit) && !(pendingClearMask & bit)
            && !(pendingClipSourceMask & bit) && !materialMapCurrent(lane);
    }

    void clearMaterialSelection()
    {
        materialLastPad = materialLastLane = -1;
    }

    static bool materialEngineSupported(Engine::PlaybackAlgorithm algorithm)
    {
        using A = Engine::PlaybackAlgorithm;
        return algorithm == A::sample || algorithm == A::grains
            || algorithm == A::longGrains || algorithm == A::pulsar
            || algorithm == A::texture || algorithm == A::cutups
            || algorithm == A::glitch || algorithm == A::wavesets;
    }

    void configureMaterialEngine()
    {
        if (!materialMode || materialEngineSupported(controls.algorithm)) return;
        controls.algorithm = Engine::PlaybackAlgorithm::sample;
        controls.sampleMode = materialSettings.play ? Engine::SampleMode::loop : Engine::SampleMode::forward;
        controls.locus = .5f;
        controls.field = 1.f;
    }

    static constexpr bool materialLaneLock(std::size_t index)
    {
        using P = LockParameter;
        const auto p = static_cast<P>(index);
        return p <= P::speed || p == P::algorithm || p == P::join
            || p == P::lanesStretch || p == P::stretchRatio
            || (p >= P::grainMode && p <= P::cutupsMode)
            || (p >= P::grainSpray && p <= P::cutLevelVariation)
            || p == P::sampleMode
            || (p >= P::glitchMode && p <= P::glitchSeed)
            || (p >= P::longGrainMode && p <= P::longGrainAdvance)
            || (p >= P::wavesetGroup && p <= P::wavesetDetail)
            || (p >= P::textureMode && p <= P::textureSeed)
            || (p >= P::pulsarRate && p <= P::pulsarKeytrack);
    }

    static const auto& materialLaneLocks()
    {
        static constexpr auto list = [] {
            std::array<std::size_t, kLockParameterCount> indices{};
            std::size_t count = 0;
            for (std::size_t i = 0; i < kLockParameterCount; ++i)
                if (materialLaneLock(i)) indices[count++] = i;
            return std::make_pair(indices, count);
        }();
        return list;
    }

    MaterialLaneProgram captureMaterialProgram() const
    {
        MaterialLaneProgram program{};
        const auto& [indices, count] = materialLaneLocks();
        for (std::size_t i = 0; i < count; ++i) {
            const auto p = indices[i];
            program.values[p] = lockedValue(controls, outputGain, p);
        }
        if (!materialEngineSupported(controls.algorithm))
            program.values[static_cast<std::size_t>(LockParameter::algorithm)] =
                static_cast<float>(Engine::PlaybackAlgorithm::sample);
        program.spread = materialSettings.spread;
        program.pan = materialPrograms[selectedLane].pan;
        program.layout = materialPrograms[selectedLane].layout;
        program.initialized = true;
        return program;
    }

    static void applyMaterialProgram(Engine::Controls& target, const MaterialLaneProgram& program,
                                     const std::bitset<kLockParameterCount>* automation = nullptr)
    {
        float unusedGain = 1.0f;
        const auto& [indices, count] = materialLaneLocks();
        for (std::size_t i = 0; i < count; ++i) {
            const auto p = indices[i];
            // Preserve the existing clip-wide automation for older clips and
            // recorded gestures. Lane programs provide each curve's defaults.
            if (!automation || !automation->test(p))
                applyLockedValue(target, unusedGain, p, program.values[p]);
        }
    }

    void restoreMaterialProgram()
    {
        if (!materialMode) return;
        configureMaterialEngine();
        if (std::any_of(materialPrograms.begin(), materialPrograms.end(),
                        [](const auto& program) { return !program.initialized; })) {
            auto fallback = captureMaterialProgram();
            fallback.pan = 0.0f;
            fallback.layout = {};
            for (auto& program : materialPrograms)
                if (!program.initialized) program = fallback;
        }
        const auto& program = materialPrograms[selectedLane];
        applyMaterialProgram(controls, program);
        materialSettings.spread = program.spread;
    }

    void selectMaterialLane(std::size_t lane)
    {
        if (lane == selectedLane || audioRecording()) return;
        releaseMaterialVoices();
        materialPrograms[selectedLane] = captureMaterialProgram();
        selectedLane = lane;
        restoreMaterialProgram();
        markPersistentStateDirty();
    }

    float voicePanTarget(const PlaybackVoice& voice) const
    {
        return voice.entryVariation.pan + (voice.material.lane >= 0
            ? materialPrograms[static_cast<std::size_t>(voice.material.lane)].pan : 0.0f);
    }

    bool allowAlgorithmChange(Engine::PlaybackAlgorithm algorithm)
    {
        if (!materialMode) return true;
        if (!materialEngineSupported(algorithm)) return false;
        if (controls.algorithm != algorithm) releaseMaterialVoices();
        return true;
    }

    bool materialLegatoEnabled() const
    {
        return controls.algorithm != Engine::PlaybackAlgorithm::sample
            || controls.sampleMode == Engine::SampleMode::loop;
    }

    PlaybackVoice* heldMaterialLegato()
    {
        for (auto& voice : voices)
            if (voice.active && voice.held && !voice.clipOwned && voice.material.lane >= 0 && voice.material.legato)
                return &voice;
        return nullptr;
    }

    void captureHeldMaterial()
    {
        if (auto* voice = heldMaterialLegato()) {
            std::array<int, s3g_thru_material::cellCount> ordered{};
            std::size_t count = 0;
            for (int cell = 0; cell < int(materialTouches.size()); ++cell)
                if (materialTouches[cell].age) ordered[count++] = cell;
            std::sort(ordered.begin(), ordered.begin()+count, [&](int a,int b) {
                return materialTouches[a].age < materialTouches[b].age;
            });
            for (std::size_t i = 0; i < count; ++i) {
                const auto cell = ordered[i];
                captureClipNoteOn(voice->note, voice->velocity, s3g_thru_material::gridIndex(cell),
                    0, voice->material.lane, true, materialTouches[cell].pressure);
            }
        }
        for (const auto& voice : voices)
            if (voice.active && voice.held && !voice.clipOwned && voice.material.lane >= 0 && !voice.material.legato)
                captureClipNoteOn(voice.note, voice.velocity, voice.sourcePad, 0, voice.material.lane);
    }

    bool materialMapsReadyForPlayback() const
    {
        if (pendingClipSourceMask || sampleLoadBusy()) return false;
        for (std::size_t lane = 0; lane < kLaneCount; ++lane)
            if (engine.laneLoaded(lane) && !materialMapCurrent(lane)) return false;
        return true;
    }

    void clearMaterialTouches()
    {
        for (int cell = 0; cell < int(materialTouches.size()); ++cell) {
            if (!materialTouches[cell].age) continue;
            const auto pad = s3g_thru_material::gridIndex(cell);
            captureClipNoteOff(settingsForPart(0).root, pad);
            padMappedNotes[pad] = latchedPadNotes[pad] = -1;
            latchedPadDeadlines[pad] = 0;
        }
        materialTouches = {};
    }

    void releaseMaterialVoices()
    {
        materialBrowserPads = 0;
        clearMaterialTouches();
        for (auto& voice : voices) {
            if (!voice.active || voice.clipOwned || voice.material.lane < 0 || !voice.held) continue;
            captureClipNoteOff(voice.note, voice.sourcePad);
            voice.held = false;
            beginVoiceRelease(voice);
            clearPadMappingForVoice(voice);
            if (voice.sourcePad >= 0) heldKeys[0][128 + voice.sourcePad] = {};
        }
        updateActiveNote();
    }

    bool materialPadOn(int pad, int velocity, bool browser = false)
    {
        if (!materialMode || pad < 0 || pad >= 32) return false;
        const auto bit = std::uint32_t{1} << pad;
        if (!browser) materialBrowserPads &= ~bit;
        ignorePadRelease[pad] = false;
        if (!browser && shiftHeld && latchedPadNotes[pad] >= 0) {
            releaseLatchedPad(pad, true);
            return true;
        }
        if (sampleLoadBusy() || clipPreparationInFlight()
            || !materialMapAvailable(selectedLane)) return true;
        const int cell = s3g_thru_material::gridIndex(pad);
        if (!materialMaps[selectedLane].arrangement.grid[cell].occupied()) return true;
        configureMaterialEngine();
        const int note = settingsForPart(0).root;
        const bool legato = materialLegatoEnabled();
        auto* voice = heldMaterialLegato();
        if (voice && (!legato || voice->material.lane != int(selectedLane)
                || voice->material.revision != wavesetSourceRevisions[selectedLane]
                || voice->assignedAlgorithm != int(controls.algorithm))) {
            releaseMaterialVoices();
            voice = nullptr;
        }
        captureClipNoteOff(note, pad);
        if (legato) {
            if (!voice) clearMaterialTouches();
            materialTouches[cell] = {++materialTouchAge, 0};
        }
        materialLastPad = cell;
        materialLastLane = int(selectedLane);
        if (voice) {
            voice->material.cursor.focus = cell;
            voice->material.cursor.pressure = 0;
        } else {
            padMappedNotes[pad] = note;
            noteOn(note, velocity, pad, cell);
        }
        if (browser) materialBrowserPads |= bit;
        else if (shiftHeld) {
            latchedPadNotes[pad] = note;
            armPadHoldDeadline(pad, renderClockSamples.load(std::memory_order_relaxed));
        }
        captureClipNoteOn(note, velocity, pad, 0, int(selectedLane), legato);
        return true;
    }

    bool releaseMaterialPadGate(int pad)
    {
        if (!materialMode || pad < 0 || pad >= 32) return false;
        const int cell = s3g_thru_material::gridIndex(pad);
        materialBrowserPads &= ~(std::uint32_t{1} << pad);
        const int note = padMappedNotes[pad];
        if (materialTouches[cell].age || note >= 0)
            captureClipNoteOff(settingsForPart(0).root, pad);
        padMappedNotes[pad] = -1;
        if (materialTouches[cell].age) {
            materialTouches[cell] = {};
            if (auto* voice = heldMaterialLegato()) {
                if (voice->material.cursor.focus != cell) return true;
                int previous = -1;
                for (int i = 0; i < int(materialTouches.size()); ++i)
                    if (materialTouches[i].age && (previous < 0 || materialTouches[i].age > materialTouches[previous].age))
                        previous = i;
                if (previous < 0) noteOff(voice->note, voice->sourcePad);
                else {
                    voice->material.cursor.focus = materialLastPad = previous;
                    voice->material.cursor.pressure = materialTouches[previous].pressure;
                }
                return true;
            }
        }
        if (note >= 0) noteOff(note, pad);
        return true;
    }

    bool materialPadOff(int pad)
    {
        if (!materialMode || pad < 0 || pad >= 32) return false;
        if (ignorePadRelease[pad]) {
            ignorePadRelease[pad] = false;
            return true;
        }
        if (latchedPadNotes[pad] >= 0 || (materialBrowserPads & (std::uint32_t{1} << pad))) return true;
        return releaseMaterialPadGate(pad);
    }

    bool useBrowserMaterialPad(int lane, int pad, int velocity, bool on, std::uint32_t token)
    {
        if (!materialMode || lane != int(selectedLane)) return false;
        const auto bit = std::uint32_t{1} << pad;
        if (!on) {
            if (materialBrowserPads & bit) releaseMaterialPadGate(pad);
            return true;
        }
        if (!materialMapAvailable(lane) || !token || materialMaps[lane].token != token
            || sampleLoadBusy() || clipPreparationInFlight()) return false;
        const int cell = s3g_thru_material::gridIndex(pad);
        if (!materialMaps[lane].arrangement.grid[cell].occupied()) return false;
        if (materialBrowserPads & bit) return true;
        if (latchedPadNotes[pad] >= 0 || padMappedNotes[pad] >= 0 || materialTouches[cell].age) return false;
        materialPadOn(pad, velocity, true);
        return (materialBrowserPads & bit) != 0;
    }

    bool materialPadPressure(int pad, int value)
    {
        if (!materialMode || pad < 0 || pad >= 32) return false;
        const int cell = s3g_thru_material::gridIndex(pad);
        auto& touch = materialTouches[cell];
        if (!touch.age || (value == 0 && latchedPadNotes[pad] >= 0)) return true;
        touch.pressure = clampValue(value / 127.f, 0.f, 1.f);
        captureClipPoint(ClipPointType::pressure, 0, pad, touch.pressure);
        if (auto* voice = heldMaterialLegato())
            if (voice->material.cursor.focus == cell) voice->material.cursor.pressure = touch.pressure;
        return true;
    }

    int formatMaterialPads(char* buffer, int capacity) const
    {
        if (!materialMode) return std::snprintf(buffer, capacity, "-1,0,0,0");
        std::uint32_t latched = 0;
        for (int pad = 0; pad < int(latchedPadNotes.size()); ++pad)
            if (latchedPadNotes[pad] >= 0) latched |= std::uint32_t{1} << pad;
        const auto playing = clipPlaying && !clipNeedsStart ? materialClipPads[selectedLane] : 0u;
        std::uint32_t occupied = 0, filled = 0;
        if (materialMapAvailable(selectedLane)) {
            const auto& map = materialMaps[selectedLane].arrangement;
            for (std::size_t cell = 0; cell < map.grid.size(); ++cell)
                if (map.grid[cell].occupied()) occupied |= std::uint32_t{1} << cell;
            filled = map.filled;
        }
        return std::snprintf(buffer, capacity, "%d,%zu,%u,%u,%u,%u", activeClip, selectedLane + 1,
                             unsigned(latched), unsigned(playing), unsigned(occupied), unsigned(filled));
    }

    bool setMaterialParameter(const char* key, const char* value)
    {
        if (!std::strcmp(key, "material_layout")) {
            int clipIndex = -1;
            unsigned lane = 0, order = 0, fill = 0;
            char trailing = 0;
            if (std::sscanf(value, "%d,%u,%u,%u%c", &clipIndex, &lane, &order, &fill, &trailing) != 4
                || clipIndex != activeClip || lane != selectedLane + 1 || !s3g_thru_material::validLayout(order, fill)
                || !materialMode || projectLocked() || sampleLoadBusy() || clipPreparationInFlight()
                || patternBusy() || clipPlaying || clipRecording || audioRecording()) return true;
            auto& program = materialPrograms[selectedLane];
            const s3g_thru_material::Layout next{
                s3g_thru_material::Order(order), s3g_thru_material::Fill(fill)};
            if (program.layout == next) return true;
            program.layout = next;
            if (auto* clip = activeClipSlot())
                clip->materialPrograms[selectedLane] = captureMaterialProgram();
            markPersistentStateDirty();
            return true;
        }
        if (std::strcmp(key, "material_spread")) return false;
        if (!materialMode || projectLocked()) return true;
        const int spread = parseInteger(value, materialSettings.spread);
        if (spread < 0 || spread > 100 || spread == materialSettings.spread) return true;
        materialSettings.spread = spread;
        if (auto* clip = activeClipSlot()) clip->materialSettings = materialSettings;
        markPersistentStateDirty();
        return true;
    }

    void applyMaterialVoice(const PlaybackVoice& voice, Engine::Controls& c) const
    {
        if (voice.material.lane < 0) return;
        c.sampleLane = float(voice.material.lane);
        c.sourceMotion.v[8] = 0;
        c.stackFirstLane = c.stackLastLane = c.manualLane = c.sampleLane;
        c.laneScanPaused = true;
        c.lanePhaseOverride = false;
        c.performanceLaneFixed = -1;
        c.performanceLaneAmount = 0;
        c.noteStartOffset = 0;
    }

    bool attachMaterialSource(s3g_thru_material::VoiceSource& source, Engine::Controls& c, bool advance)
    {
        if (source.lane < 0) return true;
        const auto lane = std::size_t(source.lane);
        if (lane >= kLaneCount || source.clip != activeClip || source.project != projectSerial
            || source.revision != wavesetSourceRevisions[lane] || !materialMapAvailable(lane)) return false;
        const auto& map = materialMaps[lane].arrangement;
        const auto& cursor = source.cursor;
        if (cursor.slice >= int(map.count)) return false;
        const bool focusAvailable = cursor.focus >= 0 && map.grid[cursor.focus].occupied();
        if (cursor.slice < 0 && !focusAvailable) return false;
        const auto& program = materialPrograms[lane];
        const int spread = lane == selectedLane || !program.initialized ? materialSettings.spread : program.spread;
        c.materialSource = {&map, &source.cursor, spread, advance && focusAvailable};
        return true;
    }

    int formatMaterialState(char* buffer, int capacity) const
    {
        const auto lane = selectedLane;
        const auto& map = materialMaps[lane];
        const auto& arrangement = map.arrangement;
        const bool ready = materialMapAvailable(lane);
        const bool loaded = materialMode && engine.laneLoaded(lane);
        int selected = ready && materialLastLane == static_cast<int>(lane)
            ? materialLastPad : -1;
        int count = 0;
        if (ready) for (const auto& cell : arrangement.grid) count += cell.occupied();
        if (selected >= 0 && !arrangement.grid[selected].occupied()) selected = -1;
        int at = 0;
        const auto append = [&](const char* fmt, auto... values) {
            if (at < 0 || at >= capacity) return;
            const int n = std::snprintf(buffer + at, capacity - at, fmt, values...);
            at = n < 0 || n >= capacity - at ? -1 : at + n;
        };
        const PlaybackVoice* display = nullptr;
        if (ready) for (const auto& voice : voices) {
            const auto& source = voice.material;
            if (!voice.active || voice.stealPending || source.lane != int(lane)
                || source.clip != activeClip || source.project != projectSerial
                || source.revision != map.revision || source.cursor.slice < 0
                || source.cursor.slice >= int(arrangement.count)
                || source.cursor.selectedFocus < 0
                || !arrangement.grid[source.cursor.selectedFocus].occupied()) continue;
            if (!display || voice.age > display->age) display = &voice;
        }
        using A = Engine::PlaybackAlgorithm;
        const auto algorithm = materialEngineSupported(controls.algorithm) ? controls.algorithm : A::sample;
        append("{\"v\":1,\"clip\":%d,\"lane\":%zu,\"state\":%d,\"selected\":%d,\"count\":%d,"
               "\"corpus\":%d,\"spread\":%d,\"algorithm\":%d,\"focus\":%d,\"slice\":",
               activeClip, lane + 1, ready ? (map.failed ? 3 : 2) : loaded ? 1 : 0, selected, count,
               ready ? arrangement.count : 0, materialSettings.spread, int(algorithm),
               display ? display->material.cursor.selectedFocus : -1);
        if (display) {
            const auto cell = arrangement.slices[display->material.cursor.slice];
            append("[%.8g,%.8g]", double(cell.start), double(cell.end));
        } else append("%s", "null");
        const int waveformSlice = display ? display->material.cursor.slice
            : selected >= 0 ? arrangement.neighbors[selected][0] : -1;
        if (waveformSlice >= 0 && waveformSlice < int(arrangement.count)) {
            std::array<char, 2 * s3g_thru_material::waveformBins + 1> text{};
            constexpr char hex[] = "0123456789abcdef";
            const auto& wave = arrangement.waveforms[waveformSlice];
            for (std::size_t bin = 0; bin < wave.size(); ++bin) {
                text[2 * bin] = hex[wave[bin] >> 4];
                text[2 * bin + 1] = hex[wave[bin] & 15];
            }
            append(",\"wave\":\"%s\"", text.data());
        }
        append(",\"filled\":%u,\"cells\":[", unsigned(ready ? arrangement.filled : 0));
        if (ready) for (std::size_t i = 0; i < arrangement.grid.size(); ++i) {
            const auto& cell = arrangement.grid[i];
            if (i) append("%s", ",");
            if (!cell.occupied()) append("%s", "null");
            else append("[%.8g,%.8g]", double(cell.start), double(cell.end));
        }
        append("%s", "]}");
        if (at < 0 && capacity > 0) buffer[0] = 0;
        return at;
    }

    static bool writeMaterialModes(std::FILE* file, const std::array<ClipSlot, kClipSlotCount>& clips)
    {
        if (!writeU32(file, 0x3154414du)) return false; // MAT1
        for (const auto& clip : clips)
            if (!writeU32(file, clip.materialMode ? 1 : 0)) return false;
        return true;
    }

    static bool readMaterialModes(std::FILE* file, std::array<ClipSlot, kClipSlotCount>& clips)
    {
        std::uint32_t magic = 0;
        if (!readU32(file, magic) || magic != 0x3154414du) return false;
        for (auto& clip : clips) {
            std::uint32_t enabled = 0;
            if (!readU32(file, enabled) || enabled > 1) return false;
            if (enabled && (clip.splitEnabled || clip.layers.active || clip.sequence.active || clip.bankMode))
                return false;
            clip.materialMode = enabled != 0;
        }
        return true;
    }

    static bool writeMaterialSettings(std::FILE* file, const std::array<ClipSlot, kClipSlotCount>& clips)
    {
        if (!writeU32(file, 0x31574c46u)) return false; // FLW1
        for (const auto& clip : clips) {
            const auto& s = clip.materialSettings;
            if (!s3g_thru_material::valid(s) || !writeU32(file, s.play) || !writeU32(file, s.rate)
                || !writeU32(file, s.spread) || !writeU32(file, s.join)) return false;
        }
        return true;
    }

    static constexpr std::uint32_t materialProgramMagic = 0x3152504du; // MPR1

    static bool writeMaterialPrograms(std::FILE* file, const std::array<ClipSlot, kClipSlotCount>& clips)
    {
        const long start = std::ftell(file);
        if (start < 0 || !writeU32(file, materialProgramMagic)) return false;
        const auto& [indices, count] = materialLaneLocks();
        for (const auto& clip : clips) for (const auto& program : clip.materialPrograms) {
            if (!writeU32(file, program.initialized ? 1u : 0u)) return false;
            if (!program.initialized) continue;
            if (!writeU32(file, program.spread) || !writeF32(file, program.pan)
                || !writeU32(file, unsigned(program.layout.order))
                || !writeU32(file, unsigned(program.layout.fill))
                || !writeU32(file, count)) return false;
            for (std::size_t i = 0; i < count; ++i)
                if (!writeU32(file, indices[i]) || !writeF32(file, program.values[indices[i]])) return false;
        }
        const long end = std::ftell(file);
        return end >= start && writeU32(file, static_cast<std::uint32_t>(end - start));
    }

    static bool readMaterialPrograms(std::FILE* file, std::array<ClipSlot, kClipSlotCount>& clips,
                                     unsigned version)
    {
        const long start = std::ftell(file);
        std::uint32_t magic = 0;
        if (start < 0 || !readU32(file, magic) || magic != materialProgramMagic) return false;
        for (auto& clip : clips) for (auto& program : clip.materialPrograms) {
            std::uint32_t initialized = 0, spread = 0;
            if (!readU32(file, initialized) || initialized > 1u) return false;
            if (!initialized) continue;
            std::uint32_t count = 0, order = 0, fill = 0;
            if (!readU32(file, spread) || spread > 100u
                || (version >= 72 && (!readF32(file, program.pan) || program.pan < -1.0f || program.pan > 1.0f))
                || (version >= 73 && (!readU32(file, order) || !readU32(file, fill)
                    || !s3g_thru_material::validLayout(order, fill)))
                || !readU32(file, count)
                || count > kLockParameterCount) return false;
            program.initialized = true;
            program.spread = static_cast<int>(spread);
            program.layout = {s3g_thru_material::Order(order), s3g_thru_material::Fill(fill)};
            program.values = clip.baseValues;
            int previous = -1;
            for (std::size_t i = 0; i < count; ++i) {
                std::uint32_t parameter = 0;
                if (!readU32(file, parameter) || parameter >= kLockParameterCount
                    || static_cast<int>(parameter) <= previous || !materialLaneLock(parameter)
                    || !readF32(file, program.values[parameter])) return false;
                previous = static_cast<int>(parameter);
            }
            const float algorithm = program.values[static_cast<std::size_t>(LockParameter::algorithm)];
            if (algorithm < 0 || algorithm >= Engine::kPlaybackAlgorithmCount
                || algorithm != std::floor(algorithm)
                || !materialEngineSupported(static_cast<Engine::PlaybackAlgorithm>(int(algorithm)))) return false;
        }
        const long end = std::ftell(file);
        std::uint32_t bytes = 0;
        return end >= start && readU32(file, bytes) && bytes == static_cast<std::uint32_t>(end - start);
    }

    static bool readMaterialSettings(std::FILE* file, std::array<ClipSlot, kClipSlotCount>& clips)
    {
        std::uint32_t magic = 0;
        if (!readU32(file, magic) || magic != 0x31574c46u) return false;
        for (auto& clip : clips) {
            std::array<std::uint32_t, 4> raw{};
            for (auto& field : raw) if (!readU32(file, field) || field > 100) return false;
            const s3g_thru_material::Settings s {int(raw[0]), int(raw[1]), int(raw[2]), int(raw[3])};
            if (!s3g_thru_material::valid(s)) return false;
            clip.materialSettings = s;
        }
        return true;
    }
