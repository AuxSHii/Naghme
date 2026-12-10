#include "audio.h"
#include "library.h"
#include "platform.h"
#include "providers.h"
#include "tui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
#else
    #include <pthread.h>
#endif

// simple default switch: THEME_OBSIDIAN_NEON_ROSE or THEME_MIDNIGHT_ROSE
#define DEFAULT_THEME THEME_OBSIDIAN_NEON_ROSE

#define QUICK_REC_LIMIT     3
#define FULL_SEARCH_LIMIT  10
#define SEARCH_DEBOUNCE_MS  450
#define SEARCH_CACHE_SLOTS   8
#define URL_CACHE_SLOTS     12

typedef struct {
    char query[NAGHME_MAX_STR];
    int limit;
    NaghmeTrack results[NAGHME_MAX_SUGGESTIONS];
    int count;
    bool valid;
} SearchCacheEntry;

typedef struct {
    char locator[NAGHME_PATH_MAX];
    char ffmpeg_cmd[640];
    char direct_url[2048];
    uint64_t expires_ms;
    bool valid;
} UrlCacheEntry;

typedef struct {
    NaghmeLibrary *local_lib;
    char query[NAGHME_MAX_STR];
    int fallback_order;
    int limit;
    NaghmeTrack results[NAGHME_MAX_SUGGESTIONS];
    int result_count;
    volatile bool done;
} BgSearchJob;

typedef struct {
    NaghmeTrack track;
    uint32_t seq;
    char ffmpeg_cmd[640];
    char direct_url[2048];
    bool ok;
    volatile bool done;
} BgPlayJob;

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

    // backup path if user presses Esc while editing music_dir
    char edit_dir_backup[512];

    // search cache, debounce & background search state
    SearchCacheEntry cache[SEARCH_CACHE_SLOTS];
    int cache_next_slot;
    bool debounce_pending;
    uint64_t debounce_due_ms;
    bool bg_inflight;
    BgSearchJob bg_job;

    // async stream url resolver & cache
    UrlCacheEntry url_cache[URL_CACHE_SLOTS];
    int url_cache_next;
    uint32_t play_seq;
    bool play_resolving;
    BgPlayJob play_job;

    // auto-hiding volume hud timer & spinner tick
    uint64_t volume_hud_until_ms;
    uint64_t last_spinner_ms;
} NaghmeApp;

static const SearchCacheEntry *find_cached_search(const NaghmeApp *app, const char *query, int limit) {
    if (!app || !query || !query[0]) return NULL;
    for (int i = 0; i < SEARCH_CACHE_SLOTS; ++i) {
        const SearchCacheEntry *c = &app->cache[i];
        if (c->valid && c->limit == limit && strcmp(c->query, query) == 0) {
            return c;
        }
    }
    return NULL;
}

static void store_cached_search(NaghmeApp *app, const char *query, int limit,
                                const NaghmeTrack *results, int count) {
    if (!app || !query || !query[0] || !results || count <= 0) return;
    int slot = app->cache_next_slot % SEARCH_CACHE_SLOTS;
    app->cache_next_slot = (app->cache_next_slot + 1) % SEARCH_CACHE_SLOTS;

    SearchCacheEntry *c = &app->cache[slot];
    memset(c, 0, sizeof(*c));
    snprintf(c->query, sizeof(c->query), "%s", query);
    c->limit = limit;
    int n = count;
    if (n > NAGHME_MAX_SUGGESTIONS) n = NAGHME_MAX_SUGGESTIONS;
    for (int i = 0; i < n; ++i) {
        c->results[i] = results[i];
    }
    c->count = n;
    c->valid = true;
}

static const UrlCacheEntry *find_cached_url(const NaghmeApp *app, const char *locator) {
    if (!app || !locator || !locator[0]) return NULL;
    uint64_t now = plat_now_ms();
    for (int i = 0; i < URL_CACHE_SLOTS; ++i) {
        const UrlCacheEntry *u = &app->url_cache[i];
        if (u->valid && u->expires_ms > now && strcmp(u->locator, locator) == 0) {
            return u;
        }
    }
    return NULL;
}

static void store_cached_url(NaghmeApp *app, const char *locator,
                             const char *ffmpeg_cmd, const char *direct_url) {
    if (!app || !locator || !locator[0] || !ffmpeg_cmd || !direct_url) return;
    int slot = app->url_cache_next % URL_CACHE_SLOTS;
    app->url_cache_next = (app->url_cache_next + 1) % URL_CACHE_SLOTS;

    UrlCacheEntry *u = &app->url_cache[slot];
    memset(u, 0, sizeof(*u));
    snprintf(u->locator, sizeof(u->locator), "%s", locator);
    snprintf(u->ffmpeg_cmd, sizeof(u->ffmpeg_cmd), "%s", ffmpeg_cmd);
    snprintf(u->direct_url, sizeof(u->direct_url), "%s", direct_url);
    u->expires_ms = plat_now_ms() + (25ULL * 60ULL * 1000ULL); // 25 min
    u->valid = true;
}

#if defined(_WIN32)
static DWORD WINAPI bg_search_worker(LPVOID param) {
    BgSearchJob *job = (BgSearchJob *)param;
    if (job) {
        job->result_count = providers_collect_all_sources(
            job->local_lib,
            job->query,
            job->fallback_order,
            job->limit,
            job->results,
            NAGHME_MAX_SUGGESTIONS);
        job->done = true;
    }
    return 0;
}

static DWORD WINAPI bg_play_worker(LPVOID param) {
    BgPlayJob *job = (BgPlayJob *)param;
    if (job) {
        job->ok = providers_resolve_stream(
            &job->track,
            job->ffmpeg_cmd,
            sizeof(job->ffmpeg_cmd),
            job->direct_url,
            sizeof(job->direct_url));
        job->done = true;
    }
    return 0;
}
#else
static void *bg_search_worker(void *param) {
    BgSearchJob *job = (BgSearchJob *)param;
    if (job) {
        job->result_count = providers_collect_all_sources(
            job->local_lib,
            job->query,
            job->fallback_order,
            job->limit,
            job->results,
            NAGHME_MAX_SUGGESTIONS);
        job->done = true;
    }
    return NULL;
}

static void *bg_play_worker(void *param) {
    BgPlayJob *job = (BgPlayJob *)param;
    if (job) {
        job->ok = providers_resolve_stream(
            &job->track,
            job->ffmpeg_cmd,
            sizeof(job->ffmpeg_cmd),
            job->direct_url,
            sizeof(job->direct_url));
        job->done = true;
    }
    return NULL;
}
#endif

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
        snprintf(app->ui.suggestions[i].title, NAGHME_MAX_STR, "%s — %s",
                 t->title, t->artist);
        snprintf(app->ui.suggestions[i].artist, NAGHME_MAX_STR, "%s", t->artist);
        app->ui.suggestions[i].source_tag[0] = '\0';
        app->ui.suggestions[i].duration_str[0] = '\0';
        app->ui.suggestions[i].pure_audio = providers_is_pure_audio(t);
    }

}

static void launch_bg_search_with_limit(NaghmeApp *app, int limit) {
    if (!app || app->bg_inflight || !app->ui.search_query[0]) return;

    const SearchCacheEntry *cached = find_cached_search(app, app->ui.search_query, limit);
    if (cached && cached->count > 0) {
        for (int i = 0; i < cached->count; ++i) {
            app->search_tracks[i] = cached->results[i];
        }
        app->search_track_count = cached->count;
        app->ui.selected_suggestion = 0;
        app->ui.search_loading = false;
        app->ui.search_results_ready = true;
        sync_suggestions_to_ui(app);
        return;
    }

    memset(&app->bg_job, 0, sizeof(app->bg_job));
    app->bg_job.local_lib = app->local_lib;
    snprintf(app->bg_job.query, sizeof(app->bg_job.query), "%s", app->ui.search_query);
    app->bg_job.fallback_order = app->ui.fallback_order;
    app->bg_job.limit = limit;
    app->bg_job.done = false;
    app->bg_inflight = true;
    app->ui.search_loading = true;

#if defined(_WIN32)
    HANDLE th = CreateThread(NULL, 0, bg_search_worker, &app->bg_job, 0, NULL);
    if (th) {
        CloseHandle(th);
    } else {
        bg_search_worker(&app->bg_job);
    }
#else
    pthread_t th;
    if (pthread_create(&th, NULL, bg_search_worker, &app->bg_job) == 0) {
        pthread_detach(th);
    } else {
        bg_search_worker(&app->bg_job);
    }
#endif
}

static void on_query_edited(NaghmeApp *app) {
    if (!app) return;

    app->ui.search_results_ready = false;
    app->ui.search_loading = false;
    app->search_track_count = providers_collect_instant(
        app->local_lib,
        app->ui.search_query,
        app->search_tracks,
        NAGHME_MAX_SUGGESTIONS);
    app->ui.selected_suggestion = 0;
    sync_suggestions_to_ui(app);

    if (app->ui.live_recommendations && app->ui.search_query[0]) {
        const SearchCacheEntry *cached = find_cached_search(app, app->ui.search_query, QUICK_REC_LIMIT);
        if (cached && cached->count > 0) {
            int n = cached->count;
            if (n > NAGHME_MAX_SUGGESTIONS) n = NAGHME_MAX_SUGGESTIONS;
            for (int i = 0; i < n; ++i) {
                app->search_tracks[i] = cached->results[i];
            }
            app->search_track_count = n;
            app->ui.search_results_ready = true;
            sync_suggestions_to_ui(app);
            app->debounce_pending = false;
        } else {
            app->debounce_pending = true;
            app->debounce_due_ms = plat_now_ms() + SEARCH_DEBOUNCE_MS;
        }
    } else {
        app->debounce_pending = false;
    }
}

static void poll_background_search(NaghmeApp *app) {
    if (!app) return;

    if (app->debounce_pending && plat_now_ms() >= app->debounce_due_ms) {
        app->debounce_pending = false;
        launch_bg_search_with_limit(app, QUICK_REC_LIMIT);
    }

    if (app->bg_inflight && app->bg_job.done) {
        app->bg_inflight = false;

        if (app->bg_job.result_count > 0) {
            store_cached_search(app, app->bg_job.query, app->bg_job.limit,
                                app->bg_job.results, app->bg_job.result_count);
        }

        if (strcmp(app->bg_job.query, app->ui.search_query) == 0) {
            app->ui.search_loading = false;
            app->ui.search_results_ready = true;
            int n = app->bg_job.result_count;
            if (n > NAGHME_MAX_SUGGESTIONS) n = NAGHME_MAX_SUGGESTIONS;
            for (int i = 0; i < n; ++i) {
                app->search_tracks[i] = app->bg_job.results[i];
            }
            app->search_track_count = n;
            app->ui.selected_suggestion = 0;
            sync_suggestions_to_ui(app);
        }
    }
}

static void get_config_path(char *out_path, size_t cap) {
    char exe_dir[NAGHME_PATH_MAX];
    plat_get_exe_dir(exe_dir, sizeof(exe_dir));
#if defined(_WIN32)
    snprintf(out_path, cap, "%s\\naghme.cfg", exe_dir);
#else
    snprintf(out_path, cap, "%s/naghme.cfg", exe_dir);
#endif
}
static void save_preferences_config(const NaghmeApp *app) {
    if (!app) return;
    char cfg_path[NAGHME_PATH_MAX];
    get_config_path(cfg_path, sizeof(cfg_path));

    FILE *fp = fopen(cfg_path, "w");
    if (!fp) return;
    int art_mode = app->ui.album_art_mode;
    if (art_mode < 0 || art_mode > 2) {
        art_mode = app->ui.show_art_when_available ? 1 : 0;
    }
    fprintf(fp, "theme=%d\n", (int)app->ui.theme);
    fprintf(fp, "album_art_mode=%d\n", art_mode);
    fprintf(fp, "album_art=%d\n", art_mode != 0 ? 1 : 0);
    fprintf(fp, "fallback_order=%d\n", app->ui.fallback_order);
    fprintf(fp, "live_recs=%d\n", app->ui.live_recommendations ? 1 : 0);
    fprintf(fp, "music_dir=%s\n", app->ui.music_dir);
    fclose(fp);
}

static void load_preferences_config(NaghmeApp *app) {
    if (!app) return;
    char cfg_path[NAGHME_PATH_MAX];
    get_config_path(cfg_path, sizeof(cfg_path));

    FILE *fp = fopen(cfg_path, "r");
    if (!fp) return;

    char line[640];
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) {
            line[--len] = '\0';
        }
        if (strncmp(line, "theme=", 6) == 0) {
            int t = atoi(line + 6);
            app->ui.theme = (t == 1) ? THEME_MIDNIGHT_ROSE : THEME_OBSIDIAN_NEON_ROSE;
        } else if (strncmp(line, "album_art_mode=", 15) == 0) {
            int m = atoi(line + 15);
            if (m < 0 || m > 2) m = 1;
            app->ui.album_art_mode = m;
            app->ui.show_art_when_available = (m != 0);
        } else if (strncmp(line, "album_art=", 10) == 0) {
            bool on = (atoi(line + 10) != 0);
            app->ui.show_art_when_available = on;
            if (!on) {
                app->ui.album_art_mode = 0;
            } else if (app->ui.album_art_mode == 0) {
                app->ui.album_art_mode = 1;
            }
        } else if (strncmp(line, "fallback_order=", 15) == 0) {
            app->ui.fallback_order = (atoi(line + 15) == 1) ? 1 : 0;
        } else if (strncmp(line, "live_recs=", 10) == 0) {
            app->ui.live_recommendations = (atoi(line + 10) != 0);
        } else if (strncmp(line, "music_dir=", 10) == 0 && line[10]) {
            snprintf(app->ui.music_dir, sizeof(app->ui.music_dir), "%s", line + 10);
        }
    }
    fclose(fp);
}

static void activate_preference_row(NaghmeApp *app, TuiRenderer *renderer, int row) {
    if (!app) return;

    if (row == 0) {
        // row 0: color palette
        app->ui.theme = (app->ui.theme == THEME_OBSIDIAN_NEON_ROSE)
                            ? THEME_MIDNIGHT_ROSE
                            : THEME_OBSIDIAN_NEON_ROSE;
        save_preferences_config(app);
        if (renderer) tui_invalidate(renderer);
    } else if (row == 1) {
        // row 1: album art mode (0 = Off, 1 = Square, 2 = Circular)
        int cur = app->ui.album_art_mode;
        if (cur == 0 && app->ui.show_art_when_available) cur = 1;
        app->ui.album_art_mode = (cur + 1) % 3;
        app->ui.show_art_when_available = (app->ui.album_art_mode != 0);
        save_preferences_config(app);
        if (renderer) tui_invalidate(renderer);
    } else if (row == 2) {
        // row 2: source fallback order
        app->ui.fallback_order = (app->ui.fallback_order == 0) ? 1 : 0;
        save_preferences_config(app);
        on_query_edited(app);
    } else if (row == 3) {
        // row 3: live recommendations toggle (default Off)
        app->ui.live_recommendations = !app->ui.live_recommendations;
        save_preferences_config(app);
        on_query_edited(app);
        if (renderer) tui_invalidate(renderer);
    } else if (row == 4) {
        // row 4: start inline editing of local music folder path
        snprintf(app->edit_dir_backup, sizeof(app->edit_dir_backup), "%s", app->ui.music_dir);
        app->ui.editing_music_dir = true;
        if (renderer) tui_invalidate(renderer);
    }
}



static void rescan_local_library(NaghmeApp *app) {
    if (!app || !app->local_lib) return;
    lib_clear(app->local_lib);
    app->ui.local_track_count = 0;

    // strip surrounding quotes if user pasted a quoted path like "D:\Songs"
    size_t len = strlen(app->ui.music_dir);
    if (len >= 2 && app->ui.music_dir[0] == '"' && app->ui.music_dir[len - 1] == '"') {
        memmove(app->ui.music_dir, app->ui.music_dir + 1, len - 2);
        app->ui.music_dir[len - 2] = '\0';
    }

    if (app->ui.music_dir[0] && plat_dir_exists(app->ui.music_dir)) {
        app->ui.local_track_count = lib_scan_directory(app->local_lib, app->ui.music_dir);
    }
    on_query_edited(app);
}

static bool start_track(NaghmeApp *app, const NaghmeTrack *track) {
    if (!app || !track || !app->audio) return false;

    app->play_seq++;
    app->play_resolving = false;
    app->active_track = *track;
    app->has_active_track = true;

    snprintf(app->ui.now_playing.title, NAGHME_MAX_STR, "%s", track->title);
    snprintf(app->ui.now_playing.artist, NAGHME_MAX_STR, "%s", track->artist);
    app->ui.now_playing.source_tag[0] = '\0';
    app->ui.now_playing.progress = 0.0f;
    app->ui.now_playing.elapsed_sec = 0;
    app->ui.now_playing.duration_sec = track->duration_sec;

    // reset and load album/song cover art if enabled in Preferences
    app->ui.album_art.has_art = false;
    app->ui.album_art.rows = 0;
    if (app->ui.show_art_when_available) {
        providers_load_cover_art(track, &app->ui.album_art, 28, 12);
    }

    // 1. local hard-drive file: immediate playback
    if (track->source == TRACK_SOURCE_LOCAL && track->locator[0]) {
        bool ok = audio_play_file(app->audio, track->locator);
        if (!ok) {
            snprintf(app->ui.now_playing.source_tag, sizeof(app->ui.now_playing.source_tag), "ERR");
        }
        app->ui.now_playing.is_playing = ok;
        app->ui.now_playing.is_buffering = false;
        if (ok) app->ui.now_playing.duration_sec = audio_get_duration_sec(app->audio);
        return ok;
    }

    // 2. stream track with empty locator
    if (!track->locator[0]) {
        audio_stop(app->audio);
        snprintf(app->ui.now_playing.source_tag, sizeof(app->ui.now_playing.source_tag), "SOON");
        app->ui.now_playing.is_playing = false;
        app->ui.now_playing.is_buffering = false;
        return false;
    }

    // 3. check cached direct stream url first (instant start + seeking enabled!)
    const UrlCacheEntry *cached_u = find_cached_url(app, track->locator);
    if (cached_u) {
        bool ok = audio_play_stream_url(app->audio, cached_u->ffmpeg_cmd,
                                        cached_u->direct_url, 0, track->duration_sec);
        if (!ok) {
            snprintf(app->ui.now_playing.source_tag, sizeof(app->ui.now_playing.source_tag), "ERR");
        }
        app->ui.now_playing.is_playing = ok;
        app->ui.now_playing.is_buffering = ok;
        return ok;
    }

    // 4. resolve direct url in background thread so UI stays responsive
    audio_stop(app->audio);
    app->ui.now_playing.is_playing = true;
    app->ui.now_playing.is_buffering = true;

    memset(&app->play_job, 0, sizeof(app->play_job));
    app->play_job.track = *track;
    app->play_job.seq = app->play_seq;
    app->play_job.done = false;
    app->play_resolving = true;

#if defined(_WIN32)
    HANDLE th = CreateThread(NULL, 0, bg_play_worker, &app->play_job, 0, NULL);
    if (th) {
        CloseHandle(th);
    } else {
        bg_play_worker(&app->play_job);
    }
#else
    pthread_t th;
    if (pthread_create(&th, NULL, bg_play_worker, &app->play_job) == 0) {
        pthread_detach(th);
    } else {
        bg_play_worker(&app->play_job);
    }
#endif
    return true;
}

static void poll_background_playback(NaghmeApp *app) {
    if (!app || !app->play_resolving || !app->play_job.done) return;
    app->play_resolving = false;

    if (app->play_job.seq != app->play_seq) return;

    if (app->play_job.ok) {
        store_cached_url(app, app->play_job.track.locator,
                         app->play_job.ffmpeg_cmd, app->play_job.direct_url);
        bool ok = audio_play_stream_url(app->audio, app->play_job.ffmpeg_cmd,
                                        app->play_job.direct_url, 0,
                                        app->play_job.track.duration_sec);
        if (!ok) {
            app->ui.now_playing.is_playing = false;
            app->ui.now_playing.is_buffering = false;
            snprintf(app->ui.now_playing.source_tag, sizeof(app->ui.now_playing.source_tag), "ERR");
        }
    } else {
        app->ui.now_playing.is_playing = false;
        app->ui.now_playing.is_buffering = false;
        snprintf(app->ui.now_playing.source_tag, sizeof(app->ui.now_playing.source_tag), "NEED BIN");
    }
}

static void adjust_volume_with_hud(NaghmeApp *app, float delta) {
    if (!app || !app->audio) return;
    audio_set_volume(app->audio, audio_get_volume(app->audio) + delta);
    app->ui.volume = audio_get_volume(app->audio);
    app->ui.show_volume_hud = true;
    app->volume_hud_until_ms = plat_now_ms() + 1500;
}

static void sync_audio_progress(NaghmeApp *app) {
    if (!app || !app->audio) return;

    uint64_t now = plat_now_ms();
    if (app->ui.show_volume_hud && now >= app->volume_hud_until_ms) {
        app->ui.show_volume_hud = false;
    }

    if (app->ui.search_loading && now - app->last_spinner_ms >= 100) {
        app->last_spinner_ms = now;
        app->ui.spinner_frame = (app->ui.spinner_frame + 1) & 3;
    }

    if (app->play_resolving) {
        app->ui.now_playing.is_buffering = true;
        return;
    }

    if (audio_is_loaded(app->audio)) {
        if (audio_stream_failed(app->audio)) {
            audio_stop(app->audio);
            app->ui.now_playing.is_playing = false;
            app->ui.now_playing.is_buffering = false;
            snprintf(app->ui.now_playing.source_tag, sizeof(app->ui.now_playing.source_tag), "ERR");
            return;
        }

        app->ui.now_playing.is_playing = audio_is_playing(app->audio);
        app->ui.now_playing.is_buffering = audio_is_buffering(app->audio);
        app->ui.now_playing.progress = audio_get_progress(app->audio);
        app->ui.now_playing.elapsed_sec = audio_get_elapsed_sec(app->audio);
        int dur = audio_get_duration_sec(app->audio);
        if (dur > 0) {
            app->ui.now_playing.duration_sec = dur;
        }

        // only auto-advance if the track actually played at least 3 seconds
        if (audio_finished_track(app->audio) &&
            app->ui.now_playing.elapsed_sec >= 3 &&
            app->search_track_count > 0) {
            int next_idx = (app->ui.selected_suggestion + 1) % app->search_track_count;
            app->ui.selected_suggestion = next_idx;
            start_track(app, &app->search_tracks[next_idx]);
        }
    }
}

//main fxn

int main(void) {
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
    app.ui.album_art_mode = 1; // 0 = Off, 1 = Square, 2 = Circular
    app.ui.show_art_when_available = true;
    app.ui.fallback_order = 0;
    app.ui.live_recommendations = false; // off by default: type & press Enter

    // default to system Music folder unless overridden in naghme.cfg via Preferences
    plat_get_default_music_dir(app.ui.music_dir, sizeof(app.ui.music_dir));
    load_preferences_config(&app);
    if (app.ui.album_art_mode < 0 || app.ui.album_art_mode > 2) {
        app.ui.album_art_mode = app.ui.show_art_when_available ? 1 : 0;
    }
    app.ui.show_art_when_available = (app.ui.album_art_mode != 0);

    app.audio = audio_create();
    app.ui.volume = app.audio ? audio_get_volume(app.audio) : 0.35f;
    app.local_lib = lib_create();
    app.author_track_count = providers_load_author_tracks(
        app.author_tracks, NAGHME_MAX_SUGGESTIONS);

    rescan_local_library(&app);
    app.debounce_pending = false;

    if (app.ui.local_track_count > 0 && app.local_lib->count > 0) {
        start_track(&app, &app.local_lib->tracks[0]);
        audio_set_paused(app.audio, true);
        app.ui.now_playing.is_playing = false;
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
        bool got_key = plat_term_poll_key(&ev, 50);

        if (got_key) {
            if (ev.code == KEY_RESIZE) {
                plat_term_get_size(&cols, &rows);
                tui_invalidate(renderer);
            } else if (app.ui.view == VIEW_SEARCH) {
                if (ev.code == KEY_ESC) {
                    app.debounce_pending = false;
                    app.ui.search_loading = false;
                    app.ui.view = VIEW_MAIN;
                    tui_invalidate(renderer);
                } else if (ev.code == KEY_UP) {
                    if (app.ui.selected_suggestion > 0) app.ui.selected_suggestion--;
                } else if (ev.code == KEY_DOWN) {
                    if (app.ui.selected_suggestion + 1 < app.ui.suggestion_count) {
                        app.ui.selected_suggestion++;
                    }
                } else if (ev.code == KEY_ENTER) {
                    if (!app.ui.live_recommendations && !app.ui.search_results_ready && app.ui.search_query[0]) {
                        app.search_track_count = 0;
                        app.ui.suggestion_count = 0;
                        app.ui.selected_suggestion = 0;
                        app.debounce_pending = false;
                        launch_bg_search_with_limit(&app, FULL_SEARCH_LIMIT);
                        tui_invalidate(renderer);
                    } else {
                        if (app.ui.selected_suggestion >= 0 &&
                            app.ui.selected_suggestion < app.search_track_count) {
                            start_track(&app, &app.search_tracks[app.ui.selected_suggestion]);
                        }
                        app.debounce_pending = false;
                        app.ui.search_loading = false;
                        app.ui.view = VIEW_MAIN;
                        tui_invalidate(renderer);
                    }
                } else if (ev.code == KEY_TAB || (ev.code == KEY_CHAR && ev.ch == '/')) {
                    if (app.ui.search_query[0]) {
                        app.debounce_pending = false;
                        launch_bg_search_with_limit(&app, FULL_SEARCH_LIMIT);
                    }

                } else if (ev.code == KEY_BACKSPACE) {
                    size_t len = strlen(app.ui.search_query);
                    if (len > 0) {
                        app.ui.search_query[len - 1] = '\0';
                        on_query_edited(&app);
                    }
                } else if (ev.code == KEY_CHAR && ev.ch < 128) {
                    size_t len = strlen(app.ui.search_query);
                    if (len + 1 < NAGHME_MAX_STR) {
                        app.ui.search_query[len] = (char)ev.ch;
                        app.ui.search_query[len + 1] = '\0';
                        on_query_edited(&app);
                    }
                }
            } else if (app.ui.view == VIEW_PREFERENCES) {
                if (app.ui.editing_music_dir) {
                    // inline path editing inside Preferences -> Music Folder (row 4)
                    if (ev.code == KEY_ESC) {
                        snprintf(app.ui.music_dir, sizeof(app.ui.music_dir), "%s", app.edit_dir_backup);
                        app.ui.editing_music_dir = false;
                        tui_invalidate(renderer);
                    } else if (ev.code == KEY_ENTER) {
                        app.ui.editing_music_dir = false;
                        rescan_local_library(&app);
                        save_preferences_config(&app);
                        tui_invalidate(renderer);
                    } else if (ev.code == KEY_BACKSPACE) {
                        size_t len = strlen(app.ui.music_dir);
                        if (len > 0) {
                            app.ui.music_dir[len - 1] = '\0';
                        }
                    } else if (ev.code == KEY_CHAR && ev.ch < 128) {
                        size_t len = strlen(app.ui.music_dir);
                        if (len + 1 < sizeof(app.ui.music_dir)) {
                            app.ui.music_dir[len] = (char)ev.ch;
                            app.ui.music_dir[len + 1] = '\0';
                        }
                    }
                } else {
                    if (ev.code == KEY_ESC) {
                        app.ui.view = VIEW_MAIN;
                        tui_invalidate(renderer);
                    } else if (ev.code == KEY_UP || (ev.code == KEY_CHAR && ev.ch == 'k')) {
                        if (app.ui.pref_selected > 0) app.ui.pref_selected--;
                    } else if (ev.code == KEY_DOWN || (ev.code == KEY_CHAR && ev.ch == 'j')) {
                        if (app.ui.pref_selected < 4) app.ui.pref_selected++;
                    } else if (ev.code == KEY_ENTER || (ev.code == KEY_CHAR && ev.ch == ' ')) {
                        activate_preference_row(&app, renderer, app.ui.pref_selected);
                    } else if (ev.code == KEY_CHAR && ev.ch >= '1' && ev.ch <= '5') {
                        int idx = (int)(ev.ch - '1');
                        app.ui.pref_selected = idx;
                        activate_preference_row(&app, renderer, idx);
                    }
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
                // main view universal playback controls (local, yt, author)

                if (ev.code == KEY_CHAR) {
                    if (ev.ch == 'q') {
                        running = false;
                    } else if (ev.ch == 's') {
                        app.ui.search_results_ready = false;
                        app.ui.search_loading = false;
                        app.search_track_count = providers_collect_instant(
                            app.local_lib, app.ui.search_query,
                            app.search_tracks, NAGHME_MAX_SUGGESTIONS);
                        app.ui.selected_suggestion = 0;
                        sync_suggestions_to_ui(&app);
                        app.ui.view = VIEW_SEARCH;
                        tui_invalidate(renderer);
                    } else if (ev.ch == 'p') {
                        app.ui.pref_selected = 0;
                        app.ui.editing_music_dir = false;
                        app.ui.view = VIEW_PREFERENCES;
                        tui_invalidate(renderer);
                    } else if (ev.ch == 'a') {
                        app.ui.view = VIEW_AUTHOR;
                        tui_invalidate(renderer);
                    } else if (ev.ch == 't') {
                        activate_preference_row(&app, renderer, 0);
                    } else if (ev.ch == ' ') {
                        if (app.audio && audio_is_loaded(app.audio)) {
                            audio_toggle_pause(app.audio);
                            app.ui.now_playing.is_playing = audio_is_playing(app.audio);
                        } else {
                            app.ui.now_playing.is_playing = !app.ui.now_playing.is_playing;
                        }
                    } else if (ev.ch == '+' || ev.ch == '=') {
                        adjust_volume_with_hud(&app, 0.02f);
                    } else if (ev.ch == '-' || ev.ch == '_') {
                        adjust_volume_with_hud(&app, -0.02f);
                    }
                } else if (ev.code == KEY_UP) {
                    adjust_volume_with_hud(&app, 0.02f);
                } else if (ev.code == KEY_DOWN) {
                    adjust_volume_with_hud(&app, -0.02f);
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

        poll_background_search(&app);
        poll_background_playback(&app);
        sync_audio_progress(&app);
        tui_render(renderer, &app.ui, cols, rows);
    }

    audio_destroy(app.audio);
    lib_destroy(app.local_lib);
    tui_destroy(renderer);
    plat_term_shutdown();
    return 0;
}
