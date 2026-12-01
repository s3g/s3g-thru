#pragma once
#include "thru_sample_analysis.h"
namespace s3g_thru_synth {
struct Audio;
}
namespace s3g_thru_build {
bool render(const s3g_thru_synth::Recipe &, const char *input,
            const char *target, float rate, s3g_thru_synth::Audio &,
            const Cancel &, const Progress &, std::string &error);
bool materialFolder(const char *path, float rate, std::size_t capacity,
                    s3g_thru_synth::SourceAudio &, const Cancel &, std::string &error);
}
