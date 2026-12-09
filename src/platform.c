#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
    #include <io.h>
    #include <direct.h>

    // fallback console mode flags for older mingw headers
    #ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
    #define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
    #endif

    #ifndef DISABLE_NEWLINE_AUTO_RETURN
    #define DISABLE_NEWLINE_AUTO_RETURN 0x0008
    #endif

    #ifndef ENABLE_EXTENDED_FLAGS
    #define ENABLE_EXTENDED_FLAGS 0x0080
    #endif

    // explicit prototypes for older/newer mingw headers
    FILE *_popen(const char *command, const char *mode);
    int _pclose(FILE *stream);

    static HANDLE g_h_in = INVALID_HANDLE_VALUE;
    static HANDLE g_h_out = INVALID_HANDLE_VALUE;
    static DWORD g_orig_in_mode = 0;
    static DWORD g_orig_out_mode = 0;
    static UINT g_orig_cp = 0;
    static bool g_term_initialized = false;

    // monotonic 64-bit ms clock built from GetTickCount() for older/newer mingw compatibility
    static uint64_t g_ms_high = 0;
    static DWORD g_ms_last_low = 0;
    static bool g_ms_inited = false;

    static uint64_t win_monotonic_ms(void) {
        DWORD low = GetTickCount();
        if (!g_ms_inited) {
            g_ms_last_low = low;
            g_ms_inited = true;
        } else if (low < g_ms_last_low) {
            // 32-bit tick counter wrapped around (~49.7 days)
            g_ms_high += (1ULL << 32);
        }
        g_ms_last_low = low;
        return g_ms_high | (uint64_t)low;
    }

    bool plat_term_init(void) {
        if (g_term_initialized) return true;

        g_h_in = GetStdHandle(STD_INPUT_HANDLE);
        g_h_out = GetStdHandle(STD_OUTPUT_HANDLE);
        if (g_h_in == INVALID_HANDLE_VALUE || g_h_out == INVALID_HANDLE_VALUE) {
            return false;
        }

        if (!GetConsoleMode(g_h_in, &g_orig_in_mode)) return false;
        if (!GetConsoleMode(g_h_out, &g_orig_out_mode)) return false;

        g_orig_cp = GetConsoleOutputCP();
        SetConsoleOutputCP(65001); // CP_UTF8
        SetConsoleCP(65001);

        DWORD in_mode = ENABLE_EXTENDED_FLAGS | ENABLE_WINDOW_INPUT;
        SetConsoleMode(g_h_in, in_mode);

        DWORD out_mode = g_orig_out_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING | DISABLE_NEWLINE_AUTO_RETURN;
        SetConsoleMode(g_h_out, out_mode);

        // switch to alternate screen buffer and hide cursor
        const char *enter_alt = "\x1b[?1049h\x1b[?25l";
        plat_write_stdout(enter_alt, strlen(enter_alt));

        g_term_initialized = true;
        return true;
    }

    void plat_term_shutdown(void) {
        if (!g_term_initialized) return;

        const char *leave_alt = "\x1b[0m\x1b[?25h\x1b[?1049l";
        plat_write_stdout(leave_alt, strlen(leave_alt));

        SetConsoleMode(g_h_in, g_orig_in_mode);
        SetConsoleMode(g_h_out, g_orig_out_mode);
        if (g_orig_cp != 0) {
            SetConsoleOutputCP(g_orig_cp);
        }
        g_term_initialized = false;
    }

    void plat_term_get_size(int *out_cols, int *out_rows) {
        CONSOLE_SCREEN_BUFFER_INFO csbi;
        if (GetConsoleScreenBufferInfo(g_h_out, &csbi)) {
            *out_cols = (int)(csbi.srWindow.Right - csbi.srWindow.Left + 1);
            *out_rows = (int)(csbi.srWindow.Bottom - csbi.srWindow.Top + 1);
        } else {
            *out_cols = 80;
            *out_rows = 24;
        }
        if (*out_cols < 20) *out_cols = 20;
        if (*out_rows < 10) *out_rows = 10;
    }

    bool plat_term_poll_key(KeyEvent *out_event, int timeout_ms) {
        if (!out_event) return false;
        out_event->code = KEY_NONE;
        out_event->ch = 0;

        DWORD wait_ms = (timeout_ms < 0) ? INFINITE : (DWORD)timeout_ms;
        DWORD res = WaitForSingleObject(g_h_in, wait_ms);
        if (res != WAIT_OBJECT_0) return false;

        INPUT_RECORD rec;
        DWORD num_read = 0;
        while (PeekConsoleInputW(g_h_in, &rec, 1, &num_read) && num_read > 0) {
            ReadConsoleInputW(g_h_in, &rec, 1, &num_read);

            if (rec.EventType == WINDOW_BUFFER_SIZE_EVENT) {
                out_event->code = KEY_RESIZE;
                return true;
            }

            if (rec.EventType == KEY_EVENT && rec.Event.KeyEvent.bKeyDown) {
                WORD vk = rec.Event.KeyEvent.wVirtualKeyCode;
                WCHAR wc = rec.Event.KeyEvent.uChar.UnicodeChar;

                switch (vk) {
                    case VK_RETURN: out_event->code = KEY_ENTER; return true;
                    case VK_ESCAPE: out_event->code = KEY_ESC; return true;
                    case VK_BACK:   out_event->code = KEY_BACKSPACE; return true;
                    case VK_TAB:    out_event->code = KEY_TAB; return true;
                    case VK_UP:     out_event->code = KEY_UP; return true;
                    case VK_DOWN:   out_event->code = KEY_DOWN; return true;
                    case VK_LEFT:   out_event->code = KEY_LEFT; return true;
                    case VK_RIGHT:  out_event->code = KEY_RIGHT; return true;
                    case VK_HOME:   out_event->code = KEY_HOME; return true;
                    case VK_END:    out_event->code = KEY_END; return true;
                    case VK_DELETE: out_event->code = KEY_DELETE; return true;
                    default:
                        if (wc >= 32) {
                            out_event->code = KEY_CHAR;
                            out_event->ch = (uint32_t)wc;
                            return true;
                        }
                        break;
                }
            }
        }
        return false;
    }

    bool plat_supports_unicode(void) {
        const char *force_ascii = getenv("NAGHME_ASCII");
        if (force_ascii && force_ascii[0] && strcmp(force_ascii, "0") != 0) {
            return false;
        }
        const char *force_uni = getenv("NAGHME_UNICODE");
        if (force_uni && force_uni[0] && strcmp(force_uni, "0") != 0) {
            return true;
        }

        // Windows Terminal sets WT_SESSION; legacy conhost/cmd typically lacks it
        // and often runs on a non-UTF-8 OEM code page.
        if (getenv("WT_SESSION") != NULL && GetConsoleOutputCP() == CP_UTF8) {
            return true;
        }
        return false;
    }

    void plat_write_stdout(const char *buf, size_t len) {
        if (!buf || len == 0) return;
        DWORD written = 0;
        WriteFile(g_h_out, buf, (DWORD)len, &written, NULL);
    }

    uint64_t plat_now_ms(void) {
        return win_monotonic_ms();
    }

    void plat_sleep_ms(int ms) {
        if (ms > 0) Sleep((DWORD)ms);
    }

    bool plat_dir_exists(const char *path) {
        DWORD attr = GetFileAttributesA(path);
        return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
    }

    void plat_get_default_music_dir(char *out_buf, size_t buf_size) {
        const char *profile = getenv("USERPROFILE");
        if (profile && profile[0]) {
            snprintf(out_buf, buf_size, "%s\\Music", profile);
        } else {
            snprintf(out_buf, buf_size, ".");
        }
    }

    bool plat_command_exists(const char *cmd_name) {
        char query[256];
        snprintf(query, sizeof(query), "where %s >nul 2>nul", cmd_name);
        return system(query) == 0;
    }

    int plat_run_capture(const char *cmd, char *out_buf, size_t out_cap) {
        if (!out_buf || out_cap == 0) return -1;
        out_buf[0] = '\0';
        FILE *fp = _popen(cmd, "r");
        if (!fp) return -1;

        size_t total = 0;
        while (total + 1 < out_cap) {
            size_t n = fread(out_buf + total, 1, out_cap - 1 - total, fp);
            if (n == 0) break;
            total += n;
        }
        out_buf[total] = '\0';
        return _pclose(fp);
    }

    void plat_get_exe_dir(char *out_buf, size_t buf_size) {
        if (!out_buf || buf_size == 0) return;
        DWORD len = GetModuleFileNameA(NULL, out_buf, (DWORD)buf_size);
        if (len == 0 || len >= buf_size) {
            snprintf(out_buf, buf_size, ".");
            return;
        }
        char *slash = strrchr(out_buf, '\\');
        if (!slash) slash = strrchr(out_buf, '/');
        if (slash) *slash = '\0';
        else snprintf(out_buf, buf_size, ".");
    }

    static bool win_file_exists(const char *path) {
        DWORD attr = GetFileAttributesA(path);
        return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY));
    }

    bool plat_resolve_tool(const char *tool_name, char *out_cmd, size_t cap) {
        if (!tool_name || !out_cmd || cap == 0) return false;
        char exe_dir[512];
        plat_get_exe_dir(exe_dir, sizeof(exe_dir));

        char candidate[640];
        snprintf(candidate, sizeof(candidate), "%s\\bin\\%s.exe", exe_dir, tool_name);
        if (win_file_exists(candidate)) {
            snprintf(out_cmd, cap, "\"%s\"", candidate);
            return true;
        }

        snprintf(candidate, sizeof(candidate), "%s\\%s.exe", exe_dir, tool_name);
        if (win_file_exists(candidate)) {
            snprintf(out_cmd, cap, "\"%s\"", candidate);
            return true;
        }

        if (plat_command_exists(tool_name)) {
            snprintf(out_cmd, cap, "%s", tool_name);
            return true;
        }
        return false;
    }

    FILE *plat_popen_read_bin(const char *cmd) {
        return _popen(cmd, "rb");
    }

    int plat_pclose_bin(FILE *fp) {
        return fp ? _pclose(fp) : -1;
    }

#else // posix (linux / macos / bsd)
    #define _POSIX_C_SOURCE 200809L
    #include <errno.h>
    #include <signal.h>
    #include <sys/ioctl.h>
    #include <sys/select.h>
    #include <sys/stat.h>
    #include <termios.h>
    #include <time.h>
    #include <unistd.h>

    static struct termios g_orig_termios;
    static bool g_term_initialized = false;
    static volatile sig_atomic_t g_resized = 0;

    static void handle_sigwinch(int sig) {
        (void)sig;
        g_resized = 1;
    }

    bool plat_term_init(void) {
        if (g_term_initialized) return true;
        if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) return false;

        if (tcgetattr(STDIN_FILENO, &g_orig_termios) == -1) return false;

        struct termios raw = g_orig_termios;
        raw.c_iflag &= ~(unsigned)(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
        raw.c_oflag &= ~(unsigned)(OPOST);
        raw.c_cflag |= (unsigned)(CS8);
        raw.c_lflag &= ~(unsigned)(ECHO | ICANON | IEXTEN | ISIG);
        raw.c_cc[VMIN] = 0;
        raw.c_cc[VTIME] = 0;

        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == -1) return false;

        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = handle_sigwinch;
        sigaction(SIGWINCH, &sa, NULL);

        const char *enter_alt = "\x1b[?1049h\x1b[?25l";
        plat_write_stdout(enter_alt, strlen(enter_alt));

        g_term_initialized = true;
        return true;
    }

    void plat_term_shutdown(void) {
        if (!g_term_initialized) return;

        const char *leave_alt = "\x1b[0m\x1b[?25h\x1b[?1049l";
        plat_write_stdout(leave_alt, strlen(leave_alt));

        tcsetattr(STDIN_FILENO, TCSAFLUSH, &g_orig_termios);
        g_term_initialized = false;
    }

    void plat_term_get_size(int *out_cols, int *out_rows) {
        struct winsize ws;
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
            *out_cols = (int)ws.ws_col;
            *out_rows = (int)ws.ws_row;
        } else {
            *out_cols = 80;
            *out_rows = 24;
        }
        if (*out_cols < 20) *out_cols = 20;
        if (*out_rows < 10) *out_rows = 10;
    }

    bool plat_term_poll_key(KeyEvent *out_event, int timeout_ms) {
        if (!out_event) return false;
        out_event->code = KEY_NONE;
        out_event->ch = 0;

        if (g_resized) {
            g_resized = 0;
            out_event->code = KEY_RESIZE;
            return true;
        }

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(STDIN_FILENO, &rfds);

        struct timeval tv;
        struct timeval *tv_ptr = NULL;
        if (timeout_ms >= 0) {
            tv.tv_sec = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;
            tv_ptr = &tv;
        }

        int ready = select(STDIN_FILENO + 1, &rfds, NULL, NULL, tv_ptr);
        if (g_resized) {
            g_resized = 0;
            out_event->code = KEY_RESIZE;
            return true;
        }
        if (ready <= 0) return false;

        unsigned char c = 0;
        if (read(STDIN_FILENO, &c, 1) != 1) return false;

        if (c == '\r' || c == '\n') { out_event->code = KEY_ENTER; return true; }
        if (c == '\t') { out_event->code = KEY_TAB; return true; }
        if (c == 127 || c == 8) { out_event->code = KEY_BACKSPACE; return true; }

        if (c == 27) {
            fd_set esc_fds;
            FD_ZERO(&esc_fds);
            FD_SET(STDIN_FILENO, &esc_fds);
            struct timeval esc_tv = {0, 15000};
            if (select(STDIN_FILENO + 1, &esc_fds, NULL, NULL, &esc_tv) <= 0) {
                out_event->code = KEY_ESC;
                return true;
            }
            unsigned char seq[3] = {0};
            if (read(STDIN_FILENO, &seq[0], 1) != 1) {
                out_event->code = KEY_ESC;
                return true;
            }
            if (seq[0] == '[') {
                if (read(STDIN_FILENO, &seq[1], 1) != 1) {
                    out_event->code = KEY_ESC;
                    return true;
                }
                switch (seq[1]) {
                    case 'A': out_event->code = KEY_UP; return true;
                    case 'B': out_event->code = KEY_DOWN; return true;
                    case 'C': out_event->code = KEY_RIGHT; return true;
                    case 'D': out_event->code = KEY_LEFT; return true;
                    case 'H': out_event->code = KEY_HOME; return true;
                    case 'F': out_event->code = KEY_END; return true;
                    case '3':
                        if (read(STDIN_FILENO, &seq[2], 1) == 1 && seq[2] == '~') {
                            out_event->code = KEY_DELETE;
                            return true;
                        }
                        break;
                    default:
                        break;
                }
            }
            out_event->code = KEY_ESC;
            return true;
        }

        uint32_t cp = c;
        int extra = 0;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }

        for (int i = 0; i < extra; ++i) {
            unsigned char cont = 0;
            if (read(STDIN_FILENO, &cont, 1) == 1 && (cont & 0xC0) == 0x80) {
                cp = (cp << 6) | (cont & 0x3F);
            }
        }

        if (cp >= 32) {
            out_event->code = KEY_CHAR;
            out_event->ch = cp;
            return true;
        }
        return false;
    }

    bool plat_supports_unicode(void) {
        const char *force_ascii = getenv("NAGHME_ASCII");
        if (force_ascii && force_ascii[0] && strcmp(force_ascii, "0") != 0) {
            return false;
        }
        const char *force_uni = getenv("NAGHME_UNICODE");
        if (force_uni && force_uni[0] && strcmp(force_uni, "0") != 0) {
            return true;
        }

        const char *term = getenv("TERM");
        if (!term || strcmp(term, "dumb") == 0) {
            return false;
        }

        const char *loc = getenv("LC_ALL");
        if (!loc || !loc[0]) loc = getenv("LC_CTYPE");
        if (!loc || !loc[0]) loc = getenv("LANG");
        if (!loc) return false;

        if (strstr(loc, "UTF-8") != NULL || strstr(loc, "utf-8") != NULL ||
            strstr(loc, "UTF8") != NULL || strstr(loc, "utf8") != NULL) {
            return true;
        }
        return false;
    }

    void plat_write_stdout(const char *buf, size_t len) {
        size_t off = 0;
        while (off < len) {
            ssize_t w = write(STDOUT_FILENO, buf + off, len - off);
            if (w < 0) {
                if (errno == EINTR) continue;
                break;
            }
            off += (size_t)w;
        }
    }

    uint64_t plat_now_ms(void) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
    }

    void plat_sleep_ms(int ms) {
        if (ms <= 0) return;
        struct timespec ts;
        ts.tv_sec = ms / 1000;
        ts.tv_nsec = (ms % 1000) * 1000000L;
        nanosleep(&ts, NULL);
    }

    bool plat_dir_exists(const char *path) {
        struct stat st;
        return (stat(path, &st) == 0 && S_ISDIR(st.st_mode));
    }

    void plat_get_default_music_dir(char *out_buf, size_t buf_size) {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            snprintf(out_buf, buf_size, "%s/Music", home);
        } else {
            snprintf(out_buf, buf_size, ".");
        }
    }

    bool plat_command_exists(const char *cmd_name) {
        char query[256];
        snprintf(query, sizeof(query), "command -v %s >/dev/null 2>&1", cmd_name);
        return system(query) == 0;
    }

    int plat_run_capture(const char *cmd, char *out_buf, size_t out_cap) {
        if (!out_buf || out_cap == 0) return -1;
        out_buf[0] = '\0';
        FILE *fp = popen(cmd, "r");
        if (!fp) return -1;

        size_t total = 0;
        while (total + 1 < out_cap) {
            size_t n = fread(out_buf + total, 1, out_cap - 1 - total, fp);
            if (n == 0) break;
            total += n;
        }
        out_buf[total] = '\0';
        return pclose(fp);
    }

    void plat_get_exe_dir(char *out_buf, size_t buf_size) {
        if (!out_buf || buf_size == 0) return;
        ssize_t len = readlink("/proc/self/exe", out_buf, buf_size - 1);
        if (len <= 0) {
            snprintf(out_buf, buf_size, ".");
            return;
        }
        out_buf[len] = '\0';
        char *slash = strrchr(out_buf, '/');
        if (slash) *slash = '\0';
        else snprintf(out_buf, buf_size, ".");
    }

    static bool posix_file_exists(const char *path) {
        struct stat st;
        return (stat(path, &st) == 0 && S_ISREG(st.st_mode));
    }

    bool plat_resolve_tool(const char *tool_name, char *out_cmd, size_t cap) {
        if (!tool_name || !out_cmd || cap == 0) return false;
        char exe_dir[512];
        plat_get_exe_dir(exe_dir, sizeof(exe_dir));

        char candidate[640];
        snprintf(candidate, sizeof(candidate), "%s/bin/%s", exe_dir, tool_name);
        if (posix_file_exists(candidate)) {
            snprintf(out_cmd, cap, "\"%s\"", candidate);
            return true;
        }

        snprintf(candidate, sizeof(candidate), "%s/%s", exe_dir, tool_name);
        if (posix_file_exists(candidate)) {
            snprintf(out_cmd, cap, "\"%s\"", candidate);
            return true;
        }

        if (plat_command_exists(tool_name)) {
            snprintf(out_cmd, cap, "%s", tool_name);
            return true;
        }
        return false;
    }

    FILE *plat_popen_read_bin(const char *cmd) {
        return popen(cmd, "r");
    }

    int plat_pclose_bin(FILE *fp) {
        return fp ? pclose(fp) : -1;
    }

#endif
