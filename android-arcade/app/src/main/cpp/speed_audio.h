#pragma once

// Average each group of interleaved stereo frames before decimation.
// Keep partial groups across video frames so audio and video stay in sync.
struct SpeedAudio {
    int rate, pending, left, right;
    short pcm[4096];
};

static inline int speedAudioPush(struct SpeedAudio* mix, int rate, int offset, const short* src,
                                 int frames) {
    if (mix->rate != rate) {
        mix->rate = rate;
        mix->pending = mix->left = mix->right = 0;
    }
    for (int i = 0; i < frames; ++i) {
        mix->left += src[2 * i];
        mix->right += src[2 * i + 1];
        if (++mix->pending == rate) {
            mix->pcm[2 * offset] = (short)(mix->left / rate);
            mix->pcm[2 * offset + 1] = (short)(mix->right / rate);
            ++offset;
            mix->pending = mix->left = mix->right = 0;
        }
    }
    return offset;
}
