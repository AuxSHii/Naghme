#ifndef NAGHME_PROVIDERS_H
#define NAGHME_PROVIDERS_H

#include "library.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// instant local + author match (0 ms, never blocks on network or subprocesses)
int providers_collect_instant(const NaghmeLibrary *local_lib,
                              const char *query,
                              NaghmeTrack *out_results,
                              int max_results);

// combines local matches + all available online sources (yt-dlp youtube + archive fallback)
// fallback_order: 0 = Local + YouTube + Archive, 1 = Local + Archive + YouTube
int providers_collect_all_sources(const NaghmeLibrary *local_lib,
                                  const char *query,
                                  int fallback_order,
                                  NaghmeTrack *out_results,
                                  int max_results);

// populates curated author tracks for the 'a' view and fallback recommendations
int providers_load_author_tracks(NaghmeTrack *out_tracks, int max_tracks);

// resolves a playable local path or direct audio url for miniaudio playback
bool providers_resolve_playable(const NaghmeTrack *track,
                                char *out_playable,
                                int playable_cap);

#ifdef __cplusplus
}
#endif

#endif
