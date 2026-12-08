#ifndef NAGHME_PROVIDERS_H
#define NAGHME_PROVIDERS_H

#include "library.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// instant local + author match (0 ms, never blocks)
int providers_collect_instant(const NaghmeLibrary *local_lib,
                              const char *query,
                              NaghmeTrack *out_results,
                              int max_results);

// combines local matches + bundled/system yt-dlp youtube/ytmusic results
int providers_collect_all_sources(const NaghmeLibrary *local_lib,
                                  const char *query,
                                  int fallback_order,
                                  NaghmeTrack *out_results,
                                  int max_results);

// curated author tracks for 'a'
int providers_load_author_tracks(NaghmeTrack *out_tracks, int max_tracks);

// builds either a local file path or a "yt-dlp ... | ffmpeg ..." pcm command
// sets *out_is_pipe_cmd = true when audio_play_stream_cmd() should be used
bool providers_prepare_playback(const NaghmeTrack *track,
                                char *out_target,
                                int target_cap,
                                bool *out_is_pipe_cmd);

#ifdef __cplusplus
}
#endif

#endif // NAGHME_PROVIDERS_H
