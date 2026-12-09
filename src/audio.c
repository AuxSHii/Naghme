#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include "../vendor/miniaudio.h"

#include "audio.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
#else
    #include <pthread.h>
#endif

#define STREAM_SAMPLE_RATE 44100
#define STREAM_CHANNELS    2
#define STREAM_FRAME_BYTES (STREAM_CHANNELS * sizeof(int16_t))
#define STREAM_RING_BYTES  (STREAM_SAMPLE_RATE * STREAM_FRAME_BYTES * 4) // 4 sec ring buffer

struct AudioEngine {
    ma_engine engine;
    ma_sound sound;
    bool engine_ready;
    bool sound_loaded;

    // live pcm pipe stream state (yt-dlp / ffmpeg)
    ma_device stream_dev;
    bool stream_dev_ready;
    bool stream_mode;
    bool stream_paused;
    bool stream_had_audio;
    volatile bool stream_stop_req;
    volatile bool stream_eof;

    uint8_t *ring;
    size_t ring_cap;
    volatile size_t ring_read;
    volatile size_t ring_write;
    volatile uint64_t stream_frames_played;
    int stream_duration_sec;

    char stream_ffmpeg_cmd[640];
    char stream_direct_url[2048];

    FILE *pipe_fp;
#if defined(_WIN32)
    HANDLE pipe_thread;
#else
    pthread_t pipe_thread;
    bool pipe_thread_started;
#endif

    float volume;
};

static size_t ring_available_read(const AudioEngine *eng) {
    size_t w = eng->ring_write;
    size_t r = eng->ring_read;
    if (w >= r) return w - r;
    return eng->ring_cap - (r - w);
}

static size_t ring_available_write(const AudioEngine *eng) {
    return (eng->ring_cap - 1) - ring_available_read(eng);
}

static void stream_data_callback(ma_device *dev, void *pOutput, const void *pInput, ma_uint32 frameCount) {
    (void)pInput;
    AudioEngine *eng = (AudioEngine *)dev->pUserData;
    size_t bytes_needed = (size_t)frameCount * STREAM_FRAME_BYTES;
    memset(pOutput, 0, bytes_needed);

    if (!eng || !eng->stream_mode || eng->stream_paused) {
        return;
    }

    size_t avail = ring_available_read(eng);
    size_t to_copy = (avail < bytes_needed) ? avail : bytes_needed;
    if (to_copy > 0) {
        size_t r = eng->ring_read;
        size_t first = eng->ring_cap - r;
        if (first > to_copy) first = to_copy;

        memcpy(pOutput, eng->ring + r, first);
        if (to_copy > first) {
            memcpy((uint8_t *)pOutput + first, eng->ring, to_copy - first);
        }
        eng->ring_read = (r + to_copy) % eng->ring_cap;
        eng->stream_frames_played += (uint64_t)(to_copy / STREAM_FRAME_BYTES);

        // apply software volume scaling
        int16_t *samples = (int16_t *)pOutput;
        size_t sample_count = to_copy / sizeof(int16_t);
        float vol = eng->volume;
        for (size_t i = 0; i < sample_count; ++i) {
            samples[i] = (int16_t)((float)samples[i] * vol);
        }
    }
}

#if defined(_WIN32)
static DWORD WINAPI pcm_reader_thread(LPVOID param) {
#else
static void *pcm_reader_thread(void *param) {
#endif
    AudioEngine *eng = (AudioEngine *)param;
    uint8_t chunk[4096];

    while (eng && !eng->stream_stop_req && eng->pipe_fp) {
        while (!eng->stream_stop_req && ring_available_write(eng) < sizeof(chunk)) {
            plat_sleep_ms(10);
        }
        if (eng->stream_stop_req) break;

        size_t n = fread(chunk, 1, sizeof(chunk), eng->pipe_fp);
        if (n == 0) {
            eng->stream_eof = true;
            break;
        }

        eng->stream_had_audio = true;

        size_t w = eng->ring_write;
        size_t first = eng->ring_cap - w;
        if (first > n) first = n;

        memcpy(eng->ring + w, chunk, first);
        if (n > first) {
            memcpy(eng->ring, chunk + first, n - first);
        }
        eng->ring_write = (w + n) % eng->ring_cap;
    }

#if defined(_WIN32)
    return 0;
#else
    return NULL;
#endif
}

static void stop_stream_internal(AudioEngine *eng) {
    if (!eng) return;
    eng->stream_stop_req = true;

    if (eng->stream_dev_ready) {
        ma_device_uninit(&eng->stream_dev);
        eng->stream_dev_ready = false;
    }

#if defined(_WIN32)
    if (eng->pipe_thread) {
        WaitForSingleObject(eng->pipe_thread, 800);
        CloseHandle(eng->pipe_thread);
        eng->pipe_thread = NULL;
    }
#else
    if (eng->pipe_thread_started) {
        pthread_join(eng->pipe_thread, NULL);
        eng->pipe_thread_started = false;
    }
#endif

    if (eng->pipe_fp) {
        plat_pclose_bin(eng->pipe_fp);
        eng->pipe_fp = NULL;
    }

    eng->stream_mode = false;
    eng->stream_paused = false;
    eng->stream_had_audio = false;
    eng->stream_eof = false;
    eng->ring_read = 0;
    eng->ring_write = 0;
    eng->stream_frames_played = 0;
}

AudioEngine *audio_create(void) {
    AudioEngine *eng = (AudioEngine *)calloc(1, sizeof(AudioEngine));
    if (!eng) return NULL;

    eng->volume = 0.85f;
    eng->ring_cap = STREAM_RING_BYTES;
    eng->ring = (uint8_t *)malloc(eng->ring_cap);
    if (!eng->ring) {
        free(eng);
        return NULL;
    }

    ma_engine_config cfg = ma_engine_config_init();
    if (ma_engine_init(&cfg, &eng->engine) != MA_SUCCESS) {
        free(eng->ring);
        free(eng);
        return NULL;
    }

    eng->engine_ready = true;
    ma_engine_set_volume(&eng->engine, eng->volume);
    return eng;
}

void audio_destroy(AudioEngine *eng) {
    if (!eng) return;
    audio_stop(eng);
    if (eng->engine_ready) {
        ma_engine_uninit(&eng->engine);
        eng->engine_ready = false;
    }
    free(eng->ring);
    free(eng);
}

void audio_stop(AudioEngine *eng) {
    if (!eng) return;
    stop_stream_internal(eng);
    eng->stream_ffmpeg_cmd[0] = '\0';
    eng->stream_direct_url[0] = '\0';
    if (eng->sound_loaded) {
        ma_sound_stop(&eng->sound);
        ma_sound_uninit(&eng->sound);
        eng->sound_loaded = false;
    }
}

bool audio_play_file(AudioEngine *eng, const char *filepath) {
    if (!eng || !eng->engine_ready || !filepath || !filepath[0]) return false;

    audio_stop(eng);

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

static bool start_stream_pipe(AudioEngine *eng, const char *pipe_cmd,
                              int start_sec, int expected_duration_sec) {
    if (!eng || !pipe_cmd || !pipe_cmd[0]) return false;

    stop_stream_internal(eng);

    eng->pipe_fp = plat_popen_read_bin(pipe_cmd);
    if (!eng->pipe_fp) return false;

    eng->stream_stop_req = false;
    eng->stream_eof = false;
    eng->stream_paused = false;
    eng->stream_had_audio = false;
    eng->ring_read = 0;
    eng->ring_write = 0;
    eng->stream_frames_played = (start_sec > 0)
                                ? ((uint64_t)start_sec * (uint64_t)STREAM_SAMPLE_RATE)
                                : 0;
    eng->stream_duration_sec = expected_duration_sec;
    eng->stream_mode = true;

    ma_device_config dev_cfg = ma_device_config_init(ma_device_type_playback);
    dev_cfg.playback.format   = ma_format_s16;
    dev_cfg.playback.channels = STREAM_CHANNELS;
    dev_cfg.sampleRate        = STREAM_SAMPLE_RATE;
    dev_cfg.dataCallback      = stream_data_callback;
    dev_cfg.pUserData         = eng;

    if (ma_device_init(NULL, &dev_cfg, &eng->stream_dev) != MA_SUCCESS) {
        stop_stream_internal(eng);
        return false;
    }
    eng->stream_dev_ready = true;

#if defined(_WIN32)
    eng->pipe_thread = CreateThread(NULL, 0, pcm_reader_thread, eng, 0, NULL);
    if (!eng->pipe_thread) {
        stop_stream_internal(eng);
        return false;
    }
#else
    if (pthread_create(&eng->pipe_thread, NULL, pcm_reader_thread, eng) != 0) {
        stop_stream_internal(eng);
        return false;
    }
    eng->pipe_thread_started = true;
#endif

    if (ma_device_start(&eng->stream_dev) != MA_SUCCESS) {
        stop_stream_internal(eng);
        return false;
    }

    return true;
}

bool audio_play_stream_cmd(AudioEngine *eng, const char *pipe_cmd, int expected_duration_sec) {
    if (!eng || !pipe_cmd || !pipe_cmd[0]) return false;
    audio_stop(eng);
    return start_stream_pipe(eng, pipe_cmd, 0, expected_duration_sec);
}

//stream music [yt-dlp / ffmpeg route] with url
bool audio_play_stream_url(AudioEngine *eng, const char *ffmpeg_cmd,
                           const char *direct_url, int start_sec,
                           int expected_duration_sec) {
    if (!eng || !ffmpeg_cmd || !ffmpeg_cmd[0] || !direct_url || !direct_url[0]) {
        return false;
    }
    if (start_sec < 0) start_sec = 0;

    audio_stop(eng);
    snprintf(eng->stream_ffmpeg_cmd, sizeof(eng->stream_ffmpeg_cmd), "%s", ffmpeg_cmd);
    snprintf(eng->stream_direct_url, sizeof(eng->stream_direct_url), "%s", direct_url);

    char pipe_cmd[3200];
    if (start_sec > 0) {
#if defined(_WIN32)
        snprintf(pipe_cmd, sizeof(pipe_cmd),
                 "\"%s -v quiet -fflags nobuffer -flags low_delay -analyzeduration 500000 -probesize 32768 "
                 "-ss %d -reconnect 1 -reconnect_streamed 1 -reconnect_delay_max 2 -i \"%s\" "
                 "-f s16le -ac 2 -ar 44100 pipe:1 2>nul\"",
                 eng->stream_ffmpeg_cmd, start_sec, eng->stream_direct_url);
#else
        snprintf(pipe_cmd, sizeof(pipe_cmd),
                 "%s -v quiet -fflags nobuffer -flags low_delay -analyzeduration 500000 -probesize 32768 "
                 "-ss %d -reconnect 1 -reconnect_streamed 1 -reconnect_delay_max 2 -i \"%s\" "
                 "-f s16le -ac 2 -ar 44100 pipe:1 2>/dev/null",
                 eng->stream_ffmpeg_cmd, start_sec, eng->stream_direct_url);
#endif
    } else {
#if defined(_WIN32)
        snprintf(pipe_cmd, sizeof(pipe_cmd),
                 "\"%s -v quiet -fflags nobuffer -flags low_delay -analyzeduration 500000 -probesize 32768 "
                 "-reconnect 1 -reconnect_streamed 1 -reconnect_delay_max 2 -i \"%s\" "
                 "-f s16le -ac 2 -ar 44100 pipe:1 2>nul\"",
                 eng->stream_ffmpeg_cmd, eng->stream_direct_url);
#else
        snprintf(pipe_cmd, sizeof(pipe_cmd),
                 "%s -v quiet -fflags nobuffer -flags low_delay -analyzeduration 500000 -probesize 32768 "
                 "-reconnect 1 -reconnect_streamed 1 -reconnect_delay_max 2 -i \"%s\" "
                 "-f s16le -ac 2 -ar 44100 pipe:1 2>/dev/null",
                 eng->stream_ffmpeg_cmd, eng->stream_direct_url);
#endif
    }

    return start_stream_pipe(eng, pipe_cmd, start_sec, expected_duration_sec);
}


void audio_toggle_pause(AudioEngine *eng) {
    if (!eng) return;
    if (eng->stream_mode) {
        eng->stream_paused = !eng->stream_paused;
        return;
    }
    if (!eng->sound_loaded) return;
    if (ma_sound_is_playing(&eng->sound)) {
        ma_sound_stop(&eng->sound);
    } else {
        ma_sound_start(&eng->sound);
    }
}

void audio_set_paused(AudioEngine *eng, bool paused) {
    if (!eng) return;
    if (eng->stream_mode) {
        eng->stream_paused = paused;
        return;
    }
    if (!eng->sound_loaded) return;
    if (paused) ma_sound_stop(&eng->sound);
    else ma_sound_start(&eng->sound);
}

bool audio_is_playing(AudioEngine *eng) {
    if (!eng) return false;
    if (eng->stream_mode) return !eng->stream_paused;
    if (!eng->sound_loaded) return false;
    return ma_sound_is_playing(&eng->sound) == MA_TRUE;
}

bool audio_is_loaded(AudioEngine *eng) {
    if (!eng) return false;
    return eng->stream_mode || eng->sound_loaded;
}

bool audio_is_buffering(AudioEngine *eng) {
    if (!eng || !eng->stream_mode || eng->stream_paused) return false;
    size_t threshold = (size_t)(STREAM_SAMPLE_RATE * STREAM_FRAME_BYTES) / 4; // 0.25s
    return !eng->stream_eof && ring_available_read(eng) < threshold;
}

bool audio_finished_track(AudioEngine *eng) {
    if (!eng) return false;
    if (eng->stream_mode) {
        return eng->stream_eof && eng->stream_had_audio && ring_available_read(eng) == 0;
    }
    if (!eng->sound_loaded) return false;
    return ma_sound_at_end(&eng->sound) == MA_TRUE;
}

bool audio_stream_failed(AudioEngine *eng) {
    if (!eng || !eng->stream_mode) return false;
    return eng->stream_eof && !eng->stream_had_audio;
}

bool audio_seek_ratio(AudioEngine *eng, float ratio) {
    if (!eng || eng->stream_mode || !eng->sound_loaded) return false;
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
    if (!eng) return false;

    if (eng->stream_mode) {
        if (!eng->stream_ffmpeg_cmd[0] || !eng->stream_direct_url[0]) return false;
        int cur_sec = audio_get_elapsed_sec(eng);
        int target_sec = cur_sec + (int)delta_sec;
        if (target_sec < 0) target_sec = 0;
        if (eng->stream_duration_sec > 0 && target_sec > eng->stream_duration_sec - 2) {
            target_sec = eng->stream_duration_sec - 2;
            if (target_sec < 0) target_sec = 0;
        }
        char saved_ffmpeg[640];
        char saved_url[2048];
        int saved_dur = eng->stream_duration_sec;
        snprintf(saved_ffmpeg, sizeof(saved_ffmpeg), "%s", eng->stream_ffmpeg_cmd);
        snprintf(saved_url, sizeof(saved_url), "%s", eng->stream_direct_url);
        return audio_play_stream_url(eng, saved_ffmpeg, saved_url, target_sec, saved_dur);
    }

    if (!eng->sound_loaded) return false;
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
    if (eng->engine_ready) ma_engine_set_volume(&eng->engine, eng->volume);
    if (eng->sound_loaded) ma_sound_set_volume(&eng->sound, eng->volume);
}

float audio_get_volume(AudioEngine *eng) {
    return eng ? eng->volume : 0.0f;
}

float audio_get_progress(AudioEngine *eng) {
    if (!eng) return 0.0f;
    if (eng->stream_mode) {
        if (eng->stream_duration_sec <= 0) return 0.0f;
        float cur = (float)eng->stream_frames_played / (float)STREAM_SAMPLE_RATE;
        float r = cur / (float)eng->stream_duration_sec;
        if (r < 0.0f) r = 0.0f;
        if (r > 1.0f) r = 1.0f;
        return r;
    }
    if (!eng->sound_loaded) return 0.0f;
    float cur = 0.0f, len = 0.0f;
    if (ma_sound_get_cursor_in_seconds(&eng->sound, &cur) != MA_SUCCESS) return 0.0f;
    if (ma_sound_get_length_in_seconds(&eng->sound, &len) != MA_SUCCESS || len <= 0.001f) return 0.0f;
    float r = cur / len;
    if (r < 0.0f) r = 0.0f;
    if (r > 1.0f) r = 1.0f;
    return r;
}

int audio_get_elapsed_sec(AudioEngine *eng) {
    if (!eng) return 0;
    if (eng->stream_mode) {
        return (int)(eng->stream_frames_played / (uint64_t)STREAM_SAMPLE_RATE);
    }
    if (!eng->sound_loaded) return 0;
    float cur = 0.0f;
    if (ma_sound_get_cursor_in_seconds(&eng->sound, &cur) != MA_SUCCESS) return 0;
    return (int)cur;
}

int audio_get_duration_sec(AudioEngine *eng) {
    if (!eng) return 0;
    if (eng->stream_mode) return eng->stream_duration_sec;
    if (!eng->sound_loaded) return 0;
    float len = 0.0f;
    if (ma_sound_get_length_in_seconds(&eng->sound, &len) != MA_SUCCESS) return 0;
    return (int)len;
}
