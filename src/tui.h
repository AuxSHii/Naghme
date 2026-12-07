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
    THEME_OBSIDIAN_NEON_ROSE = 0, // #000000 / #CF0F47 / #FF0B55 / #FFDEDE
    THEME_MIDNIGHT_ROSE = 1       // #0F1021 / #D01257 / #FB90B7 / #FFCEE4
} NaghmeThemeId;

typedef enum {
    FONT_ORIGINAL_SCRIPT = 0,     // original 3-row block banner
    FONT_MARSHALL_SCRIPT = 1      // calligraphic 𝓝𝓪𝓰𝓱𝓶𝓮 banner at matching height
} NaghmeFontId;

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
    NaghmeFontId header_font;
    NaghmeView view;
    NaghmeNowPlaying now_playing;
    NaghmeAlbumArt album_art;

    // search view state
    char search_query[NAGHME_MAX_STR];
    NaghmeSuggestion suggestions[NAGHME_MAX_SUGGESTIONS];
    int suggestion_count;
    int selected_suggestion;

    // preferences view state
    int pref_selected;
    bool show_art_when_available;
    int fallback_order;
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
