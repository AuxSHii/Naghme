#ifndef NAGHME_PROVIDERS_H
#define NAGHME_PROVIDERS_H

#include "library.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// searches local library, optional yt-dlp youtube results, and open archive fallback
// fallback_order: 0 = Local -> YouTube -> Archive, 1 = Local -> Archive
int providers_search(const NaghmeLibrary *local_lib,
                     const char *query,
                     int fallback_order,
                     NaghmeTrack *out_results,
                     int max_results);

// populates curated author tracks for the 'a' view
int providers_load_author_tracks(NaghmeTrack *out_tracks, int max_tracks);

// resolves a playable local path or direct stream url for a chosen track
// returns true and writes path/url into out_playable (or downloads/resolves if needed)
bool providers_resolve_playable(const NaghmeTrack *track,
                                char *out_playable,
                                int playable_cap);

#ifdef __cplusplus
}
#endif

#endif 
