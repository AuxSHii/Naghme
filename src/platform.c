#if defined(_WIN32)
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
    #include <io.h>
    #include <direct.h>
    #include <stdio.h>
    #include <stdlib.h>
    #include <string.h>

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

    // monotonic 64-bit ms clock built from GetTickCount() for maximum older/newer mingw compatibility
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
