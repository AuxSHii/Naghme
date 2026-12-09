static void draw_search_view(TuiRenderer *r, const ThemePalette *pal,
                             const NaghmeUiState *state,
                             int frame_x, int frame_w, int start_y, int max_y) {
    int box_w = frame_w - 14;
    if (box_w < 32) box_w = frame_w - 4;
    if (box_w < 16) box_w = 16;
    int box_x = frame_x + (frame_w - box_w) / 2;
    int y = start_y + 1;

    static const char *spin_frames[] = { "|", "/", "-", "\\" };
    const char *spin = spin_frames[state->spinner_frame & 3];

    // query input box (clean ascii '>' so cmd.exe never renders missing-glyph boxes)
    draw_rounded_box(r, box_x, y, box_w, 3, pal->primary, pal->bg, false);
    char qline[NAGHME_MAX_STR + 64];
    if (state->search_loading) {
        snprintf(qline, sizeof(qline), "> %s_   [%s searching...]",
                 state->search_query[0] ? state->search_query : "", spin);
    } else if (state->search_query[0]) {
        const char *hint = state->search_results_ready
                         ? "[Up/Down: pick | Enter: play]"
                         : "[Enter: search]";
        snprintf(qline, sizeof(qline), "> %s_   %s", state->search_query, hint);
    } else {
        snprintf(qline, sizeof(qline), "> Type song name & press Enter...");
    }
    put_utf8_str(r, box_x + 2, y + 1, qline,
                 state->search_query[0] ? pal->text : pal->muted,
                 pal->bg, true, false, box_w - 4);

    // results list inside the same rose-accented stack
    int list_y = y + 3;
    int avail_rows = max_y - list_y - 1;
    int show_n = state->suggestion_count;
    if (show_n > avail_rows / 2) show_n = avail_rows / 2;
    if (show_n < 0) show_n = 0;

    for (int i = 0; i < show_n; ++i) {
        bool selected = (i == state->selected_suggestion);
        int item_y = list_y + i * 2;
        if (item_y + 2 > max_y) break;

        if (selected) {
            draw_rounded_box(r, box_x, item_y, box_w, 3, pal->primary, pal->bg, false);
            put_utf8_str(r, box_x + 2, item_y + 1, "▸", pal->primary, pal->bg, true, false, 2);
            put_utf8_str(r, box_x + 4, item_y + 1, state->suggestions[i].title,
                         pal->text, pal->bg, true, false, box_w - 6);
        } else {
            draw_hline(r, box_x, item_y, box_w, "─", pal->border, pal->bg, true);
            put_utf8_str(r, box_x + 4, item_y + 1, state->suggestions[i].title,
                         pal->soft_fg, pal->bg, false, false, box_w - 6);
        }
    }
}

static void draw_preferences_view(TuiRenderer *r, const ThemePalette *pal,
                                  const NaghmeUiState *state,
                                  int frame_x, int frame_w, int start_y) {
    int box_w = frame_w - 10;
    if (box_w < 34) box_w = frame_w - 4;
    if (box_w < 18) box_w = 18;
    int box_x = frame_x + (frame_w - box_w) / 2;
    int y = start_y + 1;

    draw_rounded_box(r, box_x, y, box_w, 11, pal->primary, pal->bg, false);

    const char *header_hint = state->editing_music_dir
                            ? "Preferences  [Type folder path | Enter: save & scan | Esc: cancel]"
                            : "Preferences  [Esc: back | Enter: toggle / edit path]";
    put_utf8_str(r, box_x + 2, y + 1, header_hint,
                 pal->soft_fg, pal->bg, true, false, box_w - 4);

    const char *theme_name = (state->theme == THEME_OBSIDIAN_NEON_ROSE)
                           ? "Obsidian Neon Rose (#000000)"
                           : "Midnight Rose (#0F1021)";
    const char *art_pref = state->show_art_when_available ? "On (when available)" : "Off (minimal space)";
    const char *fb_pref = (state->fallback_order == 0)
                        ? "Local -> YouTube -> Archive"
                        : "Local -> Archive";
    const char *rec_pref = state->live_recommendations
                         ? "On (auto-suggest while typing)"
                         : "Off (press Enter to search)";

    char rows[5][640];
    snprintf(rows[0], sizeof(rows[0]), "Color Palette : %s", theme_name);
    snprintf(rows[1], sizeof(rows[1]), "Album Art     : %s", art_pref);
    snprintf(rows[2], sizeof(rows[2]), "Source Order  : %s", fb_pref);
    snprintf(rows[3], sizeof(rows[3]), "Live Recs     : %s", rec_pref);

    if (state->editing_music_dir) {
        snprintf(rows[4], sizeof(rows[4]), "Music Folder  : [ %s_ ]",
                 state->music_dir[0] ? state->music_dir : "");
    } else {
        snprintf(rows[4], sizeof(rows[4]), "Music Folder  : %s (%d tracks)",
                 state->music_dir[0] ? state->music_dir : "(not set)",
                 state->local_track_count);
    }

    for (int i = 0; i < 5; ++i) {
        bool sel = (state->pref_selected == i);
        Rgb row_fg = sel ? (i == 4 && state->editing_music_dir ? pal->primary : pal->text) : pal->muted;
        put_utf8_str(r, box_x + 3, y + 3 + i, sel ? "▸ " : "  ",
                     pal->primary, pal->bg, true, false, 2);
        put_utf8_str(r, box_x + 5, y + 3 + i, rows[i],
                     row_fg, pal->bg, sel, !sel, box_w - 7);
    }

    put_utf8_str(r, box_x + 3, y + 9,
                 "Tip: Keep Live Recs Off for instant typing, then press Enter to search.",
                 pal->muted, pal->bg, false, true, box_w - 6);
}
