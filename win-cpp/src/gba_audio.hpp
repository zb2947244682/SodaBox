#pragma once
#include "gba.h"
#include <mmsystem.h>
namespace gba {
// All waveOut buffers live until the device returns them, including during shutdown.
struct Audio {
    struct Block {
        WAVEHDR header{};
        std::array<short, 4096> pcm{};
    };
    HWAVEOUT device{};
    std::array<Block, 6> blocks{};
    bool attempted{}, priming{}, played{};
    unsigned underruns{};
    void silence() {
        if (device) {
            waveOutReset(device);
            for (auto& block : blocks)
                if (block.header.dwFlags & WHDR_PREPARED)
                    waveOutUnprepareHeader(device, &block.header, sizeof(WAVEHDR));
            waveOutClose(device);
            device = nullptr;
        }
        attempted = priming = played = false;
    }
    ~Audio() { silence(); }
    bool submit(const Machine& game, bool linked = false) {
        if (!attempted) {
            attempted = true;
            WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, sampleRate, sampleRate * 4, 4, 16, 0};
            if (waveOutOpen(&device, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
                device = nullptr;
        }
        if (!device)
            return false;
        if (!game.samples)
            return true;
        // Build a small lead at startup and after starvation, without delaying input.
        unsigned queued = 0;
        if (linked) {
            for (auto& block : blocks)
                queued += (block.header.dwFlags & WHDR_INQUEUE) != 0;
            if (!queued && !priming) {
                if (played)
                    ++underruns;
                priming = waveOutPause(device) == MMSYSERR_NOERROR;
            }
        }
        for (auto& block : blocks) {
            auto& head = block.header;
            if (head.dwFlags & WHDR_INQUEUE)
                continue;
            if (head.dwFlags & WHDR_PREPARED)
                if (waveOutUnprepareHeader(device, &head, sizeof head) != MMSYSERR_NOERROR)
                    continue;
            head = {};
            head.lpData = reinterpret_cast<char*>(block.pcm.data());
            head.dwBufferLength = game.samples * 4;
            memcpy(head.lpData, game.audio.data(), head.dwBufferLength);
            if (waveOutPrepareHeader(device, &head, sizeof head) != MMSYSERR_NOERROR ||
                waveOutWrite(device, &head, sizeof head) != MMSYSERR_NOERROR)
                return false;
            if (priming && queued + 1 >= 3) {
                if (waveOutRestart(device) != MMSYSERR_NOERROR)
                    return false;
                priming = false;
            }
            played = true;
            return true;
        }
        return true;
    }
};
} // namespace gba
