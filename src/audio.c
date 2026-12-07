#define MINIAUDIO_IMPLEMENTATION
// disabling unused features to keep binary tiny and dependency-free
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include "../vendor/miniaudio.h"

#include "audio.h"

#include <stdlib.h>
#include <string.h>

struct AudioEngine {
    ma_engine engine;
    ma_sound sound;
    bool engine_ready;
    bool sound_loaded;
    float volume;
};

AudioEngine *audio_create(void) {
    AudioEngine *eng = (AudioEngine *)calloc(1, sizeof(AudioEngine));
    if (!eng) return NULL;

    eng->volume = 0.85f;
    ma_engine_config cfg = ma_engine_config_init();
    if (ma_engine_init(&cfg, &eng->engine) != MA_SUCCESS) {
        free(eng);
        return NULL;
    }

    eng->engine_ready = true;
    ma_engine_set_volume(&eng->engine, eng->volume);
    return eng;
}

void audio_destroy(AudioEngine *eng) {
    if (!eng) return;
    if (eng->sound_loaded) {
        ma_sound_uninit(&eng->sound);
        eng->sound_loaded = false;
    }
    if (eng->engine_ready) {
        ma_engine_uninit(&eng->engine);
        eng->engine_ready = false;
    }
    free(eng);
}

bool audio_play_file(AudioEngine *eng, const char *filepath) {
    if (!eng || !eng->engine_ready || !filepath || !filepath[0]) return false;

    if (eng->sound_loaded) {
        ma_sound_uninit(&eng->sound);
        eng->sound_loaded = false;
    }

    ma_uint32 flags = MA_SOUND_FLAG_STREAM;
    if (ma_sound_init_from_file(&eng->engine, filepath, flags, NULL, NULL, &eng->sound) != MA_SUCCESS) {
        return false;
    }

    eng->sound_loaded = true;
    ma_sound_set_volume(&eng->sound, eng->volume);
    if (ma_sound_start(&eng->sound) != MA_SUCCESS) {
        ma_sound_uninit(&eng->sound);
        eng->sound_loaded = false;
        return false;
    }
    return true;
}

void audio_stop(AudioEngine *eng) {
    if (!eng || !eng->sound_loaded) return;
    ma_sound_stop(&eng->sound);
    ma_sound_uninit(&eng->sound);
    eng->sound_loaded = false;
}

void audio_toggle_pause(AudioEngine *eng) {
    if (!eng || !eng->sound_loaded) return;
    if (ma_sound_is_playing(&eng->sound)) {
        ma_sound_stop(&eng->sound);
    } else {
        ma_sound_start(&eng->sound);
    }
}

void audio_set_paused(AudioEngine *eng, bool paused) {
    if (!eng || !eng->sound_loaded) return;
    if (paused) {
        ma_sound_stop(&eng->sound);
    } else {
        ma_sound_start(&eng->sound);
    }
}

bool audio_is_playing(AudioEngine *eng) {
    if (!eng || !eng->sound_loaded) return false;
    return ma_sound_is_playing(&eng->sound) == MA_TRUE;
}

bool audio_is_loaded(AudioEngine *eng) {
    return eng && eng->sound_loaded;
}

bool audio_finished_track(AudioEngine *eng) {
    if (!eng || !eng->sound_loaded) return false;
    return ma_sound_at_end(&eng->sound) == MA_TRUE;
}

bool audio_seek_ratio(AudioEngine *eng, float ratio) {
    if (!eng || !eng->sound_loaded) return false;
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;

    ma_uint64 total_frames = 0;
    if (ma_sound_get_length_in_pcm_frames(&eng->sound, &total_frames) != MA_SUCCESS || total_frames == 0) {
        return false;
    }

    ma_uint64 target = (ma_uint64)((double)total_frames * (double)ratio);
    return ma_sound_seek_to_pcm_frame(&eng->sound, target) == MA_SUCCESS;
}

bool audio_seek_delta_sec(AudioEngine *eng, float delta_sec) {
    if (!eng || !eng->sound_loaded) return false;
    float cur = 0.0f, len = 0.0f;
    if (ma_sound_get_cursor_in_seconds(&eng->sound, &cur) != MA_SUCCESS) return false;
    if (ma_sound_get_length_in_seconds(&eng->sound, &len) != MA_SUCCESS || len <= 0.0f) return false;

    float next = cur + delta_sec;
    if (next < 0.0f) next = 0.0f;
    if (next > len) next = len;
    return audio_seek_ratio(eng, next / len);
}

void audio_set_volume(AudioEngine *eng, float volume) {
    if (!eng) return;
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    eng->volume = volume;
    if (eng->engine_ready) {
        ma_engine_set_volume(&eng->engine, eng->volume);
    }
    if (eng->sound_loaded) {
        ma_sound_set_volume(&eng->sound, eng->volume);
    }
}

float audio_get_volume(AudioEngine *eng) {
    return eng ? eng->volume : 0.0f;
}

float audio_get_progress(AudioEngine *eng) {
    if (!eng || !eng->sound_loaded) return 0.0f;
    float cur = 0.0f, len = 0.0f;
    if (ma_sound_get_cursor_in_seconds(&eng->sound, &cur) != MA_SUCCESS) return 0.0f;
    if (ma_sound_get_length_in_seconds(&eng->sound, &len) != MA_SUCCESS || len <= 0.001f) return 0.0f;
    float r = cur / len;
    if (r < 0.0f) r = 0.0f;
    if (r > 1.0f) r = 1.0f;
    return r;
}

int audio_get_elapsed_sec(AudioEngine *eng) {
    if (!eng || !eng->sound_loaded) return 0;
    float cur = 0.0f;
    if (ma_sound_get_cursor_in_seconds(&eng->sound, &cur) != MA_SUCCESS) return 0;
    return (int)cur;
}

int audio_get_duration_sec(AudioEngine *eng) {
    if (!eng || !eng->sound_loaded) return 0;
    float len = 0.0f;
    if (ma_sound_get_length_in_seconds(&eng->sound, &len) != MA_SUCCESS) return 0;
    return (int)len;
}
