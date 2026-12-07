#ifndef NAGHME_TUI_H
#define NAGHME_TUI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NAGHME_MAX_STR 256
#define NAGHME_MAX_SUGGESTIONS 12
#define NAGHME_ART_MAX_ROWS 14
#define NAGHME_ART_MAX_COLS 32

typedef enum {
    THEME_MIDNIGHT_ROSE = 0,     // #0F1021 / #D01257 / #FB90B7 / #FFCEE4 
    THEME_OBSIDIAN_NEON_ROSE = 1   // #000000 / #CF0F47 / #FF0B55 / #FFDEDE 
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
    char source_tag[32];       // e.g. "LOCAL", "YT", "NET", "AUTHOR" 
    int elapsed_sec;
    int duration_sec;
    bool is_playing;
    float progress;            // 0.0 to 1.0 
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
    char lines[NAGHME_ART_MAX_ROWS][NAGHME_ART_MAX_COLS * 4 + 1]; // UTF-8 lines 
} NaghmeAlbumArt;

typedef struct {
    NaghmeThemeId theme;
    NaghmeView view;
    NaghmeNowPlaying now_playing;
    NaghmeAlbumArt album_art;

    // search state 
    char search_query[NAGHME_MAX_STR];
    NaghmeSuggestion suggestions[NAGHME_MAX_SUGGESTIONS];
    int suggestion_count;
    int selected_suggestion;

    // preferences state 
    int pref_selected;
    bool show_art_when_available;
    int fallback_order;        // 0: Local -> YT -> Archive, 1: Local -> Archive 
} NaghmeUiState;

typedef struct TuiRenderer TuiRenderer;

TuiRenderer *tui_create(void);
void tui_destroy(TuiRenderer *r);
void tui_invalidate(TuiRenderer *r);
void tui_render(TuiRenderer *r, const NaghmeUiState *state, int cols, int rows);

#ifdef __cplusplus
}
#endif

#endif 
