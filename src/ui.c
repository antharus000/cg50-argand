#include "ui.h"

#include <fxcg/keyboard.h>

#include "cplx.h"
#include "gfx.h"
#include "items.h"
#include "plot.h"

/* ---- Layout ---------------------------------------------------------- */

#define HEADER_H 22
#define BODY_Y 24
#define LINE_H 16
#define BODY_ROWS 10
#define BODY_COLS 42
#define TEXT_X 2
#define SCROLL_X 381
#define SCROLL_W 3
#define TABS_Y 192
#define TABS_H 24
#define TAB_W 64
#define TAB_COUNT 6

/* A list row: the swatch, then its number, then the preview to the end of the row. */
#define SWATCH_SIZE 10
#define SWATCH_DY 3
#define LIST_NUM_X 15
#define LIST_TEXT_X 29
#define LIST_TEXT_COLS 39 /* (GFX_W - LIST_TEXT_X) / GFX_CHAR_W */

/* The editor: rows from the top, the hints under them, the preview at the bottom. */
#define VALUE_COL 6
#define LINE_VALUE_COL 13
#define VALUE_MAX 36 /* bytes the UI lets a field hold: what fits after VALUE_COL */
#define EDITOR_MAX_ROWS 4
#define HINT_ROW 5
#define KEYS_ROW 6
#define PREVIEW_ROWS 3
#define SHIFT_X (GFX_W - TEXT_X - 5 * GFX_CHAR_W) /* "SHIFT" at the end of the hint row */

#define STRIP_H 16
#define VIEW_W GFX_W
#define VIEW_H (TABS_Y - STRIP_H)

#define COL_BG GFX_RGB(255, 255, 255)
#define COL_TEXT GFX_RGB(24, 28, 36)
#define COL_HINT GFX_RGB(88, 96, 108)
#define COL_HEADER GFX_RGB(31, 95, 191)
#define COL_HEADER_TEXT GFX_RGB(255, 255, 255)
#define COL_BLUE GFX_RGB(16, 76, 168)
#define COL_RED GFX_RGB(184, 28, 28)
#define COL_ACTIVE GFX_RGB(220, 234, 251)
#define COL_TRACK GFX_RGB(222, 226, 232)
#define COL_TAB_ON GFX_RGB(12, 52, 120)

/* ---- State ----------------------------------------------------------- */

typedef enum { SCR_LIST, SCR_EDITOR, SCR_PLOT, SCR_INFO, SCR_ERROR } screen_id;

/* An editor row is a field of the draft, or one of these two. */
#define ROW_SIGN (-1)
#define ROW_LINE (-2)

static it_list g_list;
static char g_row_text[IT_MAX_ITEMS][LIST_TEXT_COLS + 1];
static int g_selected;       /* the list row */
static int g_clear_armed;    /* F5 was just pressed once */
static const char *g_notice; /* replaces the row's hint until the next key */

static screen_id g_screen;
static screen_id g_info_from;
static screen_id g_error_from;
static char g_error_text[128];

static it_draft g_draft;
static it_item g_item;      /* the result of validating the draft */
static int g_edit_index;    /* the list position being edited, or -1 when adding */
static it_op g_point_sign;  /* the Sign row's value while the template is POINT */
static int g_row;
static int g_cursor;

static plot_view g_view;
static int g_view_valid; /* cleared by any change to the list */

static char g_info[IT_MAX_ITEMS][IT_INFO_SIZE];
static int g_info_valid; /* cleared by any change to the list */
static int g_info_scroll;

static const char *const g_sign_text[IT_OP_COUNT] = {
    "=", "<", "\x86", ">", "\x87",
    "\x84<..<\x85", "\x84\x86..<\x85", "\x84<..\x86\x85", "\x84\x86..\x86\x85"
};

static const char *const g_item_title[IT_MAX_ITEMS] = {
    "Item 1", "Item 2", "Item 3", "Item 4", "Item 5", "Item 6", "Item 7", "Item 8"
};

static int text_len(const char *s)
{
    int n = 0;

    while (s[n] != '\0')
        n++;
    return n;
}

/* ---- Wrapped text ---------------------------------------------------- */

#define MAX_LINES 256
#define NO_SWATCH (-1)

typedef struct {
    const char *text;
    unsigned short len;
    unsigned short color;
    short swatch; /* the item whose colour goes in front of the text, or NO_SWATCH */
} doc_line;

static doc_line g_lines[MAX_LINES];
static int g_line_count;
static char g_compose[IT_PREVIEW_SIZE + 16];

static void doc_reset(void)
{
    g_line_count = 0;
}

static void doc_push(const char *text, int len, unsigned short color, int swatch)
{
    static const char too_long[] = "[TRUNCATED: too many lines to show]";

    if (g_line_count >= MAX_LINES)
        return;
    if (g_line_count == MAX_LINES - 1) {
        text = too_long;
        len = (int)sizeof too_long - 1;
        color = COL_RED;
        swatch = NO_SWATCH;
    }
    g_lines[g_line_count].text = text;
    g_lines[g_line_count].len = (unsigned short)len;
    g_lines[g_line_count].color = color;
    g_lines[g_line_count].swatch = (short)swatch;
    g_line_count++;
}

/*
 * The cut for a token too long for a line, which has no space to use: before a sign
 * outside an exponent, so that the parts of a number stay apart; then after a closing
 * bracket or a /; and only then at the width regardless.
 */
static int hard_point(const char *p)
{
    int j;

    for (j = BODY_COLS; j > 0; j--)
        if ((p[j] == '+' || p[j] == '-') && p[j - 1] != '(' && p[j - 1] != 'E')
            return j;
    for (j = BODY_COLS; j > 0; j--)
        if (p[j - 1] == ')' || p[j - 1] == '/')
            return j;
    return BODY_COLS;
}

/*
 * How many bytes of a paragraph with n > BODY_COLS bytes go on this line. Sets *skip
 * to 1 when the byte after them, a space, is dropped. The last space outside brackets
 * comes first, then any space, and only then a hard break.
 */
static int wrap_point(const char *p, int n, int *skip)
{
    int top_space = 0, space = 0, depth = 0, j;

    for (j = 0; j <= BODY_COLS && j < n; j++) {
        char c = p[j];

        if (c == '(') {
            depth++;
        } else if (c == ')') {
            if (depth > 0)
                depth--;
        } else if (c == ' ') {
            space = j;
            if (depth == 0)
                top_space = j;
        }
    }
    *skip = 1;
    if (top_space)
        return top_space;
    if (space)
        return space;
    *skip = 0;
    return hard_point(p);
}

/* Wrap `text` into the line table. '\n' starts a new line. No copy is made. */
static void doc_add(const char *text, unsigned short color)
{
    const char *p = text;

    for (;;) {
        int n = 0;
        while (p[n] != '\0' && p[n] != '\n')
            n++;
        {
            const char *line = p;
            int left = n;
            while (left > BODY_COLS) {
                int skip;
                int take = wrap_point(line, left, &skip);
                doc_push(line, take, color, NO_SWATCH);
                line += take + skip;
                left -= take + skip;
            }
            doc_push(line, left, color, NO_SWATCH);
        }
        if (p[n] == '\0')
            return;
        p += n + 1;
    }
}

/* ---- Drawing --------------------------------------------------------- */

static void draw_header(const char *title)
{
    gfx_rect(0, 0, GFX_W, HEADER_H, COL_HEADER);
    gfx_str(TEXT_X + 2, (HEADER_H - GFX_CHAR_H) / 2, title, COL_HEADER_TEXT);
}

/* `active` is the tab shown as chosen, or -1. */
static void draw_tabs(const char *const labels[TAB_COUNT], int active)
{
    int i;

    for (i = 0; i < TAB_COUNT; i++) {
        const char *label = labels[i];
        int x = i * TAB_W;
        int len;
        unsigned short fill = i == active ? COL_TAB_ON : COL_HEADER;

        if (label == 0)
            continue;
        len = text_len(label);
        /* A tab with its top corners notched, one pixel clear of its neighbours. */
        gfx_rect(x + 2, TABS_Y, TAB_W - 4, 1, fill);
        gfx_rect(x + 1, TABS_Y + 1, TAB_W - 2, TABS_H - 1, fill);
        gfx_text(x + (TAB_W - len * GFX_CHAR_W) / 2, TABS_Y + (TABS_H - GFX_CHAR_H) / 2,
                 label, len, COL_HEADER_TEXT);
    }
}

static void draw_swatch(int index, int y)
{
    gfx_rect(TEXT_X, y + SWATCH_DY, SWATCH_SIZE, SWATCH_SIZE, plot_item_colour(index));
}

/* Draw g_lines from *scroll, keeping *scroll in range, with an indicator if needed. */
static void draw_doc(int *scroll)
{
    int max_scroll = g_line_count - BODY_ROWS;
    int row;

    if (max_scroll < 0)
        max_scroll = 0;
    if (*scroll > max_scroll)
        *scroll = max_scroll;
    if (*scroll < 0)
        *scroll = 0;

    for (row = 0; row < BODY_ROWS && *scroll + row < g_line_count; row++) {
        const doc_line *line = &g_lines[*scroll + row];
        int y = BODY_Y + row * LINE_H;
        int x = TEXT_X;

        if (line->swatch != NO_SWATCH) {
            draw_swatch(line->swatch, y);
            x = LIST_NUM_X;
        }
        gfx_text(x, y, line->text, line->len, line->color);
    }

    if (max_scroll > 0) {
        int track = BODY_ROWS * LINE_H;
        int thumb = track * BODY_ROWS / g_line_count;
        if (thumb < 8)
            thumb = 8;
        gfx_rect(SCROLL_X, BODY_Y, SCROLL_W, track, COL_TRACK);
        gfx_rect(SCROLL_X, BODY_Y + (track - thumb) * *scroll / max_scroll, SCROLL_W, thumb,
                 COL_BLUE);
    }
}

static void draw_list(void)
{
    static const char *const tabs[TAB_COUNT] = { "ADD", "EDIT", "DEL", "INFO", "CLEAR", "PLOT" };
    int i;

    draw_header("Argand diagram");
    if (g_list.count == 0) {
        int scroll = 0;
        doc_reset();
        doc_add("No items yet.\n \nF1 adds a point, a circle or disc, an arg half-line or wedge, "
                "or a perpendicular bisector or half-plane.\n \nF6 shows the diagram.",
                COL_HINT);
        draw_doc(&scroll);
    }
    for (i = 0; i < g_list.count; i++) {
        int y = BODY_Y + i * LINE_H;
        char number = (char)('1' + i);

        if (i == g_selected)
            gfx_rect(0, y, GFX_W, LINE_H, COL_ACTIVE);
        draw_swatch(i, y);
        gfx_text(LIST_NUM_X, y, &number, 1, COL_TEXT);
        gfx_str(LIST_TEXT_X, y, g_row_text[i], COL_TEXT);
    }
    if (g_notice != 0)
        gfx_str(TEXT_X, BODY_Y + 9 * LINE_H, g_notice, COL_RED);
    else if (g_list.count > 0)
        gfx_str(TEXT_X, BODY_Y + 9 * LINE_H, "Up, Down select. EXE edits.", COL_HINT);
    draw_tabs(tabs, -1);
}

/* The editor's rows for the draft, in order; returns how many. */
static int editor_rows(int out[EDITOR_MAX_ROWS])
{
    it_field fields[3];
    int n = it_fields_for(g_draft.type, g_draft.op, fields);
    int count = 0, i;

    if (g_draft.type != IT_POINT)
        out[count++] = ROW_SIGN;
    for (i = 0; i < n; i++)
        out[count++] = (int)fields[i];
    if (g_draft.type == IT_POINT)
        out[count++] = ROW_LINE;
    return count;
}

static const char *row_hint(int row)
{
    switch (row) {
    case ROW_SIGN:
        return "Left or Right changes the sign";
    case ROW_LINE:
        return "Left or Right: yes or no";
    case IT_F_R:
        return "A positive number: 3, 1/2, \x80" "2";
    case IT_F_THETA:
        if (g_draft.op == IT_OP_EQ)
            return "Radians or a multiple of \x82: \x82/3, 0.9";
        return "From -\x82 to \x82: \x82/3, -3\x82/4, 0.9";
    case IT_F_ALPHA:
    case IT_F_BETA:
        return "From -\x82 to \x82: \x82/3, -3\x82/4, 0.9";
    default:
        return "a+bi, or r,\x83 e.g. 2,\x82/3";
    }
}

static void draw_editor_row(int r, int row)
{
    int y = BODY_Y + r * LINE_H;
    int active = r == g_row;

    if (active)
        gfx_rect(0, y, GFX_W, LINE_H, COL_ACTIVE);
    if (row == ROW_SIGN || row == ROW_LINE) {
        const char *value = row == ROW_SIGN ? g_sign_text[g_draft.op] : g_draft.line_from_0 ? "yes" : "no";
        int col = row == ROW_SIGN ? VALUE_COL : LINE_VALUE_COL;
        int len = text_len(value);

        gfx_str(TEXT_X, y, row == ROW_SIGN ? "Sign:" : "Line from 0:", COL_TEXT);
        if (active)
            gfx_rect(TEXT_X + col * GFX_CHAR_W - 1, y, len * GFX_CHAR_W + 2, LINE_H, COL_BLUE);
        gfx_text(TEXT_X + col * GFX_CHAR_W, y, value, len, active ? COL_HEADER_TEXT : COL_TEXT);
    } else {
        const char *text = g_draft.text[row];

        gfx_str(TEXT_X, y, it_field_name((it_field)row), COL_TEXT);
        gfx_str(TEXT_X + GFX_CHAR_W, y, ":", COL_TEXT);
        gfx_str(TEXT_X + VALUE_COL * GFX_CHAR_W, y, text, COL_TEXT);
        if (active)
            gfx_rect(TEXT_X + (VALUE_COL + g_cursor) * GFX_CHAR_W - 1, y, 2, LINE_H, COL_BLUE);
    }
}

static void draw_editor(void)
{
    static const char *const tabs_add[TAB_COUNT] = { "POINT", "CIRCLE", "ARG", "BISECT", 0, "ADD" };
    static const char *const tabs_edit[TAB_COUNT] = { "POINT", "CIRCLE", "ARG", "BISECT", 0, "SAVE" };
    static const char prefix[] = "Preview: ";
    int rows[EDITOR_MAX_ROWS];
    int count = editor_rows(rows);
    int i, shown, first;

    draw_header(g_edit_index < 0 ? "Add item" : "Edit item");
    for (i = 0; i < count; i++)
        draw_editor_row(i, rows[i]);

    gfx_str(TEXT_X, BODY_Y + HINT_ROW * LINE_H, g_notice != 0 ? g_notice : row_hint(rows[g_row]),
            g_notice != 0 ? COL_RED : COL_HINT);
    if (gfx_shift_on()) {
        /* The OS's own mark is in the status area, which is off. */
        gfx_rect(SHIFT_X - 1, BODY_Y + HINT_ROW * LINE_H, 5 * GFX_CHAR_W + 2, LINE_H, COL_BLUE);
        gfx_str(SHIFT_X, BODY_Y + HINT_ROW * LINE_H, "SHIFT", COL_HEADER_TEXT);
    }
    if (rows[g_row] == IT_F_R)
        gfx_str(TEXT_X, BODY_Y + KEYS_ROW * LINE_H, "\x80: SHIFT x^2", COL_HINT);
    else if (rows[g_row] == IT_F_THETA || rows[g_row] == IT_F_ALPHA || rows[g_row] == IT_F_BETA)
        gfx_str(TEXT_X, BODY_Y + KEYS_ROW * LINE_H, "\x82: SHIFT EXP", COL_HINT);
    else if (rows[g_row] >= 0)
        gfx_str(TEXT_X, BODY_Y + KEYS_ROW * LINE_H,
                "i: SHIFT 0   \x82: SHIFT EXP   \x80: SHIFT x^2", COL_HINT);

    for (i = 0; prefix[i] != '\0'; i++)
        g_compose[i] = prefix[i];
    it_preview(&g_draft, g_compose + i, (int)sizeof g_compose - i);
    doc_reset();
    doc_add(g_compose, COL_TEXT);
    shown = g_line_count < PREVIEW_ROWS ? g_line_count : PREVIEW_ROWS;
    first = BODY_ROWS - shown;
    for (i = 0; i < shown; i++) {
        int len = g_lines[i].len;
        int y = BODY_Y + (first + i) * LINE_H;

        if (i == shown - 1 && g_line_count > shown) {
            /* More than the rows can hold: say so, as a list row does. */
            if (len > BODY_COLS - 2)
                len = BODY_COLS - 2;
            gfx_text(TEXT_X + len * GFX_CHAR_W, y, "..", 2, COL_TEXT);
        }
        gfx_text(TEXT_X, y, g_lines[i].text, len, g_lines[i].color);
    }
    draw_tabs(g_edit_index < 0 ? tabs_add : tabs_edit, (int)g_draft.type);
}

static void draw_plot(void)
{
    static const char *const tabs[TAB_COUNT] = { "AUTO", "IN", "OUT", "INFO", 0, "BACK" };
    char grid[32];
    plot_target target;

    plot_grid_text(&g_view, grid, (int)sizeof grid);
    gfx_str(TEXT_X, 0, grid, COL_TEXT);
    if (g_notice != 0)
        gfx_str(GFX_W - TEXT_X - text_len(g_notice) * GFX_CHAR_W, 0, g_notice, COL_RED);

    target.buf = gfx_vram() + STRIP_H * GFX_W;
    target.stride = GFX_W;
    target.w = VIEW_W;
    target.h = VIEW_H;
    plot_draw(&target, &g_view, &g_list, PLOT_L_ALL);
    draw_tabs(tabs, -1);
}

static void draw_info(void)
{
    static const char *const tabs[TAB_COUNT] = { 0, 0, 0, 0, 0, "BACK" };
    int i;

    draw_header("Info");
    doc_reset();
    if (g_list.count == 0)
        doc_add("No items yet.", COL_HINT);
    for (i = 0; i < g_list.count; i++) {
        if (i > 0)
            doc_push("", 0, COL_TEXT, NO_SWATCH);
        doc_push(g_item_title[i], text_len(g_item_title[i]), COL_BLUE, i);
        doc_add(g_info[i], COL_TEXT);
    }
    draw_doc(&g_info_scroll);
    draw_tabs(tabs, -1);
}

static void draw_error(void)
{
    static const char *const tabs[TAB_COUNT] = { 0, 0, 0, 0, 0, "BACK" };
    int scroll = 0;

    draw_header("Error");
    doc_reset();
    doc_add(g_error_text, COL_RED);
    doc_add("", COL_TEXT);
    doc_add(g_error_from == SCR_EDITOR ? "Press EXIT, EXE or F6 to correct it."
                                       : "Press EXIT, EXE or F6 to go back.",
            COL_HINT);
    draw_doc(&scroll);
    draw_tabs(tabs, -1);
}

static void draw_screen(void)
{
    gfx_begin();
    gfx_clear(COL_BG);
    switch (g_screen) {
    case SCR_LIST:
        draw_list();
        break;
    case SCR_EDITOR:
        draw_editor();
        break;
    case SCR_PLOT:
        draw_plot();
        break;
    case SCR_INFO:
        draw_info();
        break;
    case SCR_ERROR:
        draw_error();
        break;
    }
    gfx_present();
}

/* ---- Moving between screens ------------------------------------------ */

static void list_changed(void)
{
    int i;

    for (i = 0; i < g_list.count; i++)
        it_list_text(&g_list.items[i], g_row_text[i], LIST_TEXT_COLS + 1);
    if (g_selected >= g_list.count)
        g_selected = g_list.count - 1;
    if (g_selected < 0)
        g_selected = 0;
    g_view_valid = 0;
    g_info_valid = 0;
}

static void show_error(const char *message, screen_id from)
{
    int i = 0;

    /* The message may live in a buffer that the next parse overwrites. */
    while (message[i] != '\0' && i < (int)sizeof g_error_text - 1) {
        g_error_text[i] = message[i];
        i++;
    }
    g_error_text[i] = '\0';
    g_error_from = from;
    g_screen = SCR_ERROR;
}

static void open_info(screen_id from)
{
    int i;

    /* Only when the list has changed: an exact modulus can take a second or two to find. */
    if (!g_info_valid) {
        gfx_begin();
        gfx_clear(COL_BG);
        draw_header("Info");
        gfx_str(TEXT_X, BODY_Y, "Working...", COL_HINT);
        gfx_present();
        for (i = 0; i < g_list.count; i++)
            it_info(&g_list.items[i], i + 1, g_info[i], IT_INFO_SIZE);
        g_info_valid = 1;
    }
    g_info_from = from;
    g_info_scroll = 0;
    g_screen = SCR_INFO;
}

static void open_plot(void)
{
    if (!g_view_valid) {
        plot_fit(&g_view, &g_list, VIEW_W, VIEW_H);
        g_view_valid = 1;
    }
    g_screen = SCR_PLOT;
}

static void focus_row(int r)
{
    int rows[EDITOR_MAX_ROWS];

    editor_rows(rows);
    g_row = r;
    g_cursor = rows[r] >= 0 ? text_len(g_draft.text[rows[r]]) : 0;
}

static void open_editor(int edit_index)
{
    g_edit_index = edit_index;
    if (edit_index < 0)
        it_draft_clear(&g_draft);
    else
        g_draft = g_list.items[edit_index].draft;
    g_point_sign = IT_OP_EQ;
    focus_row(0);
    g_screen = SCR_EDITOR;
}

/* ---- Editing --------------------------------------------------------- */

static void insert_char(int row, char c)
{
    char *text;
    int len, i;

    /* The Sign row is first on opening a template, and typing there means the first field. */
    if (row == ROW_SIGN) {
        int rows[EDITOR_MAX_ROWS];

        editor_rows(rows);
        focus_row(1);
        row = rows[1];
    }
    if (row < 0) {
        g_notice = "Press Left or Right, or EXE for next";
        return;
    }
    text = g_draft.text[row];
    len = text_len(text);
    if (len >= VALUE_MAX) {
        g_notice = "This field is full";
        return;
    }
    for (i = len; i >= g_cursor; i--)
        text[i + 1] = text[i];
    text[g_cursor] = c;
    g_cursor++;
}

static void delete_before_cursor(int row)
{
    char *text;
    int i;

    if (row < 0 || g_cursor == 0)
        return;
    text = g_draft.text[row];
    for (i = g_cursor; text[i - 1] != '\0'; i++)
        text[i - 1] = text[i];
    g_cursor--;
}

static void set_template(it_type type)
{
    if (type == g_draft.type)
        return;
    /* POINT has no Sign row: keep the sign for the way back. */
    if (type == IT_POINT) {
        g_point_sign = g_draft.op;
        g_draft.op = IT_OP_EQ;
    } else if (g_draft.type == IT_POINT) {
        g_draft.op = g_point_sign;
    }
    g_draft.type = type;
    if (!it_op_valid(type, g_draft.op))
        g_draft.op = IT_OP_EQ;
    focus_row(0);
}

static void cycle_sign(int step)
{
    int count = g_draft.type == IT_ARG ? (int)IT_OP_COUNT : (int)IT_OP_R_LT_LT;

    g_draft.op = (it_op)(((int)g_draft.op + count + step) % count);
}

static void focus_field(it_field f)
{
    int rows[EDITOR_MAX_ROWS];
    int count = editor_rows(rows);
    int i;

    for (i = 0; i < count; i++) {
        if (rows[i] == (int)f) {
            focus_row(i);
            return;
        }
    }
}

static void commit_draft(void)
{
    it_error err;

    if (!it_validate(&g_draft, &g_item, &err)) {
        focus_field(err.field);
        show_error(err.message, SCR_EDITOR);
        return;
    }
    if (g_edit_index < 0) {
        if (!it_list_add(&g_list, &g_item, &err)) {
            show_error(err.message, SCR_LIST);
            return;
        }
        g_selected = g_list.count - 1;
    } else {
        it_list_set(&g_list, g_edit_index, &g_item);
        g_selected = g_edit_index;
    }
    list_changed();
    g_screen = SCR_LIST;
}

/* ---- Keys ------------------------------------------------------------ */

static void key_list(int key)
{
    int armed = g_clear_armed;

    g_clear_armed = 0;
    g_notice = 0;
    switch (key) {
    case KEY_CTRL_UP:
        if (g_list.count > 0)
            g_selected = (g_selected + g_list.count - 1) % g_list.count;
        break;
    case KEY_CTRL_DOWN:
        if (g_list.count > 0)
            g_selected = (g_selected + 1) % g_list.count;
        break;
    case KEY_CTRL_F1:
        if (g_list.count >= IT_MAX_ITEMS) {
            it_error err;
            /* A full list leaves itself and g_item alone, and gives the message. */
            it_list_add(&g_list, &g_item, &err);
            show_error(err.message, SCR_LIST);
        } else {
            open_editor(-1);
        }
        break;
    case KEY_CTRL_F2:
    case KEY_CTRL_EXE:
        if (g_list.count > 0)
            open_editor(g_selected);
        else
            g_notice = "The list is empty. F1 adds an item";
        break;
    case KEY_CTRL_F3:
        if (g_list.count > 0) {
            it_list_remove(&g_list, g_selected);
            list_changed();
        } else {
            g_notice = "The list is empty";
        }
        break;
    case KEY_CTRL_F4:
        open_info(SCR_LIST);
        break;
    case KEY_CTRL_F5:
        if (g_list.count == 0) {
            g_notice = "The list is empty";
        } else if (armed) {
            it_list_clear(&g_list);
            list_changed();
        } else {
            g_clear_armed = 1;
            g_notice = "Press F5 again to remove all items";
        }
        break;
    case KEY_CTRL_F6:
        open_plot();
        break;
    default:
        break;
    }
}

static void key_editor(int key)
{
    int rows[EDITOR_MAX_ROWS];
    int count = editor_rows(rows);
    int row = rows[g_row];

    g_notice = 0;
    if (key >= KEY_CHAR_0 && key <= KEY_CHAR_9) {
        insert_char(row, (char)('0' + (key - KEY_CHAR_0)));
        return;
    }
    switch (key) {
    case KEY_CHAR_DP:
        insert_char(row, '.');
        break;
    case KEY_CHAR_MINUS:
    case KEY_CHAR_PMINUS:
        insert_char(row, '-');
        break;
    case KEY_CHAR_PLUS:
        insert_char(row, '+');
        break;
    case KEY_CHAR_DIV:
    case KEY_CHAR_FRAC:
        insert_char(row, '/');
        break;
    case KEY_CHAR_COMMA:
        insert_char(row, ',');
        break;
    case KEY_CHAR_IMGNRY:
        insert_char(row, 'i');
        break;
    case KEY_CHAR_PI:
        insert_char(row, (char)CX_CH_PI);
        break;
    case KEY_CHAR_ROOT:
        insert_char(row, (char)CX_CH_ROOT);
        break;
    case KEY_CTRL_DEL:
        delete_before_cursor(row);
        break;
    case KEY_CTRL_AC:
        if (row >= 0) {
            g_draft.text[row][0] = '\0';
            g_cursor = 0;
        }
        break;
    case KEY_CTRL_LEFT:
        if (row == ROW_SIGN)
            cycle_sign(-1);
        else if (row == ROW_LINE)
            g_draft.line_from_0 = !g_draft.line_from_0;
        else if (g_cursor > 0)
            g_cursor--;
        break;
    case KEY_CTRL_RIGHT:
        if (row == ROW_SIGN)
            cycle_sign(1);
        else if (row == ROW_LINE)
            g_draft.line_from_0 = !g_draft.line_from_0;
        else if (g_cursor < text_len(g_draft.text[row]))
            g_cursor++;
        break;
    case KEY_CTRL_UP:
        focus_row((g_row + count - 1) % count);
        break;
    case KEY_CTRL_DOWN:
        focus_row((g_row + 1) % count);
        break;
    case KEY_CTRL_EXE:
        if (g_row == count - 1)
            commit_draft();
        else
            focus_row(g_row + 1);
        break;
    case KEY_CTRL_F1:
        set_template(IT_POINT);
        break;
    case KEY_CTRL_F2:
        set_template(IT_CIRCLE);
        break;
    case KEY_CTRL_F3:
        set_template(IT_ARG);
        break;
    case KEY_CTRL_F4:
        set_template(IT_BISECT);
        break;
    case KEY_CTRL_F6:
        commit_draft();
        break;
    case KEY_CTRL_EXIT:
        g_screen = SCR_LIST;
        break;
    default:
        break;
    }
}

static void note_limit(plot_status status, const char *text)
{
    g_notice = status == PLOT_AT_LIMIT ? text : 0;
}

static void key_plot(int key)
{
    g_notice = 0;
    switch (key) {
    case KEY_CTRL_F1:
        plot_fit(&g_view, &g_list, VIEW_W, VIEW_H);
        break;
    case KEY_CTRL_F2:
    case KEY_CHAR_PLUS:
        note_limit(plot_zoom(&g_view, 1), "Zoom limit reached");
        break;
    case KEY_CTRL_F3:
    case KEY_CHAR_MINUS:
    case KEY_CHAR_PMINUS:
        note_limit(plot_zoom(&g_view, 0), "Zoom limit reached");
        break;
    case KEY_CTRL_F4:
        open_info(SCR_PLOT);
        break;
    case KEY_CTRL_LEFT:
        note_limit(plot_pan(&g_view, -1, 0, VIEW_W, VIEW_H), "Pan limit reached");
        break;
    case KEY_CTRL_RIGHT:
        note_limit(plot_pan(&g_view, 1, 0, VIEW_W, VIEW_H), "Pan limit reached");
        break;
    case KEY_CTRL_UP:
        note_limit(plot_pan(&g_view, 0, 1, VIEW_W, VIEW_H), "Pan limit reached");
        break;
    case KEY_CTRL_DOWN:
        note_limit(plot_pan(&g_view, 0, -1, VIEW_W, VIEW_H), "Pan limit reached");
        break;
    case KEY_CTRL_F6:
    case KEY_CTRL_EXIT:
        g_screen = SCR_LIST;
        break;
    default:
        break;
    }
}

static void key_info(int key)
{
    switch (key) {
    case KEY_CTRL_F6:
    case KEY_CTRL_EXIT:
        g_screen = g_info_from;
        break;
    case KEY_CTRL_UP:
        g_info_scroll--;
        break;
    case KEY_CTRL_DOWN:
        g_info_scroll++;
        break;
    default:
        break;
    }
}

static void key_error(int key)
{
    if (key == KEY_CTRL_EXIT || key == KEY_CTRL_EXE || key == KEY_CTRL_F6)
        g_screen = g_error_from;
}

static void handle_key(int key)
{
    if (key == 0)
        return; /* no key was pressed: control came back from the OS */
    switch (g_screen) {
    case SCR_LIST:
        key_list(key);
        break;
    case SCR_EDITOR:
        key_editor(key);
        break;
    case SCR_PLOT:
        key_plot(key);
        break;
    case SCR_INFO:
        key_info(key);
        break;
    case SCR_ERROR:
        key_error(key);
        break;
    }
}

void ui_run(void)
{
    int key;

    it_list_clear(&g_list);
    list_changed();
    g_screen = SCR_LIST;

    for (;;) {
        draw_screen();
        key = 0;
        GetKey(&key);
        handle_key(key);
    }
}
