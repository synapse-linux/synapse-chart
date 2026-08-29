// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE_EXTENDED 1

#include "chart_internal.h"

#include <ctype.h>
#include <locale.h>
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TUI_NODE_WIDTH 30
#define TUI_NODE_HEIGHT 7
#define TUI_NODE_GAP_X 9
#define TUI_NODE_GAP_Y 4
#define TUI_COLUMNS_MAX 6U
#define TUI_SEARCH_LIMIT 96U

typedef struct {
    int top;
    int left;
    int height;
    int width;
    int pan_x;
    int pan_y;
} sc_tui_canvas;

typedef struct {
    const sc_model *model;
    size_t view_index;
    size_t selected;
    size_t dynamic_step;
    int pan_x;
    int pan_y;
    int help;
    int colors;
} sc_tui_state;

static void tui_error(char *error, size_t error_size, const char *message) {
    if (error && error_size) (void)snprintf(error, error_size, "%s", message);
}

static size_t utf8_prefix(const char *text, size_t wanted) {
    size_t length = strlen(text);
    if (wanted >= length) return length;
    while (wanted > 0 && ((unsigned char)text[wanted] & 0xc0U) == 0x80U) wanted--;
    return wanted;
}

static size_t terminal_text(const char *text, size_t wanted, char *output,
                            size_t capacity) {
    if (!text || capacity == 0) return 0;
    size_t limit = wanted < capacity - 1U ? wanted : capacity - 1U;
    size_t count = utf8_prefix(text, limit);
    for (size_t i = 0; i < count; i++) {
        unsigned char value = (unsigned char)text[i];
        output[i] = value < 0x20U || value == 0x7fU ? ' ' : (char)value;
    }
    output[count] = '\0';
    return count;
}

static void add_bounded_text(int row, int column, const char *text, int width,
                             chtype attributes) {
    if (row < 0 || column < 0 || row >= LINES || column >= COLS || width <= 0) return;
    if (column + width > COLS) width = COLS - column;
    char safe[SC_DESCRIPTION_LIMIT + 1];
    size_t count = terminal_text(text ? text : "", (size_t)width, safe, sizeof(safe));
    if (attributes) attron(attributes);
    (void)mvaddnstr(row, column, safe, (int)count);
    if (attributes) attroff(attributes);
}

static int visible(const sc_tui_canvas *canvas, int virtual_y, int virtual_x) {
    int row = canvas->top + virtual_y - canvas->pan_y;
    int column = canvas->left + virtual_x - canvas->pan_x;
    return row >= canvas->top && row < canvas->top + canvas->height
           && column >= canvas->left && column < canvas->left + canvas->width;
}

static void put_virtual(const sc_tui_canvas *canvas, int virtual_y, int virtual_x,
                        chtype value, chtype attributes) {
    if (!visible(canvas, virtual_y, virtual_x)) return;
    int row = canvas->top + virtual_y - canvas->pan_y;
    int column = canvas->left + virtual_x - canvas->pan_x;
    if (attributes) attron(attributes);
    (void)mvaddch(row, column, value);
    if (attributes) attroff(attributes);
}

static void horizontal_virtual(const sc_tui_canvas *canvas, int y, int from, int to,
                               chtype value, chtype attributes) {
    if (from > to) { int swap = from; from = to; to = swap; }
    int first = from > canvas->pan_x ? from : canvas->pan_x;
    int last_visible = canvas->pan_x + canvas->width - 1;
    int last = to < last_visible ? to : last_visible;
    for (int x = first; x <= last; x++) put_virtual(canvas, y, x, value, attributes);
}

static void vertical_virtual(const sc_tui_canvas *canvas, int x, int from, int to,
                             chtype value, chtype attributes) {
    if (from > to) { int swap = from; from = to; to = swap; }
    int first = from > canvas->pan_y ? from : canvas->pan_y;
    int last_visible = canvas->pan_y + canvas->height - 1;
    int last = to < last_visible ? to : last_visible;
    for (int y = first; y <= last; y++) put_virtual(canvas, y, x, value, attributes);
}

static int scene_pair(sc_scene_style style) {
    switch (style) {
    case SC_SCENE_STYLE_PERSON: return 2;
    case SC_SCENE_STYLE_PRIMARY: return 3;
    case SC_SCENE_STYLE_SECONDARY: return 4;
    case SC_SCENE_STYLE_TERTIARY: return 5;
    case SC_SCENE_STYLE_GROUP: return 6;
    case SC_SCENE_STYLE_INFRASTRUCTURE: return 7;
    case SC_SCENE_STYLE_EXTERNAL:
    case SC_SCENE_STYLE_NOTE:
    case SC_SCENE_STYLE_NEUTRAL: return 1;
    }
    return 1;
}

static void draw_relationships(const sc_scene *scene,
                               const sc_tui_canvas *canvas, size_t selected,
                               size_t dynamic_step, int colors) {
    for (size_t i = 0; i < scene->edge_count; i++) {
        const sc_scene_edge *edge = &scene->edges[i];
        if (edge->source_index >= scene->node_count
            || edge->destination_index >= scene->node_count
            || edge->source_index == edge->destination_index) continue;
        const sc_scene_node *source = &scene->nodes[edge->source_index];
        const sc_scene_node *destination = &scene->nodes[edge->destination_index];
        int sx = source->x + source->width / 2;
        int sy = source->y + source->height / 2;
        int dx = destination->x + destination->width / 2;
        int dy = destination->y + destination->height / 2;
        int middle = sx + (dx - sx) / 2;
        int active = strcmp(scene->kind, "dynamic") != 0 || i == dynamic_step;
        int adjacent = selected < scene->node_count
                       && (selected == edge->source_index || selected == edge->destination_index);
        chtype attributes = 0;
        if (active || adjacent) attributes |= A_BOLD;
        if (colors) attributes |= COLOR_PAIR(active ? 1 : 8);
        horizontal_virtual(canvas, sy, sx, middle, ACS_HLINE, attributes);
        vertical_virtual(canvas, middle, sy, dy, ACS_VLINE, attributes);
        horizontal_virtual(canvas, dy, middle, dx, ACS_HLINE, attributes);
        put_virtual(canvas, dy, dx, '*', attributes);
    }
}

static void virtual_text(const sc_tui_canvas *canvas, int y, int x, const char *text,
                         int width, chtype attributes) {
    if (width <= 0 || y < canvas->pan_y || y >= canvas->pan_y + canvas->height) return;
    int start = x;
    const char *cursor = text ? text : "";
    if (start < canvas->pan_x) {
        size_t skip = (size_t)(canvas->pan_x - start);
        size_t length = strlen(cursor);
        if (skip >= length) return;
        while (skip < length && ((unsigned char)cursor[skip] & 0xc0U) == 0x80U) skip++;
        cursor += skip;
        width -= (int)skip;
        start = canvas->pan_x;
    }
    int available = canvas->pan_x + canvas->width - start;
    if (width > available) width = available;
    if (width <= 0) return;
    char safe[SC_DESCRIPTION_LIMIT + 1];
    size_t count = terminal_text(cursor, (size_t)width, safe, sizeof(safe));
    int row = canvas->top + y - canvas->pan_y;
    int column = canvas->left + start - canvas->pan_x;
    if (attributes) attron(attributes);
    (void)mvaddnstr(row, column, safe, (int)count);
    if (attributes) attroff(attributes);
}

static void draw_node(const sc_scene_node *node, const sc_tui_canvas *canvas,
                      int selected, int colors) {
    int x = node->x, y = node->y;
    if (x + node->width < canvas->pan_x || x >= canvas->pan_x + canvas->width
        || y + node->height < canvas->pan_y
        || y >= canvas->pan_y + canvas->height) return;
    chtype attributes = selected ? A_BOLD | A_REVERSE : A_BOLD;
    if (colors) attributes |= COLOR_PAIR(scene_pair(node->style));
    for (int row = 1; row < node->height - 1; row++)
        for (int column = 1; column < node->width - 1; column++)
            put_virtual(canvas, y + row, x + column, ' ', attributes);
    horizontal_virtual(canvas, y, x + 1, x + node->width - 2, ACS_HLINE, attributes);
    horizontal_virtual(canvas, y + node->height - 1, x + 1,
                       x + node->width - 2, ACS_HLINE, attributes);
    vertical_virtual(canvas, x, y + 1, y + node->height - 2, ACS_VLINE, attributes);
    vertical_virtual(canvas, x + node->width - 1, y + 1,
                     y + node->height - 2, ACS_VLINE, attributes);
    put_virtual(canvas, y, x, ACS_ULCORNER, attributes);
    put_virtual(canvas, y, x + node->width - 1, ACS_URCORNER, attributes);
    put_virtual(canvas, y + node->height - 1, x, ACS_LLCORNER, attributes);
    put_virtual(canvas, y + node->height - 1, x + node->width - 1,
                ACS_LRCORNER, attributes);
    char kind[64];
    (void)snprintf(kind, sizeof(kind), "[%s]", node->kind);
    virtual_text(canvas, y + 1, x + 2, node->name, node->width - 4, attributes);
    virtual_text(canvas, y + 2, x + 2, kind, node->width - 4, attributes);
    if (node->subtitle[0])
        virtual_text(canvas, y + 3, x + 2, node->subtitle,
                     node->width - 4, attributes);
    virtual_text(canvas, y + 5, x + 2, node->id, node->width - 4, attributes);
}

static void draw_views(const sc_tui_state *state, int top, int width, int height) {
    if (width <= 0) return;
    add_bounded_text(top, 1, "Views", width - 2,
                     A_BOLD | (state->colors ? COLOR_PAIR(1) : 0));
    size_t visible_count = height > 2 ? (size_t)height - 2U : 0U;
    size_t start = 0;
    if (visible_count && state->view_index >= visible_count)
        start = state->view_index - visible_count + 1U;
    for (size_t row = 0; row < visible_count && start + row < state->model->view_count;
         row++) {
        const sc_view *view = &state->model->views[start + row];
        char label[SC_KEY_LIMIT + 8];
        (void)snprintf(label, sizeof(label), "%c %s",
                       start + row == state->view_index ? '>' : ' ', view->key);
        chtype attributes = start + row == state->view_index ? A_REVERSE | A_BOLD : 0;
        add_bounded_text(top + 1 + (int)row, 1, label, width - 2, attributes);
    }
}

static int draw_wrapped(int row, int column, int width, int limit_row,
                        const char *label, const char *text, chtype label_attributes) {
    if (row >= limit_row || width <= 2) return row;
    add_bounded_text(row++, column, label, width, label_attributes);
    const char *cursor = text && text[0] ? text : "—";
    while (*cursor && row < limit_row) {
        while (*cursor == ' ' || *cursor == '\n' || *cursor == '\r' || *cursor == '\t') cursor++;
        if (!*cursor) break;
        size_t remaining = strlen(cursor);
        size_t take = remaining < (size_t)width ? remaining : (size_t)width;
        if (take < remaining) {
            size_t split = take;
            while (split > (size_t)width / 3U && cursor[split] != ' '
                   && cursor[split] != '\n') split--;
            if (split > (size_t)width / 3U) take = split;
        }
        take = utf8_prefix(cursor, take);
        if (!take) break;
        char line[SC_NAME_LIMIT + 1];
        size_t copy = take < sizeof(line) - 1U ? take : sizeof(line) - 1U;
        memcpy(line, cursor, copy); line[copy] = '\0';
        add_bounded_text(row++, column, line, width, 0);
        cursor += take;
    }
    return row + 1;
}

static void draw_details(const sc_tui_state *state, const sc_scene_node *nodes,
                         size_t count, int top, int left, int width, int height) {
    if (width <= 0 || count == 0 || state->selected >= count) return;
    const sc_scene_node *node = &nodes[state->selected];
    chtype heading = A_BOLD | (state->colors ? COLOR_PAIR(1) : 0);
    int row = top;
    add_bounded_text(row++, left + 1, "Details", width - 2, heading);
    row = draw_wrapped(row, left + 1, width - 2, top + height,
                       "Name", node->name, heading);
    row = draw_wrapped(row, left + 1, width - 2, top + height,
                       "Kind", node->kind, heading);
    if (node->subtitle[0])
        row = draw_wrapped(row, left + 1, width - 2, top + height,
                           "Technology", node->subtitle, heading);
    if (node->description[0])
        row = draw_wrapped(row, left + 1, width - 2, top + height,
                           "Description", node->description, heading);
    if (node->tags[0])
        (void)draw_wrapped(row, left + 1, width - 2, top + height,
                           "Tags", node->tags, heading);
}

static void ensure_selected_visible(sc_tui_state *state, const sc_scene_node *nodes,
                                    size_t count, int width, int height) {
    if (count == 0 || state->selected >= count || width < 1 || height < 1) return;
    const sc_scene_node *node = &nodes[state->selected];
    if (node->x < state->pan_x) state->pan_x = node->x;
    else if (node->x + node->width >= state->pan_x + width)
        state->pan_x = node->x + node->width - width + 1;
    if (node->y < state->pan_y) state->pan_y = node->y;
    else if (node->y + node->height >= state->pan_y + height)
        state->pan_y = node->y + node->height - height + 1;
    if (state->pan_x < 0) state->pan_x = 0;
    if (state->pan_y < 0) state->pan_y = 0;
}

static int lower_byte(unsigned char value) {
    return value < 0x80U ? tolower(value) : value;
}

static int contains_folded(const char *text, const char *query) {
    if (!query[0]) return 1;
    size_t text_size = strlen(text), query_size = strlen(query);
    if (query_size > text_size) return 0;
    for (size_t i = 0; i + query_size <= text_size; i++) {
        size_t j = 0;
        while (j < query_size
               && lower_byte((unsigned char)text[i + j])
                      == lower_byte((unsigned char)query[j])) j++;
        if (j == query_size) return 1;
    }
    return 0;
}

static void search_nodes(sc_tui_state *state, const sc_scene_node *nodes, size_t count) {
    char query[TUI_SEARCH_LIMIT + 1] = {0};
    int row = LINES > 0 ? LINES - 1 : 0;
    move(row, 0); clrtoeol();
    add_bounded_text(row, 0, " Search: ", COLS, A_REVERSE);
    int prompt = 9;
    echo(); curs_set(1);
    int result = mvgetnstr(row, prompt, query, (int)TUI_SEARCH_LIMIT);
    noecho(); curs_set(0);
    if (result == ERR || !query[0]) return;
    for (size_t i = 0; i < count; i++) {
        const sc_scene_node *node = &nodes[i];
        if (contains_folded(node->name, query)
            || contains_folded(node->description, query)
            || contains_folded(node->subtitle, query)
            || contains_folded(node->tags, query)
            || contains_folded(node->id, query)) {
            state->selected = i;
            return;
        }
    }
    beep();
}

static void switch_view(sc_tui_state *state, size_t index) {
    if (index >= state->model->view_count) return;
    state->view_index = index;
    state->selected = 0;
    state->dynamic_step = 0;
    state->pan_x = 0;
    state->pan_y = 0;
}

static void drill_down(sc_tui_state *state, const sc_scene_node *nodes, size_t count) {
    if (state->selected >= count) return;
    const char *id = nodes[state->selected].id;
    for (size_t i = 0; i < state->model->view_count; i++) {
        if (strcmp(state->model->views[i].scope_id, id) == 0) {
            switch_view(state, i);
            return;
        }
    }
    beep();
}

static void draw_help(const sc_tui_state *state) {
    (void)state;
    if (COLS < 8 || LINES < 5) return;
    const char *lines[] = {
        "Synapse Chart · Help", "", "Tab/n, p: next/previous node",
        "Arrows: pan diagram", "[/]: previous/next view", "Enter: drill down",
        "/: search", "</>: dynamic step", "Home: origin", "?: close help",
        "q/Esc: quit"
    };
    size_t count = sizeof(lines) / sizeof(lines[0]);
    int width = 48, height = (int)count + 2;
    if (width > COLS - 2) width = COLS - 2;
    if (height > LINES - 2) height = LINES - 2;
    int top = (LINES - height) / 2, left = (COLS - width) / 2;
    WINDOW *window = newwin(height, width, top, left);
    if (!window) return;
    box(window, 0, 0);
    for (size_t i = 0; i < count && (int)i + 1 < height - 1; i++)
        (void)mvwaddnstr(window, (int)i + 1, 2, lines[i], width - 4);
    wrefresh(window);
    delwin(window);
}

static void draw_scene_help(void) {
    if (COLS < 8 || LINES < 5) return;
    const char *lines[] = {
        "Synapse Knowledge Graph · Help", "",
        "Tab/n, p: next/previous note", "Arrows: pan graph", "/: search",
        "Home: origin", "?: close help", "q/Esc: quit"
    };
    size_t count = sizeof(lines) / sizeof(lines[0]);
    int width = 48, height = (int)count + 2;
    if (width > COLS - 2) width = COLS - 2;
    if (height > LINES - 2) height = LINES - 2;
    int top = (LINES - height) / 2, left = (COLS - width) / 2;
    WINDOW *window = newwin(height, width, top, left);
    if (!window) return;
    box(window, 0, 0);
    for (size_t i = 0; i < count && (int)i + 1 < height - 1; i++)
        (void)mvwaddnstr(window, (int)i + 1, 2, lines[i], width - 4);
    wrefresh(window);
    delwin(window);
}

static void setup_colors(sc_tui_state *state) {
    state->colors = 0;
    if (getenv("NO_COLOR") || !has_colors()) return;
    start_color(); use_default_colors();
    init_pair(1, COLOR_CYAN, -1);
    init_pair(2, COLOR_WHITE, -1);
    init_pair(3, COLOR_BLUE, -1);
    init_pair(4, COLOR_CYAN, -1);
    init_pair(5, COLOR_GREEN, -1);
    init_pair(6, COLOR_MAGENTA, -1);
    init_pair(7, COLOR_YELLOW, -1);
    init_pair(8, COLOR_BLACK, -1);
    state->colors = 1;
}

int sc_run_tui(const sc_model *model, const sc_view *initial_view,
               char *error, size_t error_size) {
    if (!model || !initial_view || !isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        tui_error(error, error_size, "native TUI requires an interactive terminal");
        return -1;
    }
    size_t initial_index = (size_t)(initial_view - model->views);
    if (initial_index >= model->view_count) {
        tui_error(error, error_size, "initial view is outside the model");
        return -1;
    }
    (void)setlocale(LC_CTYPE, "");
    sc_tui_state state = {.model = model, .view_index = initial_index};
    WINDOW *screen = initscr();
    if (!screen) {
        tui_error(error, error_size, "cannot initialize native TUI");
        return -1;
    }
    cbreak(); noecho(); keypad(stdscr, TRUE); curs_set(0);
    setup_colors(&state);
    int done = 0, failed = 0;
    while (!done) {
        const sc_view *view = &model->views[state.view_index];
        sc_scene scene;
        sc_scene_init(&scene);
        const sc_grid_layout layout = {
            .node_width = TUI_NODE_WIDTH, .node_height = TUI_NODE_HEIGHT,
            .gap_x = TUI_NODE_GAP_X, .gap_y = TUI_NODE_GAP_Y,
            .origin_x = 2, .origin_y = 2,
            .maximum_columns = TUI_COLUMNS_MAX, .reduce_columns_above = 3
        };
        if (sc_scene_build_c4(model, view, &scene, error, error_size) != 0
            || sc_scene_layout_grid(&scene, &layout, NULL, NULL,
                                    error, error_size) != 0) {
            sc_scene_free(&scene);
            failed = 1;
            if (!error[0]) tui_error(error, error_size,
                                     "view has no renderable terminal nodes");
            break;
        }
        if (state.selected >= scene.node_count) state.selected = scene.node_count - 1U;
        if (scene.edge_count == 0) state.dynamic_step = 0;
        else if (state.dynamic_step >= scene.edge_count)
            state.dynamic_step = scene.edge_count - 1U;
        erase();
        int rows, columns; getmaxyx(stdscr, rows, columns);
        int body_top = 1, body_height = rows > 2 ? rows - 2 : 0;
        int left_width = columns >= 82 ? 22 : 0;
        int detail_width = columns >= 112 ? 32 : (columns >= 72 ? 24 : 0);
        int canvas_left = left_width;
        int canvas_width = columns - left_width - detail_width;
        if (canvas_width < 1) canvas_width = 1;
        ensure_selected_visible(&state, scene.nodes, scene.node_count,
                                canvas_width, body_height);
        chtype header = A_BOLD | (state.colors ? COLOR_PAIR(1) : 0);
        char title[SC_TITLE_LIMIT + 80];
        (void)snprintf(title, sizeof(title), " Synapse Chart · %s · %s ",
                       scene.title, scene.kind);
        add_bounded_text(0, 0, title, columns, header);
        if (left_width) {
            draw_views(&state, body_top, left_width, body_height);
            for (int y = body_top; y < body_top + body_height; y++)
                (void)mvaddch(y, left_width - 1, ACS_VLINE);
        }
        sc_tui_canvas canvas = {.top = body_top, .left = canvas_left,
                                .height = body_height, .width = canvas_width,
                                .pan_x = state.pan_x, .pan_y = state.pan_y};
        draw_relationships(&scene, &canvas, state.selected,
                           state.dynamic_step, state.colors);
        for (size_t i = 0; i < scene.node_count; i++)
            draw_node(&scene.nodes[i], &canvas, i == state.selected, state.colors);
        if (detail_width) {
            int detail_left = columns - detail_width;
            for (int y = body_top; y < body_top + body_height; y++)
                (void)mvaddch(y, detail_left, ACS_VLINE);
            draw_details(&state, scene.nodes, scene.node_count, body_top, detail_left,
                         detail_width, body_height);
        }
        if (rows > 1) {
            char status[512];
            if (strcmp(scene.kind, "dynamic") == 0 && scene.edge_count)
                (void)snprintf(status, sizeof(status),
                               " %zu/%zu nodes · step %zu/%zu · Tab node · [/] view · arrows pan · / search · ? help · q ",
                               state.selected + 1U, scene.node_count,
                               state.dynamic_step + 1U, scene.edge_count);
            else
                (void)snprintf(status, sizeof(status),
                               " %zu/%zu nodes · Tab node · [/] view · arrows pan · / search · Enter drill · ? · q ",
                               state.selected + 1U, scene.node_count);
            attron(A_REVERSE);
            (void)mvaddnstr(rows - 1, 0, status, columns);
            for (int x = (int)strlen(status); x < columns; x++)
                (void)mvaddch(rows - 1, x, ' ');
            attroff(A_REVERSE);
        }
        refresh();
        if (state.help) { draw_help(&state); state.help = 0; }
        int content_right = 0, content_bottom = 0;
        for (size_t i = 0; i < scene.node_count; i++) {
            int right = scene.nodes[i].x + scene.nodes[i].width + 2;
            int bottom = scene.nodes[i].y + scene.nodes[i].height + 2;
            if (right > content_right) content_right = right;
            if (bottom > content_bottom) content_bottom = bottom;
        }
        int max_pan_x = content_right > canvas_width ? content_right - canvas_width : 0;
        int max_pan_y = content_bottom > body_height ? content_bottom - body_height : 0;
        int key = getch();
        if (key == 'q' || key == 27) done = 1;
        else if (key == '\t' || key == 'n') {
            state.selected = (state.selected + 1U) % scene.node_count;
            ensure_selected_visible(&state, scene.nodes, scene.node_count,
                                    canvas_width, body_height);
        } else if (key == KEY_BTAB || key == 'p') {
            state.selected = state.selected ? state.selected - 1U : scene.node_count - 1U;
            ensure_selected_visible(&state, scene.nodes, scene.node_count,
                                    canvas_width, body_height);
        } else if (key == KEY_LEFT) state.pan_x = state.pan_x >= 4 ? state.pan_x - 4 : 0;
        else if (key == KEY_RIGHT)
            state.pan_x = state.pan_x + 4 < max_pan_x ? state.pan_x + 4 : max_pan_x;
        else if (key == KEY_UP) state.pan_y = state.pan_y >= 2 ? state.pan_y - 2 : 0;
        else if (key == KEY_DOWN)
            state.pan_y = state.pan_y + 2 < max_pan_y ? state.pan_y + 2 : max_pan_y;
        else if (key == '[' && state.view_index > 0) switch_view(&state, state.view_index - 1U);
        else if (key == ']' && state.view_index + 1U < model->view_count)
            switch_view(&state, state.view_index + 1U);
        else if (key == '\n' || key == KEY_ENTER)
            drill_down(&state, scene.nodes, scene.node_count);
        else if (key == '/') {
            search_nodes(&state, scene.nodes, scene.node_count);
            ensure_selected_visible(&state, scene.nodes, scene.node_count,
                                    canvas_width, body_height);
        } else if (key == '>' && strcmp(scene.kind, "dynamic") == 0
                   && state.dynamic_step + 1U < scene.edge_count)
            state.dynamic_step++;
        else if (key == '<' && strcmp(scene.kind, "dynamic") == 0
                 && state.dynamic_step > 0)
            state.dynamic_step--;
        else if (key == KEY_HOME || key == '0') state.pan_x = state.pan_y = 0;
        else if (key == '?') state.help = 1;
        sc_scene_free(&scene);
    }
    endwin();
    return failed ? -1 : 0;
}

int sc_run_scene_tui(sc_scene *scene, char *error, size_t error_size) {
    if (!scene || !isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        tui_error(error, error_size, "native TUI requires an interactive terminal");
        return -1;
    }
    const sc_grid_layout layout = {
        .node_width = TUI_NODE_WIDTH, .node_height = TUI_NODE_HEIGHT,
        .gap_x = TUI_NODE_GAP_X, .gap_y = TUI_NODE_GAP_Y,
        .origin_x = 2, .origin_y = 2,
        .maximum_columns = TUI_COLUMNS_MAX, .reduce_columns_above = 3
    };
    if (sc_scene_layout_grid(scene, &layout, NULL, NULL, error, error_size) != 0)
        return -1;
    (void)setlocale(LC_CTYPE, "");
    sc_tui_state state = {0};
    WINDOW *screen = initscr();
    if (!screen) {
        tui_error(error, error_size, "cannot initialize native TUI");
        return -1;
    }
    cbreak(); noecho(); keypad(stdscr, TRUE); curs_set(0);
    setup_colors(&state);
    int done = 0;
    while (!done) {
        erase();
        int rows, columns; getmaxyx(stdscr, rows, columns);
        int body_top = 1, body_height = rows > 2 ? rows - 2 : 0;
        int detail_width = columns >= 72 ? (columns >= 112 ? 32 : 24) : 0;
        int canvas_width = columns - detail_width;
        if (canvas_width < 1) canvas_width = 1;
        if (state.selected >= scene->node_count) state.selected = scene->node_count - 1U;
        ensure_selected_visible(&state, scene->nodes, scene->node_count,
                                canvas_width, body_height);
        chtype header = A_BOLD | (state.colors ? COLOR_PAIR(1) : 0);
        char title[SC_TITLE_LIMIT + 80];
        (void)snprintf(title, sizeof(title), " Synapse Chart · %s · %s ",
                       scene->title, scene->kind);
        add_bounded_text(0, 0, title, columns, header);
        sc_tui_canvas canvas = {.top = body_top, .left = 0,
                                .height = body_height, .width = canvas_width,
                                .pan_x = state.pan_x, .pan_y = state.pan_y};
        draw_relationships(scene, &canvas, state.selected, 0, state.colors);
        for (size_t i = 0; i < scene->node_count; i++)
            draw_node(&scene->nodes[i], &canvas, i == state.selected, state.colors);
        if (detail_width) {
            int detail_left = columns - detail_width;
            for (int y = body_top; y < body_top + body_height; y++)
                (void)mvaddch(y, detail_left, ACS_VLINE);
            draw_details(&state, scene->nodes, scene->node_count, body_top,
                         detail_left, detail_width, body_height);
        }
        if (rows > 1) {
            char status[320];
            (void)snprintf(status, sizeof(status),
                           " %zu/%zu notes · Tab note · arrows pan · / search · ? help · q ",
                           state.selected + 1U, scene->node_count);
            attron(A_REVERSE);
            (void)mvaddnstr(rows - 1, 0, status, columns);
            for (int x = (int)strlen(status); x < columns; x++)
                (void)mvaddch(rows - 1, x, ' ');
            attroff(A_REVERSE);
        }
        refresh();
        if (state.help) { draw_scene_help(); state.help = 0; }
        int content_right = 0, content_bottom = 0;
        for (size_t i = 0; i < scene->node_count; i++) {
            int right = scene->nodes[i].x + scene->nodes[i].width + 2;
            int bottom = scene->nodes[i].y + scene->nodes[i].height + 2;
            if (right > content_right) content_right = right;
            if (bottom > content_bottom) content_bottom = bottom;
        }
        int max_pan_x = content_right > canvas_width ? content_right - canvas_width : 0;
        int max_pan_y = content_bottom > body_height ? content_bottom - body_height : 0;
        int key = getch();
        if (key == 'q' || key == 27) done = 1;
        else if (key == '\t' || key == 'n') {
            state.selected = (state.selected + 1U) % scene->node_count;
            ensure_selected_visible(&state, scene->nodes, scene->node_count,
                                    canvas_width, body_height);
        } else if (key == KEY_BTAB || key == 'p') {
            state.selected = state.selected ? state.selected - 1U : scene->node_count - 1U;
            ensure_selected_visible(&state, scene->nodes, scene->node_count,
                                    canvas_width, body_height);
        } else if (key == KEY_LEFT) state.pan_x = state.pan_x >= 4 ? state.pan_x - 4 : 0;
        else if (key == KEY_RIGHT)
            state.pan_x = state.pan_x + 4 < max_pan_x ? state.pan_x + 4 : max_pan_x;
        else if (key == KEY_UP) state.pan_y = state.pan_y >= 2 ? state.pan_y - 2 : 0;
        else if (key == KEY_DOWN)
            state.pan_y = state.pan_y + 2 < max_pan_y ? state.pan_y + 2 : max_pan_y;
        else if (key == '/') {
            search_nodes(&state, scene->nodes, scene->node_count);
            ensure_selected_visible(&state, scene->nodes, scene->node_count,
                                    canvas_width, body_height);
        } else if (key == KEY_HOME || key == '0') state.pan_x = state.pan_y = 0;
        else if (key == '?') state.help = 1;
    }
    endwin();
    return 0;
}
