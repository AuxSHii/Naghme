#include "tui.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t r, g, b;
} Rgb;

typedef struct {
    const char *name;
    Rgb bg;
    Rgb primary;     // wordmark, underline, active search border 
    Rgb secondary;   // progress bar track, selected card accent 
    Rgb soft_fg;     // blush/rose highlight text 
    Rgb text;        // crisp primary text 
    Rgb muted;       // secondary labels & hints 
    Rgb border;      // outer rounded box border
    Rgb thumb;       // seekbar bead / indicator 
} ThemePalette;

static const ThemePalette PALETTES[2] = {
    // 0: midnight Rose (#0F1021 / #D01257 / #FB90B7 / #FFCEE4) 
    {
        .name      = "Midnight Rose",
        .bg        = {0x0F, 0x10, 0x21},
        .primary   = {0xFB, 0x90, 0xB7},
        .secondary = {0xD0, 0x12, 0x57},
        .soft_fg   = {0xFF, 0xCE, 0xE4},
        .text      = {0xFF, 0xF5, 0xFA},
        .muted     = {0x9A, 0x8C, 0x9E},
        .border    = {0x4A, 0x44, 0x58},
        .thumb     = {0xFF, 0xCE, 0xE4}
    },
    // theme_1: obsidian Neon Rose (#000000 / #CF0F47 / #FF0B55 / #FFDEDE) 
    {
        .name      = "Obsidian Neon Rose",
        .bg        = {0x00, 0x00, 0x00},
        .primary   = {0xFF, 0x0B, 0x55},
        .secondary = {0xCF, 0x0F, 0x47},
        .soft_fg   = {0xFF, 0xDE, 0xDE},
        .text      = {0xFF, 0xFF, 0xFF},
        .muted     = {0x9E, 0x8E, 0x94},
        .border    = {0x4F, 0x42, 0x47},
        .thumb     = {0xFF, 0xDE, 0xDE}
    }
};

typedef struct {
    char glyph[8]; //  single UTF-8 character + NUL 
    Rgb fg;
    Rgb bg;
    bool bold;
    bool dim;
} Cell;

struct TuiRenderer {
    Cell *front;
    Cell *back;
    int cols;
    int rows;
    bool force_full;
    char *out_buf;
    size_t out_cap;
};

static bool cell_equal(const Cell *a, const Cell *b) {
    return a->bold == b->bold &&
           a->dim == b->dim &&
           a->fg.r == b->fg.r && a->fg.g == b->fg.g && a->fg.b == b->fg.b &&
           a->bg.r == b->bg.r && a->bg.g == b->bg.g && a->bg.b == b->bg.b &&
           strcmp(a->glyph, b->glyph) == 0;
}

static bool ensure_buffers(TuiRenderer *r, int cols, int rows) {
    if (cols < 20) cols = 20;
    if (rows < 10) rows = 10;

    if (r->cols == cols && r->rows == rows && r->front && r->back) {
        return true;
    }

    size_t count = (size_t)cols * (size_t)rows;
    Cell *nf = (Cell *)calloc(count, sizeof(Cell));
    Cell *nb = (Cell *)calloc(count, sizeof(Cell));
    size_t cap = count * 64 + 4096;
    char *nout = (char *)malloc(cap);

    if (!nf || !nb || !nout) {
        free(nf);
        free(nb);
        free(nout);
        return false;
    }

    free(r->front);
    free(r->back);
    free(r->out_buf);

    r->front = nf;
    r->back = nb;
    r->out_buf = nout;
    r->out_cap = cap;
    r->cols = cols;
    r->rows = rows;
    r->force_full = true;
    return true;
}

TuiRenderer *tui_create(void) {
    TuiRenderer *r = (TuiRenderer *)calloc(1, sizeof(TuiRenderer));
    if (!r) return NULL;
    ensure_buffers(r, 80, 24);
    return r;
}

void tui_destroy(TuiRenderer *r) {
    if (!r) return;
    free(r->front);
    free(r->back);
    free(r->out_buf);
    free(r);
}

void tui_invalidate(TuiRenderer *r) {
    if (r) r->force_full = true;
}

static void clear_back(TuiRenderer *r, Rgb bg) {
    size_t count = (size_t)r->cols * (size_t)r->rows;
    for (size_t i = 0; i < count; ++i) {
        r->back[i].glyph[0] = ' ';
        r->back[i].glyph[1] = '\0';
        r->back[i].fg = bg;
        r->back[i].bg = bg;
        r->back[i].bold = false;
        r->back[i].dim = false;
    }
}

static void put_glyph(TuiRenderer *r, int x, int y, const char *utf8_glyph,
                      Rgb fg, Rgb bg, bool bold, bool dim) {
    if (x < 0 || y < 0 || x >= r->cols || y >= r->rows) return;
    if (!utf8_glyph || !utf8_glyph[0]) return;
    Cell *c = &r->back[(size_t)y * (size_t)r->cols + (size_t)x];
    strncpy(c->glyph, utf8_glyph, sizeof(c->glyph) - 1);
    c->glyph[sizeof(c->glyph) - 1] = '\0';
    c->fg = fg;
    c->bg = bg;
    c->bold = bold;
    c->dim = dim;
}

// iterate UTF-8 codepoints and place each single character cell 
static int put_utf8_str(TuiRenderer *r, int x, int y, const char *s,
                        Rgb fg, Rgb bg, bool bold, bool dim, int max_cells) {
    if (!s) return 0;
    int drawn = 0;
    const unsigned char *p = (const unsigned char *)s;

    while (*p && (max_cells < 0 || drawn < max_cells)) {
        if (x + drawn >= r->cols) break;

        size_t char_len = 1;
        if ((*p & 0x80) == 0) char_len = 1;
        else if ((*p & 0xE0) == 0xC0 && p[1]) char_len = 2;
        else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) char_len = 3;
        else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) char_len = 4;

        char tmp[8] = {0};
        for (size_t i = 0; i < char_len && i < 7; ++i) {
            tmp[i] = (char)p[i];
        }
        put_glyph(r, x + drawn, y, tmp, fg, bg, bold, dim);
        p += char_len;
        drawn++;
    }
    return drawn;
}

static int utf8_cell_len(const char *s) {
    if (!s) return 0;
    int len = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        size_t char_len = 1;
        if ((*p & 0x80) == 0) char_len = 1;
        else if ((*p & 0xE0) == 0xC0 && p[1]) char_len = 2;
        else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) char_len = 3;
        else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) char_len = 4;
        p += char_len;
        len++;
    }
    return len;
}

static void draw_rounded_box(TuiRenderer *r, int x, int y, int w, int h,
                             Rgb border_fg, Rgb bg, bool bold) {
    if (w < 2 || h < 2) return;
    int x2 = x + w - 1;
    int y2 = y + h - 1;

    put_glyph(r, x, y, "╭", border_fg, bg, bold, false);
    put_glyph(r, x2, y, "╮", border_fg, bg, bold, false);
    put_glyph(r, x, y2, "╰", border_fg, bg, bold, false);
    put_glyph(r, x2, y2, "╯", border_fg, bg, bold, false);

    for (int col = x + 1; col < x2; ++col) {
        put_glyph(r, col, y, "─", border_fg, bg, bold, false);
        put_glyph(r, col, y2, "─", border_fg, bg, bold, false);
    }
    for (int row = y + 1; row < y2; ++row) {
        put_glyph(r, x, row, "│", border_fg, bg, bold, false);
        put_glyph(r, x2, row, "│", border_fg, bg, bold, false);
    }
}

// Draws the signature "naghme" header + pink underline matching the user's sketch 
static int draw_naghme_header(TuiRenderer *r, const ThemePalette *pal,
                              int frame_x, int frame_w, int top_y) {
    // Stylized wide banner for wide terminals; crisp bold wordmark for compact ones 
    static const char *banner_wide[3] = {
        "  ┌┐  ┌─┐┌─┐┬ ┬┌┬┐┌─┐",
        "  │││ ├─┤│ ┬├─┤│││├┤ ",
        "  ┘└┘ ┴ ┴└─┘┴ ┴┴ ┴└─┘"
    };

    bool use_wide = (frame_w >= 54);
    int title_w = use_wide ? utf8_cell_len(banner_wide[0]) : 6;
    int center_x = frame_x + (frame_w - title_w) / 2;
    if (center_x < frame_x + 2) center_x = frame_x + 2;

    int cur_y = top_y;
    if (use_wide) {
        for (int i = 0; i < 3; ++i) {
            put_utf8_str(r, center_x, cur_y + i, banner_wide[i],
                         pal->primary, pal->bg, true, false, frame_w - 4);
        }
        cur_y += 3;
    } else {
        put_utf8_str(r, center_x, cur_y, "naghme",
                     pal->primary, pal->bg, true, false, frame_w - 4);
        cur_y += 1;
    }

    // accent underline beneath wordmark 
    int line_len = title_w + 4;
    if (line_len > frame_w - 8) line_len = frame_w - 8;
    if (line_len < 8) line_len = 8;
    int line_x = frame_x + (frame_w - line_len) / 2;
    for (int i = 0; i < line_len; ++i) {
        put_glyph(r, line_x + i, cur_y, "─", pal->primary, pal->bg, true, false);
    }
    cur_y += 1;

    // top-right shortcut legend ("Search - s", "Prefrences - p", "author's music - a") 
    if (frame_w >= 68) {
        int menu_x = frame_x + frame_w - 24;
        int menu_y = top_y;
        put_utf8_str(r, menu_x, menu_y + 0, "Search - s",
                     pal->soft_fg, pal->bg, false, false, 22);
        put_utf8_str(r, menu_x, menu_y + 1, "Prefrences - p",
                     pal->muted, pal->bg, false, true, 22);
        put_utf8_str(r, menu_x, menu_y + 2, "author's music - a",
                     pal->muted, pal->bg, false, true, 22);
    }

    return cur_y;
}

// draws the bottom player block: Song title, Artist's name, and Orchid progress slider 
static void draw_player_bar(TuiRenderer *r, const ThemePalette *pal,
                            const NaghmeNowPlaying *np,
                            int frame_x, int frame_w, int bottom_y) {
    int bar_w = frame_w / 2;
    if (bar_w < 22) bar_w = 22;
    if (bar_w > frame_w - 10) bar_w = frame_w - 10;
    int block_x = frame_x + (frame_w - bar_w) / 2;

    int title_y = bottom_y - 3;
    int artist_y = bottom_y - 2;
    int slider_y = bottom_y;

    if (title_y < 4) return;

    const char *title = (np && np->title[0]) ? np->title : "Song title";
    const char *artist = (np && np->artist[0]) ? np->artist : "Artists name";

    put_utf8_str(r, block_x, title_y, title,
                 pal->text, pal->bg, true, false, bar_w);
    put_utf8_str(r, block_x, artist_y, artist,
                 pal->muted, pal->bg, false, false, bar_w);

    // optional source badge & time on the right side of the artist line 
    if (np && np->source_tag[0] && bar_w >= 28) {
        char meta[64];
        int e_m = np->elapsed_sec / 60, e_s = np->elapsed_sec % 60;
        int d_m = np->duration_sec / 60, d_s = np->duration_sec % 60;
        if (np->duration_sec > 0) {
            snprintf(meta, sizeof(meta), "[%s] %02d:%02d/%02d:%02d",
                     np->source_tag, e_m, e_s, d_m, d_s);
        } else {
            snprintf(meta, sizeof(meta), "[%s]", np->source_tag);
        }
        int mlen = utf8_cell_len(meta);
        int mx = block_x + bar_w - mlen;
        if (mx > block_x + utf8_cell_len(artist) + 2) {
            put_utf8_str(r, mx, artist_y, meta,
                         pal->soft_fg, pal->bg, false, true, mlen);
        }
    }

    // progress bar track in secondary accent + thumb bead 
    float p = np ? np->progress : 0.0f;
    if (p < 0.0f) p = 0.0f;
    if (p > 1.0f) p = 1.0f;

    int thumb_idx = (int)(p * (float)(bar_w - 1) + 0.5f);
    if (thumb_idx < 0) thumb_idx = 0;
    if (thumb_idx >= bar_w) thumb_idx = bar_w - 1;

    for (int i = 0; i < bar_w; ++i) {
        if (i == thumb_idx) {
            put_glyph(r, block_x + i, slider_y, "●",
                      pal->thumb, pal->bg, true, false);
        } else if (i < thumb_idx) {
            put_glyph(r, block_x + i, slider_y, "━",
                      pal->secondary, pal->bg, true, false);
        } else {
            put_glyph(r, block_x + i, slider_y, "─",
                      pal->secondary, pal->bg, false, true);
        }
    }
}

// renders album cover in the negative space ONLY when available and enabled 
static void draw_center_album_art(TuiRenderer *r, const ThemePalette *pal,
                                   const NaghmeAlbumArt *art,
                                   int frame_x, int frame_w,
                                   int top_bound, int bottom_bound) {
    if (!art || !art->has_art || art->rows <= 0) return;

    int avail_h = bottom_bound - top_bound;
    if (avail_h < art->rows + 2) return;

    int max_line_w = 0;
    for (int i = 0; i < art->rows && i < NAGHME_ART_MAX_ROWS; ++i) {
        int lw = utf8_cell_len(art->lines[i]);
        if (lw > max_line_w) max_line_w = lw;
    }
    if (max_line_w <= 0 || max_line_w + 4 > frame_w) return;

    int box_w = max_line_w + 4;
    int box_h = art->rows + 2;
    int box_x = frame_x + (frame_w - box_w) / 2;
    int box_y = top_bound + (avail_h - box_h) / 2;

    draw_rounded_box(r, box_x, box_y, box_w, box_h, pal->border, pal->bg, false);
    for (int i = 0; i < art->rows && i < NAGHME_ART_MAX_ROWS; ++i) {
        put_utf8_str(r, box_x + 2, box_y + 1 + i, art->lines[i],
                     pal->soft_fg, pal->bg, false, false, max_line_w);
    }
}

// renders Screen 2: Search input ("Q SongName") + stacked suggestion cards 
static void draw_search_view(TuiRenderer *r, const ThemePalette *pal,
                             const NaghmeUiState *state,
                             int frame_x, int frame_w, int start_y, int frame_bottom) {
    int box_w = frame_w / 2;
    if (box_w < 26) box_w = 26;
    if (box_w > frame_w - 8) box_w = frame_w - 8;
    int box_x = frame_x + (frame_w - box_w) / 2;
    int input_y = start_y + 1;

    if (input_y + 4 >= frame_bottom) return;

    // rose-accented search input box 
    draw_rounded_box(r, box_x, input_y, box_w, 3, pal->primary, pal->bg, true);
    put_utf8_str(r, box_x + 2, input_y + 1, "⌕", pal->primary, pal->bg, true, false, 1);

    const char *q_disp = state->search_query[0] ? state->search_query : "SongName";
    bool is_placeholder = (state->search_query[0] == '\0');
    int q_drawn = put_utf8_str(r, box_x + 4, input_y + 1, q_disp,
                               is_placeholder ? pal->muted : pal->text,
                               pal->bg, !is_placeholder, is_placeholder, box_w - 6);

    // subtle cursor indicator 
    if (box_x + 4 + q_drawn < box_x + box_w - 1) {
        put_utf8_str(r, box_x + 4 + q_drawn, input_y + 1, "▏",
                     pal->primary, pal->bg, true, false, 1);
    }

    // stacked suggestion cards ("Suggestion-1", "Suggestion-2", "Suggestion-3") 
    int list_y = input_y + 3;
    int max_rows_avail = frame_bottom - list_y - 2;
    int visible_count = state->suggestion_count;
    if (visible_count <= 0) visible_count = 3;
    int max_cards = max_rows_avail / 2;
    if (max_cards < 1) return;
    if (visible_count > max_cards) visible_count = max_cards;
    if (visible_count > NAGHME_MAX_SUGGESTIONS) visible_count = NAGHME_MAX_SUGGESTIONS;

    for (int i = 0; i < visible_count; ++i) {
        int cy = list_y + i * 2;
        if (cy + 2 >= frame_bottom) break;

        bool selected = (i == state->selected_suggestion);
        Rgb card_border = selected ? pal->primary : pal->border;
        Rgb card_fg = selected ? pal->text : pal->soft_fg;

        // Top/left/right card frame 
        put_glyph(r, box_x, cy, selected ? "╭" : "├", card_border, pal->bg, selected, false);
        put_glyph(r, box_x + box_w - 1, cy, selected ? "╮" : "┤", card_border, pal->bg, selected, false);
        for (int col = box_x + 1; col < box_x + box_w - 1; ++col) {
            put_glyph(r, col, cy, "─", card_border, pal->bg, selected, false);
        }

        put_glyph(r, box_x, cy + 1, "│", card_border, pal->bg, selected, false);
        put_glyph(r, box_x + box_w - 1, cy + 1, "│", card_border, pal->bg, selected, false);

        char fallback_label[64];
        const char *label = fallback_label;
        if (state->suggestion_count > 0 && state->suggestions[i].title[0]) {
            label = state->suggestions[i].title;
        } else {
            snprintf(fallback_label, sizeof(fallback_label), "Suggestion-%d", i + 1);
        }

        put_utf8_str(r, box_x + 2, cy + 1, selected ? "▸" : " ",
                     pal->primary, pal->bg, true, false, 1);
        put_utf8_str(r, box_x + 4, cy + 1, label,
                     card_fg, pal->bg, selected, false, box_w - 6);

        if (i == visible_count - 1) {
            put_glyph(r, box_x, cy + 2, "╰", card_border, pal->bg, selected, false);
            put_glyph(r, box_x + box_w - 1, cy + 2, "╯", card_border, pal->bg, selected, false);
            for (int col = box_x + 1; col < box_x + box_w - 1; ++col) {
                put_glyph(r, col, cy + 2, "─", card_border, pal->bg, selected, false);
            }
        }
    }
}

static void draw_preferences_view(TuiRenderer *r, const ThemePalette *pal,
                                  const NaghmeUiState *state,
                                  int frame_x, int frame_w, int start_y) {
    int box_w = frame_w - 12;
    if (box_w < 30) box_w = frame_w - 4;
    if (box_w < 16) box_w = 16;
    int box_x = frame_x + (frame_w - box_w) / 2;
    int y = start_y + 1;

    draw_rounded_box(r, box_x, y, box_w, 8, pal->primary, pal->bg, false);
    put_utf8_str(r, box_x + 2, y + 1, "Preferences  [Esc: back | Enter/Space: toggle]",
                 pal->soft_fg, pal->bg, true, false, box_w - 4);

    const char *theme_name = (state->theme == THEME_MIDNIGHT_ROSE)
                           ? "Midnight Rose (#0F1021)"
                           : "Obsidian Neon Rose (#000000)";
    const char *art_pref = state->show_art_when_available ? "On (when available)" : "Off (minimal space)";
    const char *fb_pref = (state->fallback_order == 0)
                        ? "Local -> YouTube -> Archive"
                        : "Local -> Archive";

    char rows[3][128];
    snprintf(rows[0], sizeof(rows[0]), "Color Palette : %s", theme_name);
    snprintf(rows[1], sizeof(rows[1]), "Album Art     : %s", art_pref);
    snprintf(rows[2], sizeof(rows[2]), "Source Order  : %s", fb_pref);

    for (int i = 0; i < 3; ++i) {
        bool sel = (state->pref_selected == i);
        put_utf8_str(r, box_x + 3, y + 3 + i, sel ? "▸ " : "  ",
                     pal->primary, pal->bg, true, false, 2);
        put_utf8_str(r, box_x + 5, y + 3 + i, rows[i],
                     sel ? pal->text : pal->muted, pal->bg, sel, !sel, box_w - 7);
    }
}

static void draw_author_view(TuiRenderer *r, const ThemePalette *pal,
                             int frame_x, int frame_w, int start_y) {
    int box_w = frame_w - 12;
    if (box_w < 30) box_w = frame_w - 4;
    if (box_w < 16) box_w = 16;
    int box_x = frame_x + (frame_w - box_w) / 2;
    int y = start_y + 1;

    draw_rounded_box(r, box_x, y, box_w, 7, pal->primary, pal->bg, false);
    put_utf8_str(r, box_x + 2, y + 1, "Author's Music — AuxSHii  [Esc: back]",
                 pal->soft_fg, pal->bg, true, false, box_w - 4);
    put_utf8_str(r, box_x + 3, y + 3, "Curated originals & picks — wired to your hosted catalog.",
                 pal->text, pal->bg, false, false, box_w - 6);
    put_utf8_str(r, box_x + 3, y + 4, "Ready for your custom tracks once we connect the catalog feed.",
                 pal->muted, pal->bg, false, true, box_w - 6);
}
static void flush_diff(TuiRenderer *r, Rgb bg) {
    size_t pos = 0;
    size_t cap = r->out_cap;

    // move cursor home on full redraw 
    if (r->force_full && pos + 16 < cap) {
        int n = snprintf(r->out_buf + pos, cap - pos,
                       "\x1b[H\x1b[48;2;%u;%u;%um", bg.r, bg.g, bg.b);
        if (n > 0) pos += (size_t)n;
    }

    bool has_prev_fg = false, has_prev_bg = false, has_prev_bold = false, has_prev_dim = false;
    Rgb prev_fg = {0}, prev_bg = {0};
    bool prev_bold = false, prev_dim = false;

    for (int y = 0; y < r->rows; ++y) {
        for (int x = 0; x < r->cols; ++x) {
            size_t idx = (size_t)y * (size_t)r->cols + (size_t)x;
            Cell *b = &r->back[idx];
            Cell *f = &r->front[idx];

            if (!r->force_full && cell_equal(f, b)) {
                continue;
            }

            if (pos + 96 >= cap) break;

            int n = snprintf(r->out_buf + pos, cap - pos, "\x1b[%d;%dH", y + 1, x + 1);
            if (n > 0) pos += (size_t)n;

            if (!has_prev_bg || prev_bg.r != b->bg.r || prev_bg.g != b->bg.g || prev_bg.b != b->bg.b) {
                n = snprintf(r->out_buf + pos, cap - pos, "\x1b[48;2;%u;%u;%um",
                             b->bg.r, b->bg.g, b->bg.b);
                if (n > 0) pos += (size_t)n;
                prev_bg = b->bg;
                has_prev_bg = true;
            }

            if (!has_prev_fg || prev_fg.r != b->fg.r || prev_fg.g != b->fg.g || prev_fg.b != b->fg.b) {
                n = snprintf(r->out_buf + pos, cap - pos, "\x1b[38;2;%u;%u;%um",
                             b->fg.r, b->fg.g, b->fg.b);
                if (n > 0) pos += (size_t)n;
                prev_fg = b->fg;
                has_prev_fg = true;
            }

            if (!has_prev_bold || prev_bold != b->bold || !has_prev_dim || prev_dim != b->dim) {
                n = snprintf(r->out_buf + pos, cap - pos, "\x1b[22m%s%s",
                             b->bold ? "\x1b[1m" : "",
                             b->dim ? "\x1b[2m" : "");
                if (n > 0) pos += (size_t)n;
                prev_bold = b->bold;
                prev_dim = b->dim;
                has_prev_bold = true;
                has_prev_dim = true;
            }

            size_t glen = strlen(b->glyph);
            if (pos + glen + 4 < cap) {
                memcpy(r->out_buf + pos, b->glyph, glen);
                pos += glen;
            }

            *f = *b;
        }
    }

    if (pos > 0) {
        plat_write_stdout(r->out_buf, pos);
    }
    r->force_full = false;
}

void tui_render(TuiRenderer *r, const NaghmeUiState *state, int cols, int rows) {
    if (!r || !state) return;
    if (!ensure_buffers(r, cols, rows)) return;

    int tidx = (state->theme == THEME_OBSIDIAN_NEON_ROSE) ? 1 : 0;
    const ThemePalette *pal = &PALETTES[tidx];

    clear_back(r, pal->bg);

    // outer rounded container framing the viewport 
    int fx = 1;
    int fy = 0;
    int fw = r->cols - 2;
    int fh = r->rows;
    if (fw < 16) { fx = 0; fw = r->cols; }
    draw_rounded_box(r, fx, fy, fw, fh, pal->border, pal->bg, false);

    int header_end_y = draw_naghme_header(r, pal, fx, fw, fy + 2);
    int player_bottom_y = fy + fh - 3;

    if (state->view == VIEW_SEARCH) {
        draw_search_view(r, pal, state, fx, fw, header_end_y, player_bottom_y);
    } else if (state->view == VIEW_PREFERENCES) {
        draw_preferences_view(r, pal, state, fx, fw, header_end_y);
    } else if (state->view == VIEW_AUTHOR) {
        draw_author_view(r, pal, fx, fw, header_end_y);
    } else {
        /* Main view: negative space in center, with optional album cover if available */
        if (state->show_art_when_available && state->album_art.has_art) {
            draw_center_album_art(r, pal, &state->album_art, fx, fw,
                                  header_end_y + 1, player_bottom_y - 4);
        }
        draw_player_bar(r, pal, &state->now_playing, fx, fw, player_bottom_y);
    }

    flush_diff(r, pal->bg);
}
