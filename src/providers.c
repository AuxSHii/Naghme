#include "providers.h"
#include "platform.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// url-encodes spaces and basic symbols for simple http search queries
static void url_encode_query(const char *src, char *dst, size_t dst_cap) {
    if (!src || !dst || dst_cap == 0) return;
    size_t pos = 0;

    for (size_t i = 0; src[i] && pos + 4 < dst_cap; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[pos++] = (char)c;
        } else if (c == ' ') {
            dst[pos++] = '+';
        } else {
            int n = snprintf(dst + pos, dst_cap - pos, "%%%02X", (unsigned int)c);
            if (n > 0) pos += (size_t)n;
        }
    }
    dst[pos] = '\0';
}

// strips control characters and newlines from captured command output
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

// extracts a string value for "key":"value" from a json snippet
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

static int search_local_step(const NaghmeLibrary *local_lib, const char *query,
                             NaghmeTrack *out_results, int cur_count, int max_results) {
    if (!local_lib || cur_count >= max_results) return cur_count;

    const NaghmeTrack *matches[16];
    int n = lib_search(local_lib, query, matches, 16);
    for (int i = 0; i < n && cur_count < max_results; ++i) {
        if (!already_present(out_results, cur_count, matches[i]->title, matches[i]->locator)) {
            out_results[cur_count++] = *matches[i];
        }
    }
    return cur_count;
}

// searches youtube via yt-dlp flat json output if available on path
static int search_youtube_step(const char *query, NaghmeTrack *out_results,
                               int cur_count, int max_results) {
    if (!query || !query[0] || cur_count >= max_results) return cur_count;
    if (!plat_command_exists("yt-dlp")) return cur_count;

    char safe_q[256];
    size_t k = 0;
    for (size_t i = 0; query[i] && k + 1 < sizeof(safe_q); ++i) {
        char c = query[i];
        if (c == '"' || c == '\\' || c == '\n' || c == '\r') c = ' ';
        safe_q[k++] = c;
    }
    safe_q[k] = '\0';

    char cmd[640];
    snprintf(cmd, sizeof(cmd), "yt-dlp --flat-playlist -j \"ytsearch5:%s\" 2>nul", safe_q);
#if !defined(_WIN32)
    snprintf(cmd, sizeof(cmd), "yt-dlp --flat-playlist -j \"ytsearch5:%s\" 2>/dev/null", safe_q);
#endif

    char *raw = (char *)malloc(65536);
    if (!raw) return cur_count;

    if (plat_run_capture(cmd, raw, 65536) == 0 && raw[0]) {
        char *line = strtok(raw, "\n");
        while (line && cur_count < max_results) {
            char title[NAGHME_META_MAX] = {0};
            char uploader[NAGHME_META_MAX] = {0};
            char url[NAGHME_PATH_MAX] = {0};
            char id[128] = {0};

            extract_json_str(line, "title", title, sizeof(title));
            extract_json_str(line, "uploader", uploader, sizeof(uploader));
            extract_json_str(line, "url", url, sizeof(url));
            extract_json_str(line, "id", id, sizeof(id));

            if (!url[0] && id[0]) {
                snprintf(url, sizeof(url), "https://www.youtube.com/watch?v=%s", id);
            }
            if (!uploader[0]) {
                snprintf(uploader, sizeof(uploader), "YouTube");
            }

            sanitize_line(title);
            sanitize_line(uploader);

            if (title[0] && url[0] &&
                !already_present(out_results, cur_count, title, url)) {
                NaghmeTrack t;
                memset(&t, 0, sizeof(t));
                snprintf(t.title, sizeof(t.title), "%s", title);
                snprintf(t.artist, sizeof(t.artist), "%s", uploader);
                snprintf(t.locator, sizeof(t.locator), "%s", url);
                t.source = TRACK_SOURCE_YOUTUBE;
                out_results[cur_count++] = t;
            }

            line = strtok(NULL, "\n");
        }
    }

    free(raw);
    return cur_count;
}

// fallback search against internet archive audio items via curl
static int search_archive_step(const char *query, NaghmeTrack *out_results,
                               int cur_count, int max_results) {
    if (!query || !query[0] || cur_count >= max_results) return cur_count;
    if (!plat_command_exists("curl")) return cur_count;

    char encoded[512];
    url_encode_query(query, encoded, sizeof(encoded));

    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
             "curl -fsSL \"https://archive.org/advancedsearch.php?q=%s+AND+mediatype:audio&fl[]=identifier,title,creator&rows=5&output=json\"",
             encoded);

    char *raw = (char *)malloc(65536);
    if (!raw) return cur_count;

    if (plat_run_capture(cmd, raw, 65536) == 0 && raw[0]) {
        const char *cursor = raw;
        while (cur_count < max_results) {
            const char *id_pos = strstr(cursor, "\"identifier\"");
            if (!id_pos) break;

            char ident[160] = {0};
            char title[NAGHME_META_MAX] = {0};
            char creator[NAGHME_META_MAX] = {0};

            extract_json_str(id_pos, "identifier", ident, sizeof(ident));
            extract_json_str(id_pos, "title", title, sizeof(title));
            extract_json_str(id_pos, "creator", creator, sizeof(creator));

            sanitize_line(title);
            sanitize_line(creator);

            if (ident[0] && title[0]) {
                char page_url[NAGHME_PATH_MAX];
                snprintf(page_url, sizeof(page_url), "https://archive.org/details/%s", ident);
                if (!already_present(out_results, cur_count, title, page_url)) {
                    NaghmeTrack t;
                    memset(&t, 0, sizeof(t));
                    snprintf(t.title, sizeof(t.title), "%s", title);
                    snprintf(t.artist, sizeof(t.artist), "%s",
                             creator[0] ? creator : "Internet Archive");
                    snprintf(t.locator, sizeof(t.locator), "%s", page_url);
                    t.source = TRACK_SOURCE_ARCHIVE;
                    out_results[cur_count++] = t;
                }
            }

            cursor = id_pos + 12;
        }
    }

    free(raw);
    return cur_count;
}

int providers_search(const NaghmeLibrary *local_lib,
                     const char *query,
                     int fallback_order,
                     NaghmeTrack *out_results,
                     int max_results) {
    if (!out_results || max_results <= 0) return 0;
    int count = 0;

    // step 1: always check local hard-drive library first
    count = search_local_step(local_lib, query, out_results, count, max_results);

    // if query is empty, show local tracks (or author picks if local is empty)
    if (!query || !query[0]) {
        if (count == 0) {
            count = providers_load_author_tracks(out_results, max_results);
        }
        return count;
    }

    // step 2 & 3: online sources in configured fallback order
    if (fallback_order == 1) {
        // local -> archive fallback
        count = search_archive_step(query, out_results, count, max_results);
    } else {
        // local -> youtube -> archive fallback
        count = search_youtube_step(query, out_results, count, max_results);
        if (count < max_results) {
            count = search_archive_step(query, out_results, count, max_results);
        }
    }

    return count;
}

// starter author catalog; we will wire your custom uploaded/hosted tracks here
int providers_load_author_tracks(NaghmeTrack *out_tracks, int max_tracks) {
    if (!out_tracks || max_tracks <= 0) return 0;

    static const NaghmeTrack starter_author_tracks[] = {
        {
            .title = "Nightfall Over Dera (Demo)",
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

bool providers_resolve_playable(const NaghmeTrack *track,
                                char *out_playable,
                                int playable_cap) {
    if (!track || !out_playable || playable_cap <= 0) return false;
    out_playable[0] = '\0';

    if (!track->locator[0]) {
        return false;
    }

    // local files can be opened directly by miniaudio
    if (track->source == TRACK_SOURCE_LOCAL) {
        snprintf(out_playable, (size_t)playable_cap, "%s", track->locator);
        return true;
    }

    // for youtube urls, if yt-dlp is available, resolve direct audio stream url
    if (track->source == TRACK_SOURCE_YOUTUBE && plat_command_exists("yt-dlp")) {
        char cmd[1024];
        snprintf(cmd, sizeof(cmd), "yt-dlp -f \"bestaudio/best\" -g \"%s\" 2>nul", track->locator);
#if !defined(_WIN32)
        snprintf(cmd, sizeof(cmd), "yt-dlp -f \"bestaudio/best\" -g \"%s\" 2>/dev/null", track->locator);
#endif
        if (plat_run_capture(cmd, out_playable, (size_t)playable_cap) == 0 && out_playable[0]) {
            sanitize_line(out_playable);
            return out_playable[0] != '\0';
        }
    }

    // direct url fallback
    if (strncmp(track->locator, "http://", 7) == 0 ||
        strncmp(track->locator, "https://", 8) == 0) {
        snprintf(out_playable, (size_t)playable_cap, "%s", track->locator);
        return true;
    }

    return false;
}
