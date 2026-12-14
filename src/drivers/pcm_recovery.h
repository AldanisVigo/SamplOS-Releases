// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <alsa/asoundlib.h>
#include <cerrno>

// Avoid snd_pcm_recover's potentially unbounded suspend/resume loop.
inline int restart_pcm(snd_pcm_t* pcm, int error, snd_pcm_stream_t direction) {
    if (error != -EPIPE && error != -ESTRPIPE) return error;
    const int prepared = snd_pcm_prepare(pcm);
    return prepared >= 0 && direction == SND_PCM_STREAM_CAPTURE ? snd_pcm_start(pcm) : prepared;
}
