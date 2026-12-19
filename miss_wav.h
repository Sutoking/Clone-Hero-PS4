#pragma once
#include "miss_audio.h"
#ifndef dr_wav_h
#include "dr_wav.h"
#endif

namespace miss {
// The package builder validates the same layout. Reject a missing,
// truncated or incompatible clip before handing it to the mixer.
inline int readWav(const std::string& folder, int index, short* stereo, int capacity) {
    const std::string path = folder + "/" + std::to_string(index + 1) + ".wav";
    drwav wav;
    if (!drwav_init_file(&wav, path.c_str(), nullptr)) return 0;
    const auto frames = wav.totalPCMFrameCount;
    const bool ok = wav.translatedFormatTag == DR_WAVE_FORMAT_PCM &&
        wav.channels == 2 && wav.bitsPerSample == 16 && wav.sampleRate == rate &&
        frames >= rate / 10 && frames <= drwav_uint64(capacity) &&
        drwav_read_pcm_frames_s16(&wav, frames, stereo) == frames;
    drwav_uninit(&wav);
    return ok ? int(frames) : 0;
}
} // namespace miss
