#ifndef NAGHME_AUDIO_H
#define NAGHME_AUDIO_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AudioEngine AudioEngine;

AudioEngine *audio_create(void);
void audio_destroy(AudioEngine *eng);

// plays a local audio file (.mp3, .wav, .flac)
bool audio_play_file(AudioEngine *eng, const char *filepath);

// streams an online url (youtube / youtube music) via bundled/system yt-dlp + ffmpeg pcm pipe
bool audio_play_stream_cmd(AudioEngine *eng, const char *pipe_cmd, int expected_duration_sec);

// streams a resolved direct url via ffmpeg starting at start_sec (supports seeking)
bool audio_play_stream_url(AudioEngine *eng, const char *ffmpeg_cmd,
                           const char *direct_url, int start_sec,
                           int expected_duration_sec);

void audio_stop(AudioEngine *eng);

// playback controls
void audio_toggle_pause(AudioEngine *eng);
void audio_set_paused(AudioEngine *eng, bool paused);
bool audio_is_playing(AudioEngine *eng);
bool audio_is_loaded(AudioEngine *eng);
bool audio_is_buffering(AudioEngine *eng);
bool audio_finished_track(AudioEngine *eng);
bool audio_stream_failed(AudioEngine *eng);

// seeking and volume (0.0 to 1.0)
bool audio_seek_ratio(AudioEngine *eng, float ratio);
bool audio_seek_delta_sec(AudioEngine *eng, float delta_sec);
void audio_set_volume(AudioEngine *eng, float volume);
float audio_get_volume(AudioEngine *eng);

// timing queries for the ui progress bar
float audio_get_progress(AudioEngine *eng);
int audio_get_elapsed_sec(AudioEngine *eng);
int audio_get_duration_sec(AudioEngine *eng);

#ifdef __cplusplus
}
#endif

#endif
