#include "platform.h"
#include "tui.h"

#include <stdio.h>
#include <string.h>

static void populate_sample_suggestions(NaghmeUiState *ui, const char *q) {
    if (!q || !q[0]) {
        snprintf(ui->suggestions[0].title, NAGHME_MAX_STR, "Suggestion-1");
        snprintf(ui->suggestions[1].title, NAGHME_MAX_STR, "Suggestion-2");
        snprintf(ui->suggestions[2].title, NAGHME_MAX_STR, "Suggestion-3");
        ui->suggestion_count = 3;
    } else {
        snprintf(ui->suggestions[0].title, NAGHME_MAX_STR, "%s — Studio Session", q);
        snprintf(ui->suggestions[1].title, NAGHME_MAX_STR, "%s (Live / Acoustic)", q);
        snprintf(ui->suggestions[2].title, NAGHME_MAX_STR, "%s [Archive / Local]", q);
        ui->suggestion_count = 3;
    }
    if (ui->selected_suggestion >= ui->suggestion_count) {
        ui->selected_suggestion = 0;
    }
}

int main(void) {
    if (!plat_term_init()) {
        fprintf(stderr, "Failed to initialize terminal.\n");
        return 1;
    }

    TuiRenderer *renderer = tui_create();
    if (!renderer) {
        plat_term_shutdown();
        return 1;
    }

    NaghmeUiState ui;
    memset(&ui, 0, sizeof(ui));
    ui.theme = THEME_MIDNIGHT_ROSE;
    ui.view = VIEW_MAIN;
    ui.show_art_when_available = true;
    ui.fallback_order = 0;

    snprintf(ui.now_playing.title, NAGHME_MAX_STR, "Song title");
    snprintf(ui.now_playing.artist, NAGHME_MAX_STR, "Artists name");
    snprintf(ui.now_playing.source_tag, sizeof(ui.now_playing.source_tag), "READY");
    ui.now_playing.progress = 0.28f;
    ui.now_playing.elapsed_sec = 64;
    ui.now_playing.duration_sec = 228;

    populate_sample_suggestions(&ui, "");

    int cols = 80, rows = 24;
    plat_term_get_size(&cols, &rows);
    tui_render(renderer, &ui, cols, rows);

    bool running = true;
    while (running) {
        KeyEvent ev;
        if (plat_term_poll_key(&ev, 100)) {
            if (ev.code == KEY_RESIZE) {
                plat_term_get_size(&cols, &rows);
                tui_invalidate(renderer);
                tui_render(renderer, &ui, cols, rows);
                continue;
            }

            if (ui.view == VIEW_SEARCH) {
                if (ev.code == KEY_ESC) {
                    ui.view = VIEW_MAIN;
                } else if (ev.code == KEY_UP) {
                    if (ui.selected_suggestion > 0) ui.selected_suggestion--;
                } else if (ev.code == KEY_DOWN) {
                    if (ui.selected_suggestion + 1 < ui.suggestion_count) ui.selected_suggestion++;
                } else if (ev.code == KEY_ENTER) {
                    const char *chosen = ui.suggestions[ui.selected_suggestion].title;
                    snprintf(ui.now_playing.title, NAGHME_MAX_STR, "%s", chosen);
                    snprintf(ui.now_playing.artist, NAGHME_MAX_STR, "Naghme Stream");
                    snprintf(ui.now_playing.source_tag, sizeof(ui.now_playing.source_tag), "SEARCH");
                    ui.now_playing.is_playing = true;
                    ui.view = VIEW_MAIN;
                } else if (ev.code == KEY_BACKSPACE) {
                    size_t len = strlen(ui.search_query);
                    if (len > 0) {
                        ui.search_query[len - 1] = '\0';
                        populate_sample_suggestions(&ui, ui.search_query);
                    }
                } else if (ev.code == KEY_CHAR && ev.ch < 128) {
                    size_t len = strlen(ui.search_query);
                    if (len + 1 < NAGHME_MAX_STR) {
                        ui.search_query[len] = (char)ev.ch;
                        ui.search_query[len + 1] = '\0';
                        populate_sample_suggestions(&ui, ui.search_query);
                    }
                }
            } else if (ui.view == VIEW_PREFERENCES) {
                if (ev.code == KEY_ESC) {
                    ui.view = VIEW_MAIN;
                } else if (ev.code == KEY_UP || (ev.code == KEY_CHAR && ev.ch == 'k')) {
                    if (ui.pref_selected > 0) ui.pref_selected--;
                } else if (ev.code == KEY_DOWN || (ev.code == KEY_CHAR && ev.ch == 'j')) {
                    if (ui.pref_selected < 2) ui.pref_selected++;
                } else if (ev.code == KEY_ENTER || (ev.code == KEY_CHAR && ev.ch == ' ')) {
                    if (ui.pref_selected == 0) {
                        ui.theme = (ui.theme == THEME_MIDNIGHT_ROSE)
                                   ? THEME_OBSIDIAN_NEON_ROSE
                                   : THEME_MIDNIGHT_ROSE;
                    } else if (ui.pref_selected == 1) {
                        ui.show_art_when_available = !ui.show_art_when_available;
                    } else if (ui.pref_selected == 2) {
                        ui.fallback_order = (ui.fallback_order == 0) ? 1 : 0;
                    }
                }
            } else if (ui.view == VIEW_AUTHOR) {
                if (ev.code == KEY_ESC || (ev.code == KEY_CHAR && ev.ch == 'a')) {
                    ui.view = VIEW_MAIN;
                }
            } else {
                /* VIEW_MAIN */
                if (ev.code == KEY_CHAR) {
                    if (ev.ch == 'q') {
                        running = false;
                    } else if (ev.ch == 's') {
                        ui.view = VIEW_SEARCH;
                    } else if (ev.ch == 'p') {
                        ui.view = VIEW_PREFERENCES;
                    } else if (ev.ch == 'a') {
                        ui.view = VIEW_AUTHOR;
                    } else if (ev.ch == 't') {
                        ui.theme = (ui.theme == THEME_MIDNIGHT_ROSE)
                                   ? THEME_OBSIDIAN_NEON_ROSE
                                   : THEME_MIDNIGHT_ROSE;
                    } else if (ev.ch == ' ') {
                        ui.now_playing.is_playing = !ui.now_playing.is_playing;
                    }
                } else if (ev.code == KEY_LEFT) {
                    ui.now_playing.progress -= 0.05f;
                    if (ui.now_playing.progress < 0.0f) ui.now_playing.progress = 0.0f;
                } else if (ev.code == KEY_RIGHT) {
                    ui.now_playing.progress += 0.05f;
                    if (ui.now_playing.progress > 1.0f) ui.now_playing.progress = 1.0f;
                }
            }

            tui_render(renderer, &ui, cols, rows);
        }
    }

    tui_destroy(renderer);
    plat_term_shutdown();
    return 0;
}
