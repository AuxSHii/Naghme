#include "library.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
#else
    #define _POSIX_C_SOURCE 200809L
    #include <dirent.h>
    #include <sys/stat.h>
#endif

static bool ends_with_ci(const char *str, const char *ext) {
    if (!str || !ext) return false;
    size_t slen = strlen(str);
    size_t elen = strlen(ext);
    if (elen > slen) return false;

    const char *p = str + (slen - elen);
    for (size_t i = 0; i < elen; ++i) {
        unsigned char a = (unsigned char)p[i];
        unsigned char b = (unsigned char)ext[i];
        if (tolower(a) != tolower(b)) return false;
    }
    return true;
}

static bool is_supported_audio_file(const char *name) {
    return ends_with_ci(name, ".mp3") ||
           ends_with_ci(name, ".wav") ||
           ends_with_ci(name, ".flac");
}

static void trim_ws(char *s) {
    if (!s) return;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    size_t start = 0;
    while (s[start] && isspace((unsigned char)s[start])) {
        start++;
    }
    if (start > 0) {
        memmove(s, s + start, len - start + 1);
    }
}

// extracts clean title and artist from "Artist - Title.mp3" or falls back to filename
static void parse_meta_from_filename(const char *filename,
                                     char *out_title, size_t title_cap,
                                     char *out_artist, size_t artist_cap) {
    char stem[NAGHME_META_MAX];
    snprintf(stem, sizeof(stem), "%s", filename);

    // strip extension
    char *dot = strrchr(stem, '.');
    if (dot) *dot = '\0';

    // look for " - " separator
    char *sep = strstr(stem, " - ");
    if (sep) {
        *sep = '\0';
        snprintf(out_artist, artist_cap, "%s", stem);
        snprintf(out_title, title_cap, "%s", sep + 3);
        trim_ws(out_artist);
        trim_ws(out_title);
    } else {
        snprintf(out_artist, artist_cap, "Local Library");
        snprintf(out_title, title_cap, "%s", stem);
        trim_ws(out_title);
    }

    if (!out_title[0]) {
        snprintf(out_title, title_cap, "%s", filename);
    }
    if (!out_artist[0]) {
        snprintf(out_artist, artist_cap, "Unknown Artist");
    }
}

static bool str_contains_ci(const char *haystack, const char *needle) {
    if (!needle || !needle[0]) return true;
    if (!haystack || !haystack[0]) return false;

    size_t hlen = strlen(haystack);
    size_t nlen = strlen(needle);
    if (nlen > hlen) return false;

    for (size_t i = 0; i <= hlen - nlen; ++i) {
        bool match = true;
        for (size_t j = 0; j < nlen; ++j) {
            if (tolower((unsigned char)haystack[i + j]) !=
                tolower((unsigned char)needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

NaghmeLibrary *lib_create(void) {
    NaghmeLibrary *lib = (NaghmeLibrary *)calloc(1, sizeof(NaghmeLibrary));
    if (!lib) return NULL;

    lib->capacity = 128;
    lib->tracks = (NaghmeTrack *)calloc((size_t)lib->capacity, sizeof(NaghmeTrack));
    if (!lib->tracks) {
        free(lib);
        return NULL;
    }
    return lib;
}

void lib_destroy(NaghmeLibrary *lib) {
    if (!lib) return;
    free(lib->tracks);
    free(lib);
}

void lib_clear(NaghmeLibrary *lib) {
    if (!lib) return;
    lib->count = 0;
}

bool lib_add_track(NaghmeLibrary *lib, const NaghmeTrack *track) {
    if (!lib || !track || !track->locator[0]) return false;

    if (lib->count >= lib->capacity) {
        if (lib->capacity >= NAGHME_MAX_TRACKS) return false;
        int next_cap = lib->capacity * 2;
        if (next_cap > NAGHME_MAX_TRACKS) next_cap = NAGHME_MAX_TRACKS;

        NaghmeTrack *grown = (NaghmeTrack *)realloc(
            lib->tracks, (size_t)next_cap * sizeof(NaghmeTrack));
        if (!grown) return false;
        lib->tracks = grown;
        lib->capacity = next_cap;
    }

    lib->tracks[lib->count++] = *track;
    return true;
}

#if defined(_WIN32)
static void scan_dir_recursive(NaghmeLibrary *lib, const char *dir_path, int depth) {
    if (depth > 8 || lib->count >= NAGHME_MAX_TRACKS) return;

    char pattern[NAGHME_PATH_MAX];
    snprintf(pattern, sizeof(pattern), "%s\\*", dir_path);

    WIN32_FIND_DATAA ffd;
    HANDLE hFind = FindFirstFileA(pattern, &ffd);
    if (hFind == INVALID_HANDLE_VALUE) return;

    do {
        const char *name = ffd.cFileName;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;

        char full_path[NAGHME_PATH_MAX];
        snprintf(full_path, sizeof(full_path), "%s\\%s", dir_path, name);

        if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                scan_dir_recursive(lib, full_path, depth + 1);
            }
        } else if (is_supported_audio_file(name)) {
            NaghmeTrack t;
            memset(&t, 0, sizeof(t));
            snprintf(t.locator, sizeof(t.locator), "%s", full_path);
            t.source = TRACK_SOURCE_LOCAL;
            parse_meta_from_filename(name, t.title, sizeof(t.title),
                                     t.artist, sizeof(t.artist));
            lib_add_track(lib, &t);
        }
    } while (FindNextFileA(hFind, &ffd) != 0 && lib->count < NAGHME_MAX_TRACKS);

    FindClose(hFind);
}
#else
static void scan_dir_recursive(NaghmeLibrary *lib, const char *dir_path, int depth) {
    if (depth > 8 || lib->count >= NAGHME_MAX_TRACKS) return;

    DIR *dir = opendir(dir_path);
    if (!dir) return;

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && lib->count < NAGHME_MAX_TRACKS) {
        const char *name = ent->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;

        char full_path[NAGHME_PATH_MAX];
        snprintf(full_path, sizeof(full_path), "%s/%s", dir_path, name);

        struct stat st;
        if (stat(full_path, &st) != 0) continue;

        if (S_ISDIR(st.st_mode)) {
            scan_dir_recursive(lib, full_path, depth + 1);
        } else if (S_ISREG(st.st_mode) && is_supported_audio_file(name)) {
            NaghmeTrack t;
            memset(&t, 0, sizeof(t));
            snprintf(t.locator, sizeof(t.locator), "%s", full_path);
            t.source = TRACK_SOURCE_LOCAL;
            parse_meta_from_filename(name, t.title, sizeof(t.title),
                                     t.artist, sizeof(t.artist));
            lib_add_track(lib, &t);
        }
    }

    closedir(dir);
}
#endif

int lib_scan_directory(NaghmeLibrary *lib, const char *root_dir) {
    if (!lib || !root_dir || !root_dir[0]) return 0;
    snprintf(lib->root_dir, sizeof(lib->root_dir), "%s", root_dir);
    int before = lib->count;
    scan_dir_recursive(lib, root_dir, 0);
    return lib->count - before;
}

int lib_search(const NaghmeLibrary *lib, const char *query,
               const NaghmeTrack **out_matches, int max_matches) {
    if (!lib || !out_matches || max_matches <= 0) return 0;
    int found = 0;

    for (int i = 0; i < lib->count && found < max_matches; ++i) {
        const NaghmeTrack *t = &lib->tracks[i];
        if (str_contains_ci(t->title, query) || str_contains_ci(t->artist, query)) {
            out_matches[found++] = t;
        }
    }
    return found;
}
