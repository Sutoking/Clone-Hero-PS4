// Use the same WAV reader and mixer as the console, with disposable fixtures.
#define DR_WAV_NO_WCHAR
#define DR_WAV_IMPLEMENTATION
#include "../miss_wav.h"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace miss;
static std::string folder;
static int load(int index, short* stereo, int capacity) {
    return readWav(folder, index, stereo, capacity);
}

static void writeClip(int index, int frames, unsigned channels = 2,
                      unsigned hz = rate, bool silence = false) {
    drwav wav;
    drwav_data_format fmt{drwav_container_riff, DR_WAVE_FORMAT_PCM, channels, hz, 16};
    const auto path = folder + "/" + std::to_string(index + 1) + ".wav";
    assert(drwav_init_file_write(&wav, path.c_str(), &fmt, nullptr));
    std::vector<short> samples(frames * channels);
    if (!silence) {
        // Hard panning reveals interleaving, stereo balance and stale data errors.
        for (int i = 1; i < frames-1; ++i)
            samples[channels*i + (index % channels)] = i % 48 < 24 ? 8000 : -8000;
    }
    assert(drwav_write_pcm_frames(&wav, frames, samples.data()) == unsigned(frames));
    assert(drwav_uninit(&wav) == DRWAV_SUCCESS);
}

int main(int argc, char** argv) {
    assert(argc == 2);
    folder = argv[1];
    static GuitarSound fx;
    constexpr int frames = rate * minCooldown / 1000;
    std::vector<short> audio(2*frames);
    for (int i = 0; i < voiceCount-1; ++i) writeClip(i, i ? 13200 : 4800);
    assert(!fx.init(1, load)); // missing last clip invalidates the entire set
    for (int i = 0; i < voiceCount; ++i) {
        std::fill(audio.begin(), audio.end(), 0);
        fx.start(65, true);
        fx.mix(audio.data(), frames);
        for (int j = 0; j < frames; ++j) assert(audio[2*j] == audio[2*j+1]);
    }

    writeClip(5, 4799);
    assert(!load(5, audio.data(), 13200));
    writeClip(5, 13201);
    assert(!load(5, audio.data(), 13200));
    writeClip(5, 6000, 1);
    assert(!load(5, audio.data(), 13200));
    writeClip(5, 6000, 2, 44100);
    assert(!load(5, audio.data(), 13200));
    writeClip(5, 6000, 2, rate, true);
    assert(!fx.init(2, load));
    writeClip(5, 13200);
    assert(fx.init(3, load));
    for (int i = 0; i < 4*voiceCount; ++i) {
        std::fill(audio.begin(), audio.end(), 0);
        fx.start(defaultVolume, true);
        assert(fx.active());
        const int pan = fx.voice() % 2;
        for (int pos = 0; pos < frames; pos += 512)
            fx.mix(audio.data()+2*pos, std::min(512, frames-pos));
        assert(!fx.active() && !audio.front() && !audio.back());
        int peak = 0;
        for (int j = 0; j < frames; ++j) {
            assert(!audio[2*j+1-pan]);
            peak = std::max(peak, std::abs(int(audio[2*j+pan])));
        }
        assert(peak > 4000 && peak < 6000);
    }
    puts("PASS   stereo WAVs, clip length limits, channel isolation, cooldown and whole-bank fallback");
}
