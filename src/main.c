#include "audio.h"
#include "library.h"
#include "platform.h"
#include "providers.h"
#include "tui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// simple default switch: THEME_OBSIDIAN_NEON_ROSE or THEME_MIDNIGHT_ROSE
#define DEFAULT_THEME THEME_OBSIDIAN_NEON_ROSE

typedef struct {
    NaghmeUiState ui;
    AudioEngine *audio;
    NaghmeLibrary *local_lib;

    NaghmeTrack search_tracks[NAGHME_MAX_SUGGESTIONS];
    int search_track_count;

    NaghmeTrack author_tracks[NAGHME_MAX_SUGGESTIONS];
    int author_track_count;
    int author_selected;

    NaghmeTrack active_track;
    bool has_active_track;
    char status_note[128];
} NaghmeApp;

static const char *source_badge_str(TrackSourceType src) {
    switch (src) {
        case TRACK_SOURCE_LOCAL:   return "LOC";
        case TRACK_SOURCE_YOUTUBE: return "YT";
        case TRACK_SOURCE_ARCHIVE: return "NET";
        case TRACK_SOURCE_AUTHOR:  return "AUTHOR";
        default:                   return "TRACK";
    }
}

static void sync_suggestions_to_ui(NaghmeApp *app) {
    if (!app) return;
    app->ui.suggestion_count = app->search_track_count;
    if (app->ui.selected_suggestion >= app->ui.suggestion_count) {
        app->ui.selected_suggestion = 0;
    }

    for (int i = 0; i < app->search_track_count && i < NAGHME_MAX_SUGGESTIONS; ++i) {
        const NaghmeTrack *t = &app->search_tracks[i];
        snprintf(app->ui.suggestions[i].title, NAGHME_MAX_STR, "[%s] %s — %s",
                 source_badge_str(t->source), t->title, t->artist);
        snprintf(app->ui.suggestions[i].artist, NAGHME_MAX_STR, "%s", t->artist);
        snprintf(app->ui.suggestions[i].source_tag, sizeof(app->ui.suggestions[i].source_tag),
                 "%s", source_badge_str(t->source));
        app->ui.suggestions[i].duration_str[0] = '\0';
    }
}

static void run_search(NaghmeApp *app) {
    if (!app) return;
    app->search_track_count = providers_search(
        app->local_lib,
        app->ui.search_query,
        app->ui.fallback_order,
        app->search_tracks,
        NAGHME_MAX_SUGGESTIONS);
    app->ui.selected_suggestion = 0;
    sync_suggestions_to_ui(app);
}

static bool start_track(NaghmeApp *app, const NaghmeTrack *track) {
    if (!app || !track) return false;

    char playable[1024] = {0};
    bool resolved = providers_resolve_playable(track, playable, sizeof(playable));

    if (resolved && app->audio && audio_play_file(app->audio, playable)) {
        app->active_track = *track;
        app->has_active_track = true;
        snprintf(app->ui.now_playing.title, NAGHME_MAX_STR, "%s", track->title);
        snprintf(app->ui.now_playing.artist, NAGHME_MAX_STR, "%s", track->artist);
        snprintf(app->ui.now_playing.source_tag, sizeof(app->ui.now_playing.source_tag),
                 "%s", source_badge_str(track->source));
        app->ui.now_playing.is_playing = true;
        app->ui.now_playing.progress = 0.0f;
        app->ui.now_playing.elapsed_sec = 0;
        app->ui.now_playing.duration_sec = audio_get_duration_sec(app->audio);
        snprintf(app->status_note, sizeof(app->status_note), "playing");
        return true;
    }

    // show selection in ui even if no playable stream/file is attached yet (such as starter author demos)
    app->active_track = *track;
    app->has_active_track = true;
    snprintf(app->ui.now_playing.title, NAGHME_MAX_STR, "%s", track->title);
    snprintf(app->ui.now_playing.artist, NAGHME_MAX_STR, "%s", track->artist);
    snprintf(app->ui.now_playing.source_tag, sizeof(app->ui.now_playing.source_tag),
             track->locator[0] ? "UNPLAYABLE" : "SOON");
    app->ui.now_playing.is_playing = false;
    app->ui.now_playing.progress = 0.0f;
    app->ui.now_playing.elapsed_sec = 0;
    app->ui.now_playing.duration_sec = 0;
    snprintf(app->status_note, sizeof(app->status_note),
             track->locator[0] ? "could not open audio stream" : "awaiting hosted track url");
    return false;
}

static void toggle_preference_row(NaghmeApp *app, TuiRenderer *renderer, int row) {
    if (!app) return;

    if (row == 0) {
        // row 0: color palette only
        app->ui.theme = (app->ui.theme == THEME_OBSIDIAN_NEON_ROSE)
                            ? THEME_MIDNIGHT_ROSE
                            : THEME_OBSIDIAN_NEON_ROSE;
        if (renderer) tui_invalidate(renderer);
    } else if (row == 1) {
        // row 1: album art visibility only
        app->ui.show_art_when_available = !app->ui.show_art_when_available;
        if (renderer) tui_invalidate(renderer);
    } else if (row == 2) {
        // row 2: source fallback order only
        app->ui.fallback_order = (app->ui.fallback_order == 0) ? 1 : 0;
        run_search(app);
    }
}

static void sync_audio_progress(NaghmeApp *app) {
    if (!app || !app->audio) return;

    if (audio_is_loaded(app->audio)) {
        app->ui.now_playing.is_playing = audio_is_playing(app->audio);
        app->ui.now_playing.progress = audio_get_progress(app->audio);
        app->ui.now_playing.elapsed_sec = audio_get_elapsed_sec(app->audio);
        int dur = audio_get_duration_sec(app->audio);
        if (dur > 0) {
            app->ui.now_playing.duration_sec = dur;
        }

        // auto-advance to next local/search track when finished
        if (audio_finished_track(app->audio) && app->search_track_count > 0) {
            int next_idx = (app->ui.selected_suggestion + 1) % app->search_track_count;
            app->ui.selected_suggestion = next_idx;
            start_track(app, &app->search_tracks[next_idx]);
        }
    }
}

int main(int argc, char **argv) {
    if (!plat_term_init()) {
        fprintf(stderr, "failed to initialize terminal.\n");
        return 1;
    }

    TuiRenderer *renderer = tui_create();
    if (!renderer) {
        plat_term_shutdown();
        return 1;
    }

    NaghmeApp app;
    memset(&app, 0, sizeof(app));

    app.ui.theme = DEFAULT_THEME;
    app.ui.view = VIEW_MAIN;
    app.ui.pref_selected = 0;
    app.ui.show_art_when_available = true;
    app.ui.fallback_order = 0;

    app.audio = audio_create();
    app.local_lib = lib_create();
    app.author_track_count = providers_load_author_tracks(
        app.author_tracks, NAGHME_MAX_SUGGESTIONS);

    // scan custom directory from argv[1] or default music folder
    char music_dir[NAGHME_PATH_MAX];
    if (argc > 1 && argv[1] && argv[1][0]) {
        snprintf(music_dir, sizeof(music_dir), "%s", argv[1]);
    } else {
        plat_get_default_music_dir(music_dir, sizeof(music_dir));
    }

    int scanned = 0;
    if (app.local_lib && plat_dir_exists(music_dir)) {
        scanned = lib_scan_directory(app.local_lib, music_dir);
    }

    run_search(&app);

    if (scanned > 0 && app.local_lib->count > 0) {
        start_track(&app, &app.local_lib->tracks[0]);
        audio_set_paused(app.audio, true);
        app.ui.now_playing.is_playing = false;
        snprintf(app.status_note, sizeof(app->status_note), "scanned %d local tracks", scanned);
    } else {
        snprintf(app.ui.now_playing.title, NAGHME_MAX_STR, "Song title");
        snprintf(app.ui.now_playing.artist, NAGHME_MAX_STR, "Artists name");
        snprintf(app.ui.now_playing.source_tag, sizeof(app.ui.now_playing.source_tag), "READY");
        app.ui.now_playing.progress = 0.0f;
        app.ui.now_playing.elapsed_sec = 0;
        app.ui.now_playing.duration_sec = 0;
    }

    int cols = 80, rows = 24;
    plat_term_get_size(&cols, &rows);
    tui_invalidate(renderer);
    tui_render(renderer, &app.ui, cols, rows);

    bool running = true;
    while (running) {
        KeyEvent ev;
        bool got_key = plat_term_poll_key(&ev, 100);

        if (got_key) {
            if (ev.code == KEY_RESIZE) {
                plat_term_get_size(&cols, &rows);
                tui_invalidate(renderer);
            } else if (app.ui.view == VIEW_SEARCH) {
                if (ev.code == KEY_ESC) {
                    app.ui.view = VIEW_MAIN;
                    tui_invalidate(renderer);
                } else if (ev.code == KEY_UP) {
                    if (app.ui.selected_suggestion > 0) app.ui.selected_suggestion--;
                } else if (ev.code == KEY_DOWN) {
                    if (app.ui.selected_suggestion + 1 < app.ui.suggestion_count) {
                        app.ui.selected_suggestion++;
                    }
                } else if (ev.code == KEY_ENTER) {
                    if (app.ui.selected_suggestion >= 0 &&
                        app.ui.selected_suggestion < app.search_track_count) {
                        start_track(&app, &app.search_tracks[app.ui.selected_suggestion]);
                    }
                    app.ui.view = VIEW_MAIN;
                    tui_invalidate(renderer);
                } else if (ev.code == KEY_BACKSPACE) {
                    size_t len = strlen(app.ui.search_query);
                    if (len > 0) {
                        app.ui.search_query[len - 1] = '\0';
                        run_search(&app);
                    }
                } else if (ev.code == KEY_CHAR && ev.ch < 128) {
                    size_t len = strlen(app.ui.search_query);
                    if (len + 1 < NAGHME_MAX_STR) {
                        app.ui.search_query[len] = (char)ev.ch;
                        app.ui.search_query[len + 1] = '\0';
                        run_search(&app);
                    }
                }
            } else if (app.ui.view == VIEW_PREFERENCES) {
                if (ev.code == KEY_ESC) {
                    app.ui.view = VIEW_MAIN;
                    tui_invalidate(renderer);
                } else if (ev.code == KEY_UP || (ev.code == KEY_CHAR && ev.ch == 'k')) {
                    if (app.ui.pref_selected > 0) app.ui.pref_selected--;
                } else if (ev.code == KEY_DOWN || (ev.code == KEY_CHAR && ev.ch == 'j')) {
                    if (app.ui.pref_selected < 2) app.ui.pref_selected++;
                } else if (ev.code == KEY_ENTER || (ev.code == KEY_CHAR && ev.ch == ' ')) {
                    toggle_preference_row(&app, renderer, app.ui.pref_selected);
                } else if (ev.code == KEY_CHAR && ev.ch >= '1' && ev.ch <= '3') {
                    int idx = (int)(ev.ch - '1');
                    app.ui.pref_selected = idx;
                    toggle_preference_row(&app, renderer, idx);
                }
            } else if (app.ui.view == VIEW_AUTHOR) {
                if (ev.code == KEY_ESC || (ev.code == KEY_CHAR && ev.ch == 'a')) {
                    app.ui.view = VIEW_MAIN;
                    tui_invalidate(renderer);
                } else if (ev.code == KEY_UP || (ev.code == KEY_CHAR && ev.ch == 'k')) {
                    if (app.author_selected > 0) app.author_selected--;
                } else if (ev.code == KEY_DOWN || (ev.code == KEY_CHAR && ev.ch == 'j')) {
                    if (app.author_selected + 1 < app.author_track_count) app.author_selected++;
                } else if (ev.code == KEY_ENTER) {
                    if (app.author_selected >= 0 &&
                        app.author_selected < app.author_track_count) {
                        start_track(&app, &app.author_tracks[app.author_selected]);
                    }
                    app.ui.view = VIEW_MAIN;
                    tui_invalidate(renderer);
                }
            } else {
                // main view keybindings
                if (ev.code == KEY_CHAR) {
                    if (ev.ch == 'q') {
                        running = false;
                    } else if (ev.ch == 's') {
                        app.ui.view = VIEW_SEARCH;
                        tui_invalidate(renderer);
                    } else if (ev.ch == 'p') {
                        app.ui.pref_selected = 0;
                        app.ui.view = VIEW_PREFERENCES;
                        tui_invalidate(renderer);
                    } else if (ev.ch == 'a') {
                        app.ui.view = VIEW_AUTHOR;
                        tui_invalidate(renderer);
                    } else if (ev.ch == 't') {
                        toggle_preference_row(&app, renderer, 0);
                    } else if (ev.ch == ' ') {
                        if (app.audio && audio_is_loaded(app.audio)) {
                            audio_toggle_pause(app.audio);
                            app.ui.now_playing.is_playing = audio_is_playing(app.audio);
                        } else {
                            app.ui.now_playing.is_playing = !app.ui.now_playing.is_playing;
                        }
                    } else if (ev.ch == '+' || ev.ch == '=') {
                        if (app.audio) audio_set_volume(app.audio, audio_get_volume(app.audio) + 0.08f);
                    } else if (ev.ch == '-' || ev.ch == '_') {
                        if (app.audio) audio_set_volume(app.audio, audio_get_volume(app.audio) - 0.08f);
                    }
                } else if (ev.code == KEY_LEFT) {
                    if (app.audio && audio_is_loaded(app.audio)) {
                        audio_seek_delta_sec(app.audio, -5.0f);
                    } else {
                        app.ui.now_playing.progress -= 0.05f;
                        if (app.ui.now_playing.progress < 0.0f) app.ui.now_playing.progress = 0.0f;
                    }
                } else if (ev.code == KEY_RIGHT) {
                    if (app.audio && audio_is_loaded(app.audio)) {
                        audio_seek_delta_sec(app.audio, 5.0f);
                    } else {
                        app.ui.now_playing.progress += 0.05f;
                        if (app.ui.now_playing.progress > 1.0f) app.ui.now_playing.progress = 1.0f;
                    }
                }
            }
        }

        sync_audio_progress(&app);
        tui_render(renderer, &app.ui, cols, rows);
    }

    audio_destroy(app.audio);
    lib_destroy(app.local_lib);
    tui_destroy(renderer);
    plat_term_shutdown();
    return 0;
}
