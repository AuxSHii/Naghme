#ifndef NAGHME_PROVIDERS_H
#define NAGHME_PROVIDERS_H

#include "library.h"
#include <stdbool.h>
#include "tui.h"

#ifdef __cplusplus
extern "C" {
#endif


// instant local match (0 ms, never blocks)
int providers_collect_instant(const NaghmeLibrary *local_lib,
                              const char *query,
                              NaghmeTrack *out_results,
                              int max_results);

// combines local matches + yt-dlp results up to 'limit'
int providers_collect_all_sources(const NaghmeLibrary *local_lib,
                                  const char *query,
                                  int fallback_order,
                                  int limit,
                                  NaghmeTrack *out_results,
                                  int max_results);

// curated author tracks for 'a'
int providers_load_author_tracks(NaghmeTrack *out_tracks, int max_tracks);

// resolves stream playback into (ffmpeg_cmd, direct_url) so audio engine can seek (-ss)
bool providers_resolve_stream(const NaghmeTrack *track,
                              char *out_ffmpeg_cmd,
                              int ffmpeg_cap,
                              char *out_direct_url,
                              int url_cap);


bool providers_is_pure_audio(const NaghmeTrack *track);
bool providers_load_cover_art(const NaghmeTrack *track, NaghmeAlbumArt *out_art, int max_cols, int max_rows);



#ifdef __cplusplus
}
#endif

#endif // NAGHME_PROVIDERS_H
