#ifndef NAGHME_PLATFORM_H
#define NAGHME_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    KEY_NONE = 0,
    KEY_CHAR,
    KEY_ENTER,
    KEY_ESC,
    KEY_BACKSPACE,
    KEY_TAB,
    KEY_UP,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_DELETE,
    KEY_RESIZE
} KeyCode;

typedef struct {
    KeyCode code;
    uint32_t ch; // unicode codepoint when code == KEY_CHAR 
} KeyEvent;

// terminal lifecycle 
bool plat_term_init(void);
void plat_term_shutdown(void);
void plat_term_get_size(int *out_cols, int *out_rows);
bool plat_term_poll_key(KeyEvent *out_event, int timeout_ms);
bool plat_supports_unicode(void);

// output helpers 
void plat_write_stdout(const char *buf, size_t len);

// time & sleep 
uint64_t plat_now_ms(void);
void plat_sleep_ms(int ms);

// directory & path helpers
bool plat_dir_exists(const char *path);
void plat_get_default_music_dir(char *out_buf, size_t buf_size);

// external command execution (capture stdout for optional yt-dlp / curl) 
bool plat_command_exists(const char *cmd_name);
int  plat_run_capture(const char *cmd, char *out_buf, size_t out_cap);

// returns directory containing the running naghme executable (no trailing slash)
void plat_get_exe_dir(char *out_buf, size_t buf_size);

// resolves a bundled helper binary (<exe_dir>/bin/<name>, <exe_dir>/<name>, or PATH)
// returns true and writes full command/path into out_cmd
bool plat_resolve_tool(const char *tool_name, char *out_cmd, size_t cap);

// binary pipe helpers for streaming pcm audio from yt-dlp | ffmpeg
FILE *plat_popen_read_bin(const char *cmd);
int plat_pclose_bin(FILE *fp);

#ifdef __cplusplus
}
#endif

#endif // platform_h block ends
