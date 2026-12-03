#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace s3g_thru_bore {
enum Field {
    reed, tube, loss, air, bell, drive, glide, width, jetMix,
    spectralMix, freeze, blur, breathBend, rollDepth, elevationDepth, yawDepth, spectralTilt,
    pitchTrack, partialDrift, frozenAir, memoryMorph, octave
};
inline constexpr int legacyFields=8, jetFields=9, spectralFields=17, memoryFields=21, fields=22;
inline constexpr int controlOffset=736, midiOffset=5400;
inline constexpr std::array<const char*, fields> keys{
    "bore_reed", "bore_tube", "bore_loss", "bore_air",
    "bore_bell", "bore_drive", "bore_glide", "bore_width", "bore_jet_mix",
    "bore_spectral_mix", "bore_spectral_freeze", "bore_spectral_blur", "bore_breath_bend",
    "bore_roll_depth", "bore_elevation_depth", "bore_yaw_depth", "bore_spectral_tilt",
    "bore_pitch_track", "bore_partial_drift", "bore_frozen_air", "bore_memory_morph", "bore_octave"};
inline constexpr std::array<float,fields> low{0,0,0,0,0,0,0,0,0,0,0,0,-24,0,0,0,-100,0,0,0,0,-2};
inline constexpr std::array<float,fields> high{100,100,100,100,100,100,240,100,100,100,100,100,24,100,100,100,100,100,100,100,100,2};
inline constexpr bool discrete(int field) {return field==octave;}

struct Patch {
    std::array<float, fields> v{48,48,26,18,0,45,12,25,0,92,100,62,12,75,85,80,0,25,55,40,85};
};
struct Program {
    std::array<Patch,4> patches{{
        {},
        {{70,77,28,12,0,52,9,32,0,92,100,45,12,75,85,80,26,0,38,30,85}},
        {{32,58,45,65,5,38,20,48,0,94,100,82,12,75,85,80,0,40,70,58,85}},
        {{82,36,14,32,18,79,25,58,0,88,70,70,12,75,85,80,-25,70,52,54,85}},
    }};
};

inline int storedFields(int count) {
    return count==legacyFields || count==jetFields || count==spectralFields || count==memoryFields || count==fields ? count : 0;
}
inline void fillUnstoredFields(Patch& patch,int count) {
    if(count<spectralFields)patch.v[spectralMix]=patch.v[breathBend]=0;
    if(count<fields)patch.v[octave]=0;
    if(count<memoryFields) {
        patch.v[pitchTrack]=100;
        patch.v[partialDrift]=patch.v[frozenAir]=patch.v[memoryMorph]=0;
    }
}
inline int index(const char* key) {
    if(std::strncmp(key,"bore_",5))return -1;
    for(int field=0;field<fields;++field)
        if(!std::strcmp(key,keys[field]))return field;
    return -1;
}
inline bool set(Patch& patch,int field,float value) {
    if(field<0||field>=fields||!std::isfinite(value))return false;
    if(discrete(field))value=std::round(value);
    patch.v[field]=std::clamp(value,low[field],high[field]);
    return true;
}

enum GestureField {breath, roll, tilt, yaw, closure, gestureFields};
using Gesture=std::array<float,gestureFields>;
inline constexpr Gesture neutral{.66f,.5f,.5f,.5f,0.f};
}
