#ifndef NAGHME_TUI_H
#define NAGHME_TUI_H


#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "library.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NAGHME_MAX_STR 256
#define NAGHME_MAX_SUGGESTIONS 16
#define NAGHME_ART_MAX_ROWS 14
#define NAGHME_ART_MAX_COLS 32
#define QUICK_REC_LIMIT 3
#define FULL_SEARCH_LIMIT 12
#define SEARCH_DEBOUNCE_MS 450
#define SEARCH_CACHE_SLOTS 8

typedef struct {
    char query[NAGHME_MAX_STR];
    int limit;
    NaghmeTrack results[NAGHME_MAX_SUGGESTIONS];
    int count;
    bool valid;
} SearchCacheEntry;

typedef struct {
    NaghmeLibrary *local_lib;
    char query[NAGHME_MAX_STR];
    int fallback_order;
    int limit;
    NaghmeTrack results[NAGHME_MAX_SUGGESTIONS];
    int result_count;
    volatile bool done;
} BgSearchJob;




typedef enum {
    THEME_OBSIDIAN_NEON_ROSE = 0, // #000000 / #CF0F47 / #FF0B55 / #FFDEDE
    THEME_MIDNIGHT_ROSE = 1       // #0F1021 / #D01257 / #FB90B7 / #FFCEE4
} NaghmeThemeId;

typedef enum {
    VIEW_MAIN = 0,
    VIEW_SEARCH,
    VIEW_PREFERENCES,
    VIEW_AUTHOR
} NaghmeView;

typedef struct {
    char title[NAGHME_MAX_STR];
    char artist[NAGHME_MAX_STR];
    char source_tag[32];
    int elapsed_sec;
    int duration_sec;
    bool is_playing;
    float progress;
} NaghmeNowPlaying;

typedef struct {
    char title[NAGHME_MAX_STR];
    char artist[NAGHME_MAX_STR];
    char source_tag[16];
    char duration_str[16];
} NaghmeSuggestion;

typedef struct {
    bool has_art;
    int rows;
    char lines[NAGHME_ART_MAX_ROWS][NAGHME_ART_MAX_COLS * 4 + 1];
} NaghmeAlbumArt;

typedef struct {
    NaghmeThemeId theme;
    NaghmeView view;
    NaghmeNowPlaying now_playing;
    NaghmeAlbumArt album_art;

    // search view state
    char search_query[NAGHME_MAX_STR];
    NaghmeSuggestion suggestions[NAGHME_MAX_SUGGESTIONS];
    int suggestion_count;
    int selected_suggestion;

    // preferences view state (palette, album art, source order, local music folder)
    int pref_selected;
    bool show_art_when_available;
    int fallback_order;
    char music_dir[512];
    bool editing_music_dir;
    int local_track_count;
} NaghmeUiState;

typedef struct TuiRenderer TuiRenderer;

TuiRenderer *tui_create(void);
void tui_destroy(TuiRenderer *r);
void tui_invalidate(TuiRenderer *r);
void tui_render(TuiRenderer *r, const NaghmeUiState *state, int cols, int rows);

#ifdef __cplusplus
}
#endif

#endif // NAGHME_TUI_H
