#include "providers.h"
#include "platform.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_tools_checked = 0;
static char g_ytdlp_cmd[640] = {0};
static char g_ffmpeg_cmd[640] = {0};

static void ensure_tools_resolved(void) {
    if (g_tools_checked) return;
    g_tools_checked = 1;
    plat_resolve_tool("yt-dlp", g_ytdlp_cmd, sizeof(g_ytdlp_cmd));
    plat_resolve_tool("ffmpeg", g_ffmpeg_cmd, sizeof(g_ffmpeg_cmd));
}

static void sanitize_line(char *s) {
    if (!s) return;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' || s[len - 1] == ' ')) {
        s[--len] = '\0';
    }
    for (size_t i = 0; i < len; ++i) {
        if ((unsigned char)s[i] < 32 && s[i] != '\t') {
            s[i] = ' ';
        }
    }
}

static bool extract_json_str(const char *json, const char *key,
                             char *out_val, size_t out_cap) {
    if (!json || !key || !out_val || out_cap == 0) return false;
    out_val[0] = '\0';

    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);

    const char *p = strstr(json, pattern);
    if (!p) return false;
    p += strlen(pattern);

    while (*p && (*p == ' ' || *p == '\t' || *p == ':')) p++;
    if (*p != '"') return false;
    p++;

    size_t idx = 0;
    while (*p && *p != '"' && idx + 1 < out_cap) {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
                case 'n': out_val[idx++] = ' '; break;
                case 'r': break;
                case 't': out_val[idx++] = ' '; break;
                default:  out_val[idx++] = *p; break;
            }
            p++;
        } else {
            out_val[idx++] = *p++;
        }
    }
    out_val[idx] = '\0';
    return out_val[0] != '\0';
}

static int extract_json_int(const char *json, const char *key) {
    if (!json || !key) return 0;
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *p = strstr(json, pattern);
    if (!p) return 0;
    p += strlen(pattern);
    while (*p && (*p == ' ' || *p == '\t' || *p == ':')) p++;
    return atoi(p);
}

static bool already_present(const NaghmeTrack *list, int count,
                            const char *title, const char *locator) {
    for (int i = 0; i < count; ++i) {
        if (locator && locator[0] && list[i].locator[0] &&
            strcmp(list[i].locator, locator) == 0) {
            return true;
        }
        if (title && title[0] && list[i].title[0] &&
            strcmp(list[i].title, title) == 0) {
            return true;
        }
    }
    return false;
}

static int add_local_matches(const NaghmeLibrary *local_lib, const char *query,
                             NaghmeTrack *out_results, int count, int max_results) {
    if (!local_lib || count >= max_results) return count;

    const NaghmeTrack *matches[16];
    int n = lib_search(local_lib, query, matches, 16);
    for (int i = 0; i < n && count < max_results; ++i) {
        if (!already_present(out_results, count, matches[i]->title, matches[i]->locator)) {
            out_results[count++] = *matches[i];
        }
    }
    return count;
}

static int add_youtube_results(const char *query, NaghmeTrack *out_results,
                               int count, int max_results) {
    if (!query || !query[0] || count >= max_results) return count;
    ensure_tools_resolved();
    if (!g_ytdlp_cmd[0]) return count;

    char safe_q[256];
    size_t k = 0;
    for (size_t i = 0; query[i] && k + 1 < sizeof(safe_q); ++i) {
        char c = query[i];
        if (c == '"' || c == '\\' || c == '\n' || c == '\r' || c == '&' || c == '|') c = ' ';
        safe_q[k++] = c;
    }
    safe_q[k] = '\0';

    char cmd[1024];
#if defined(_WIN32)
    snprintf(cmd, sizeof(cmd), "%s --no-warnings --flat-playlist -j \"ytsearch6:%s\" 2>nul",
             g_ytdlp_cmd, safe_q);
#else
    snprintf(cmd, sizeof(cmd), "%s --no-warnings --flat-playlist -j \"ytsearch6:%s\" 2>/dev/null",
             g_ytdlp_cmd, safe_q);
#endif

    char *raw = (char *)malloc(65536);
    if (!raw) return count;

    if (plat_run_capture(cmd, raw, 65536) == 0 && raw[0]) {
        char *line = strtok(raw, "\n");
        while (line && count < max_results) {
            char title[NAGHME_META_MAX] = {0};
            char uploader[NAGHME_META_MAX] = {0};
            char url[NAGHME_PATH_MAX] = {0};
            char id[128] = {0};

            extract_json_str(line, "title", title, sizeof(title));
            extract_json_str(line, "uploader", uploader, sizeof(uploader));
            extract_json_str(line, "url", url, sizeof(url));
            extract_json_str(line, "id", id, sizeof(id));
            int dur = extract_json_int(line, "duration");

            if (!url[0] && id[0]) {
                snprintf(url, sizeof(url), "https://music.youtube.com/watch?v=%s", id);
            }
            if (!uploader[0]) {
                snprintf(uploader, sizeof(uploader), "YouTube Music");
            }

            sanitize_line(title);
            sanitize_line(uploader);

            if (title[0] && url[0] &&
                !already_present(out_results, count, title, url)) {
                NaghmeTrack t;
                memset(&t, 0, sizeof(t));
                snprintf(t.title, sizeof(t.title), "%s", title);
                snprintf(t.artist, sizeof(t.artist), "%s", uploader);
                snprintf(t.locator, sizeof(t.locator), "%s", url);
                t.source = TRACK_SOURCE_YOUTUBE;
                t.duration_sec = dur;
                out_results[count++] = t;
            }

            line = strtok(NULL, "\n");
        }
    }

    free(raw);
    return count;
}

int providers_collect_instant(const NaghmeLibrary *local_lib,
                              const char *query,
                              NaghmeTrack *out_results,
                              int max_results) {
    if (!out_results || max_results <= 0) return 0;
    int count = add_local_matches(local_lib, query, out_results, 0, max_results);

    if (count == 0 && (!query || !query[0])) {
        count = providers_load_author_tracks(out_results, max_results);
    }
    return count;
}

int providers_collect_all_sources(const NaghmeLibrary *local_lib,
                                  const char *query,
                                  int fallback_order,
                                  NaghmeTrack *out_results,
                                  int max_results) {
    (void)fallback_order;
    if (!out_results || max_results <= 0) return 0;
    int count = add_local_matches(local_lib, query, out_results, 0, max_results);

    if (query && query[0] && count < max_results) {
        count = add_youtube_results(query, out_results, count, max_results);
    }
    return count;
}

int providers_load_author_tracks(NaghmeTrack *out_tracks, int max_tracks) {
    if (!out_tracks || max_tracks <= 0) return 0;

    static const NaghmeTrack starter_author_tracks[] = {
        {
            .title = "Nightfall Over Dera",
            .artist = "AuxSHii",
            .locator = "",
            .source = TRACK_SOURCE_AUTHOR,
            .duration_sec = 0
        },
        {
            .title = "Obsidian Telemetry",
            .artist = "AuxSHii",
            .locator = "",
            .source = TRACK_SOURCE_AUTHOR,
            .duration_sec = 0
        },
        {
            .title = "Rose & Orchid Static",
            .artist = "AuxSHii",
            .locator = "",
            .source = TRACK_SOURCE_AUTHOR,
            .duration_sec = 0
        }
    };

    int total = (int)(sizeof(starter_author_tracks) / sizeof(starter_author_tracks[0]));
    if (total > max_tracks) total = max_tracks;

    for (int i = 0; i < total; ++i) {
        out_tracks[i] = starter_author_tracks[i];
    }
    return total;
}

bool providers_prepare_playback(const NaghmeTrack *track,
                                char *out_target,
                                int target_cap,
                                bool *out_is_pipe_cmd) {
    if (!track || !out_target || target_cap <= 0 || !out_is_pipe_cmd) return false;
    out_target[0] = '\0';
    *out_is_pipe_cmd = false;

    if (!track->locator[0]) return false;

    // 1. local hard-drive file: open directly with miniaudio
    if (track->source == TRACK_SOURCE_LOCAL) {
        snprintf(out_target, (size_t)target_cap, "%s", track->locator);
        *out_is_pipe_cmd = false;
        return true;
    }

    // 2. online youtube / youtube music stream: pipe yt-dlp -> ffmpeg raw s16le 44.1khz stereo pcm
    ensure_tools_resolved();
    if (g_ytdlp_cmd[0] && g_ffmpeg_cmd[0]) {
#if defined(_WIN32)
        snprintf(out_target, (size_t)target_cap,
                 "%s --no-warnings -f \"bestaudio/best\" -o - \"%s\" 2>nul | %s -v quiet -i pipe:0 -f s16le -ac 2 -ar 44100 pipe:1 2>nul",
                 g_ytdlp_cmd, track->locator, g_ffmpeg_cmd);
#else
        snprintf(out_target, (size_t)target_cap,
                 "%s --no-warnings -f \"bestaudio/best\" -o - \"%s\" 2>/dev/null | %s -v quiet -i pipe:0 -f s16le -ac 2 -ar 44100 pipe:1 2>/dev/null",
                 g_ytdlp_cmd, track->locator, g_ffmpeg_cmd);
#endif
        *out_is_pipe_cmd = true;
        return true;
    }

    // 3. direct http audio url fallback
    if (strncmp(track->locator, "http://", 7) == 0 ||
        strncmp(track->locator, "https://", 8) == 0) {
        snprintf(out_target, (size_t)target_cap, "%s", track->locator);
        *out_is_pipe_cmd = false;
        return true;
    }

    return false;
}
