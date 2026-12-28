#pragma once
#include <string.h>

// Waveform-similarity overlap-add. Each rate * hop input frames produce one
// hop at the original sample spacing, with one hop of startup latency.
enum { speedHop = 672, speedFade = 288, speedSearch = speedHop - speedFade };
struct SpeedAudio {
    int rate, pending, cursor, ready;
    short input[4 * speedHop], output[2 * speedHop], tail[2 * speedFade];
    short pcm[4096];
};

static inline void speedAudioJoin(struct SpeedAudio* mix) {
    int best = 0;
    if (mix->ready) {
        long long minimum = -1;
        // Use the same alignment for both channels, including anti-phase audio.
        for (int shift = 0; shift <= speedSearch; ++shift) {
            const short* candidate = mix->input + 2 * shift;
            long long error = 0;
            for (int i = 0; i < 2 * speedFade; i += 8) {
                int l = candidate[i] - mix->tail[i], r = candidate[i + 1] - mix->tail[i + 1];
                error += (long long)l * l + (long long)r * r;
                if (minimum >= 0 && error >= minimum)
                    break;
            }
            if (minimum < 0 || error < minimum) {
                minimum = error;
                best = shift;
            }
        }
    }
    const short* src = mix->input + 2 * best;
    memcpy(mix->output, src, sizeof mix->output);
    for (int i = 0; i < 2 * speedFade; ++i) {
        int weight = i / 2 + 1;
        int previous = mix->ready ? mix->tail[i] : 0;
        mix->output[i] = (short)((previous * (speedFade - weight) + src[i] * weight) / speedFade);
    }
    memcpy(mix->tail, src + 2 * speedHop, sizeof mix->tail);
    mix->ready = 1;
}

static inline int speedAudioPush(struct SpeedAudio* mix, int rate, int offset, const short* src,
                                 int frames) {
    if (mix->rate != rate) {
        mix->rate = rate;
        mix->pending = mix->cursor = mix->ready = 0;
    }
    if (rate == 1) {
        memcpy(mix->pcm + 2 * offset, src, frames * 2 * sizeof(short));
        return offset + frames;
    }
    for (int i = 0; i < frames; ++i) {
        // Keep the last two hops of each interval for the alignment search.
        int pos = mix->cursor - (rate - 2) * speedHop;
        if (pos >= 0) {
            mix->input[2 * pos] = src[2 * i];
            mix->input[2 * pos + 1] = src[2 * i + 1];
        }
        ++mix->cursor;
        if (mix->cursor % rate == 0) {
            int index = 2 * mix->pending++;
            mix->pcm[2 * offset] = mix->ready ? mix->output[index] : 0;
            mix->pcm[2 * offset + 1] = mix->ready ? mix->output[index + 1] : 0;
            ++offset;
            if (mix->pending == speedHop) {
                speedAudioJoin(mix);
                mix->cursor = mix->pending = 0;
            }
        }
    }
    return offset;
}
