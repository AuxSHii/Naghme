#ifndef NAGHME_LIBRARY_H
#define NAGHME_LIBRARY_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NAGHME_MAX_TRACKS 2048
#define NAGHME_PATH_MAX 512
#define NAGHME_META_MAX 256

typedef enum {
    TRACK_SOURCE_LOCAL = 0,
    TRACK_SOURCE_YOUTUBE,
    TRACK_SOURCE_ARCHIVE,
    TRACK_SOURCE_AUTHOR
} TrackSourceType;

typedef struct {
    char title[NAGHME_META_MAX];
    char artist[NAGHME_META_MAX];
    char locator[NAGHME_PATH_MAX]; // local file path or stream url/query
    TrackSourceType source;
    int duration_sec;
} NaghmeTrack;

typedef struct {
    NaghmeTrack *tracks;
    int count;
    int capacity;
    char root_dir[NAGHME_PATH_MAX];
} NaghmeLibrary;

NaghmeLibrary *lib_create(void);
void lib_destroy(NaghmeLibrary *lib);

// recursively scans root_dir for supported local audio files
int lib_scan_directory(NaghmeLibrary *lib, const char *root_dir);

// appends a single track (used for search results, fallback items, or author catalog)
bool lib_add_track(NaghmeLibrary *lib, const NaghmeTrack *track);
void lib_clear(NaghmeLibrary *lib);

// case-insensitive substring match across title and artist
int lib_search(const NaghmeLibrary *lib, const char *query,
               const NaghmeTrack **out_matches, int max_matches);

#ifdef __cplusplus
}
#endif

#endif 
