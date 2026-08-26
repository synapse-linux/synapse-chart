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
    const sc_element *element;
    int x;
    int y;
} sc_tui_node;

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
    int italian;
} sc_tui_state;

static void tui_error(char *error, size_t error_size, const char *message) {
    if (error && error_size) (void)snprintf(error, error_size, "%s", message);
}

static int node_index(const sc_tui_node *nodes, size_t count, const char *id) {
    for (size_t i = 0; i < count; i++)
        if (strcmp(nodes[i].element->id, id) == 0) return (int)i;
    return -1;
}

static int collect_nodes(const sc_model *model, const sc_view *view,
                         sc_tui_node **nodes_out, size_t *count_out) {
    sc_tui_node *nodes = calloc(SC_MAX_VIEW_REFS, sizeof(*nodes));
    if (!nodes) return -1;
    size_t count = 0;
    for (size_t i = 0; i < view->element_count; i++) {
        const sc_element *element = sc_find_element(model, view->elements[i].id);
        if (element && node_index(nodes, count, element->id) < 0) {
            if (count >= SC_MAX_VIEW_REFS) { free(nodes); return -1; }
            nodes[count++].element = element;
        }
    }
    if (count == 0) {
        for (size_t i = 0; i < view->relationship_count; i++) {
            const sc_relationship *relationship =
                sc_find_relationship(model, view->relationships[i].id);
            if (!relationship) continue;
            const sc_element *source = sc_find_element(model, relationship->source_id);
            const sc_element *destination =
                sc_find_element(model, relationship->destination_id);
            if (source && node_index(nodes, count, source->id) < 0) {
                if (count >= SC_MAX_VIEW_REFS) { free(nodes); return -1; }
                nodes[count++].element = source;
            }
            if (destination && node_index(nodes, count, destination->id) < 0) {
                if (count >= SC_MAX_VIEW_REFS) { free(nodes); return -1; }
                nodes[count++].element = destination;
            }
        }
    }
    if (count == 0) { free(nodes); return -1; }
    size_t columns = 1;
    while (columns * columns < count && columns < TUI_COLUMNS_MAX) columns++;
    if (columns > 3 && count < columns * (columns - 1U)) columns--;
    for (size_t i = 0; i < count; i++) {
        nodes[i].x = 2 + (int)(i % columns) * (TUI_NODE_WIDTH + TUI_NODE_GAP_X);
        nodes[i].y = 2 + (int)(i / columns) * (TUI_NODE_HEIGHT + TUI_NODE_GAP_Y);
    }
    *nodes_out = nodes;
    *count_out = count;
    return 0;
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
    size_t count = utf8_prefix(text, wanted);
    if (count >= capacity) count = utf8_prefix(text, capacity - 1U);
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

static int element_pair(sc_element_kind kind) {
    switch (kind) {
    case SC_ELEMENT_PERSON: return 2;
    case SC_ELEMENT_SOFTWARE_SYSTEM:
    case SC_ELEMENT_SOFTWARE_SYSTEM_INSTANCE: return 3;
    case SC_ELEMENT_CONTAINER:
    case SC_ELEMENT_CONTAINER_INSTANCE: return 4;
    case SC_ELEMENT_COMPONENT: return 5;
    case SC_ELEMENT_DEPLOYMENT_NODE: return 6;
    case SC_ELEMENT_INFRASTRUCTURE_NODE: return 7;
    }
    return 1;
}

static void draw_relationships(const sc_model *model, const sc_view *view,
                               const sc_tui_node *nodes, size_t node_count,
                               const sc_tui_canvas *canvas, size_t selected,
                               size_t dynamic_step, int colors) {
    for (size_t i = 0; i < view->relationship_count; i++) {
        const sc_relationship *relationship =
            sc_find_relationship(model, view->relationships[i].id);
        if (!relationship) continue;
        int source = node_index(nodes, node_count, relationship->source_id);
        int destination = node_index(nodes, node_count, relationship->destination_id);
        if (source < 0 || destination < 0 || source == destination) continue;
        int sx = nodes[source].x + TUI_NODE_WIDTH / 2;
        int sy = nodes[source].y + TUI_NODE_HEIGHT / 2;
        int dx = nodes[destination].x + TUI_NODE_WIDTH / 2;
        int dy = nodes[destination].y + TUI_NODE_HEIGHT / 2;
        int middle = sx + (dx - sx) / 2;
        int active = view->kind != SC_VIEW_DYNAMIC || i == dynamic_step;
        int adjacent = selected < node_count
                       && (strcmp(nodes[selected].element->id, relationship->source_id) == 0
                           || strcmp(nodes[selected].element->id,
                                     relationship->destination_id) == 0);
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

static void draw_node(const sc_tui_node *node, const sc_tui_canvas *canvas,
                      int selected, int colors) {
    int x = node->x, y = node->y;
    if (x + TUI_NODE_WIDTH < canvas->pan_x || x >= canvas->pan_x + canvas->width
        || y + TUI_NODE_HEIGHT < canvas->pan_y
        || y >= canvas->pan_y + canvas->height) return;
    chtype attributes = selected ? A_BOLD | A_REVERSE : A_BOLD;
    if (colors) attributes |= COLOR_PAIR(element_pair(node->element->kind));
    for (int row = 1; row < TUI_NODE_HEIGHT - 1; row++)
        for (int column = 1; column < TUI_NODE_WIDTH - 1; column++)
            put_virtual(canvas, y + row, x + column, ' ', attributes);
    horizontal_virtual(canvas, y, x + 1, x + TUI_NODE_WIDTH - 2, ACS_HLINE, attributes);
    horizontal_virtual(canvas, y + TUI_NODE_HEIGHT - 1, x + 1,
                       x + TUI_NODE_WIDTH - 2, ACS_HLINE, attributes);
    vertical_virtual(canvas, x, y + 1, y + TUI_NODE_HEIGHT - 2, ACS_VLINE, attributes);
    vertical_virtual(canvas, x + TUI_NODE_WIDTH - 1, y + 1,
                     y + TUI_NODE_HEIGHT - 2, ACS_VLINE, attributes);
    put_virtual(canvas, y, x, ACS_ULCORNER, attributes);
    put_virtual(canvas, y, x + TUI_NODE_WIDTH - 1, ACS_URCORNER, attributes);
    put_virtual(canvas, y + TUI_NODE_HEIGHT - 1, x, ACS_LLCORNER, attributes);
    put_virtual(canvas, y + TUI_NODE_HEIGHT - 1, x + TUI_NODE_WIDTH - 1,
                ACS_LRCORNER, attributes);
    char kind[64];
    (void)snprintf(kind, sizeof(kind), "[%s]", sc_element_kind_name(node->element->kind));
    virtual_text(canvas, y + 1, x + 2, node->element->name, TUI_NODE_WIDTH - 4, attributes);
    virtual_text(canvas, y + 2, x + 2, kind, TUI_NODE_WIDTH - 4, attributes);
    if (node->element->technology[0])
        virtual_text(canvas, y + 3, x + 2, node->element->technology,
                     TUI_NODE_WIDTH - 4, attributes);
    virtual_text(canvas, y + 5, x + 2, node->element->id,
                 TUI_NODE_WIDTH - 4, attributes);
}

static void draw_views(const sc_tui_state *state, int top, int width, int height) {
    if (width <= 0) return;
    add_bounded_text(top, 1, state->italian ? "Viste" : "Views", width - 2,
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

static void draw_details(const sc_tui_state *state, const sc_tui_node *nodes,
                         size_t count, int top, int left, int width, int height) {
    if (width <= 0 || count == 0 || state->selected >= count) return;
    const sc_element *element = nodes[state->selected].element;
    chtype heading = A_BOLD | (state->colors ? COLOR_PAIR(1) : 0);
    int row = top;
    add_bounded_text(row++, left + 1, state->italian ? "Dettagli" : "Details",
                     width - 2, heading);
    row = draw_wrapped(row, left + 1, width - 2, top + height,
                       state->italian ? "Nome" : "Name", element->name, heading);
    row = draw_wrapped(row, left + 1, width - 2, top + height,
                       state->italian ? "Tipo" : "Kind",
                       sc_element_kind_name(element->kind), heading);
    if (element->technology[0])
        row = draw_wrapped(row, left + 1, width - 2, top + height,
                           state->italian ? "Tecnologia" : "Technology",
                           element->technology, heading);
    if (element->description[0])
        row = draw_wrapped(row, left + 1, width - 2, top + height,
                           state->italian ? "Descrizione" : "Description",
                           element->description, heading);
    if (element->tags[0])
        (void)draw_wrapped(row, left + 1, width - 2, top + height,
                           "Tag", element->tags, heading);
}

static void ensure_selected_visible(sc_tui_state *state, const sc_tui_node *nodes,
                                    size_t count, int width, int height) {
    if (count == 0 || state->selected >= count || width < 1 || height < 1) return;
    const sc_tui_node *node = &nodes[state->selected];
    if (node->x < state->pan_x) state->pan_x = node->x;
    else if (node->x + TUI_NODE_WIDTH >= state->pan_x + width)
        state->pan_x = node->x + TUI_NODE_WIDTH - width + 1;
    if (node->y < state->pan_y) state->pan_y = node->y;
    else if (node->y + TUI_NODE_HEIGHT >= state->pan_y + height)
        state->pan_y = node->y + TUI_NODE_HEIGHT - height + 1;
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

static void search_nodes(sc_tui_state *state, const sc_tui_node *nodes, size_t count) {
    char query[TUI_SEARCH_LIMIT + 1] = {0};
    int row = LINES > 0 ? LINES - 1 : 0;
    move(row, 0); clrtoeol();
    add_bounded_text(row, 0, state->italian ? " Cerca: " : " Search: ", COLS, A_REVERSE);
    int prompt = state->italian ? 8 : 9;
    echo(); curs_set(1);
    int result = mvgetnstr(row, prompt, query, (int)TUI_SEARCH_LIMIT);
    noecho(); curs_set(0);
    if (result == ERR || !query[0]) return;
    for (size_t i = 0; i < count; i++) {
        const sc_element *element = nodes[i].element;
        if (contains_folded(element->name, query)
            || contains_folded(element->description, query)
            || contains_folded(element->technology, query)
            || contains_folded(element->tags, query)
            || contains_folded(element->id, query)) {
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

static void drill_down(sc_tui_state *state, const sc_tui_node *nodes, size_t count) {
    if (state->selected >= count) return;
    const char *id = nodes[state->selected].element->id;
    for (size_t i = 0; i < state->model->view_count; i++) {
        if (strcmp(state->model->views[i].scope_id, id) == 0) {
            switch_view(state, i);
            return;
        }
    }
    beep();
}

static void draw_help(const sc_tui_state *state) {
    if (COLS < 8 || LINES < 5) return;
    const char *lines_it[] = {
        "Synapse Chart · Aiuto", "", "Tab/n, p: nodo successivo/precedente",
        "Frecce: sposta il diagramma", "[/]: vista precedente/successiva",
        "Invio: approfondisci", "/: cerca", "</>: passo dinamico",
        "Home: origine", "?: chiudi aiuto", "q/Esc: esci"
    };
    const char *lines_en[] = {
        "Synapse Chart · Help", "", "Tab/n, p: next/previous node",
        "Arrows: pan diagram", "[/]: previous/next view", "Enter: drill down",
        "/: search", "</>: dynamic step", "Home: origin", "?: close help",
        "q/Esc: quit"
    };
    const char **lines = state->italian ? lines_it : lines_en;
    size_t count = state->italian ? sizeof(lines_it) / sizeof(lines_it[0])
                                  : sizeof(lines_en) / sizeof(lines_en[0]);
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
    (void)setlocale(LC_ALL, "");
    const char *locale = setlocale(LC_MESSAGES, NULL);
    sc_tui_state state = {.model = model, .view_index = initial_index,
                          .italian = locale && strncmp(locale, "it", 2) == 0};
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
        sc_tui_node *nodes = NULL; size_t node_count = 0;
        if (collect_nodes(model, view, &nodes, &node_count) != 0) {
            failed = 1;
            tui_error(error, error_size, "view has no renderable terminal nodes");
            break;
        }
        if (state.selected >= node_count) state.selected = node_count - 1U;
        if (view->relationship_count == 0) state.dynamic_step = 0;
        else if (state.dynamic_step >= view->relationship_count)
            state.dynamic_step = view->relationship_count - 1U;
        erase();
        int rows, columns; getmaxyx(stdscr, rows, columns);
        int body_top = 1, body_height = rows > 2 ? rows - 2 : 0;
        int left_width = columns >= 82 ? 22 : 0;
        int detail_width = columns >= 112 ? 32 : (columns >= 72 ? 24 : 0);
        int canvas_left = left_width;
        int canvas_width = columns - left_width - detail_width;
        if (canvas_width < 1) canvas_width = 1;
        ensure_selected_visible(&state, nodes, node_count, canvas_width, body_height);
        chtype header = A_BOLD | (state.colors ? COLOR_PAIR(1) : 0);
        char title[SC_TITLE_LIMIT + 80];
        (void)snprintf(title, sizeof(title), " Synapse Chart · %s · %s ",
                       view->title, sc_view_kind_name(view->kind));
        add_bounded_text(0, 0, title, columns, header);
        if (left_width) {
            draw_views(&state, body_top, left_width, body_height);
            for (int y = body_top; y < body_top + body_height; y++)
                (void)mvaddch(y, left_width - 1, ACS_VLINE);
        }
        sc_tui_canvas canvas = {.top = body_top, .left = canvas_left,
                                .height = body_height, .width = canvas_width,
                                .pan_x = state.pan_x, .pan_y = state.pan_y};
        draw_relationships(model, view, nodes, node_count, &canvas, state.selected,
                           state.dynamic_step, state.colors);
        for (size_t i = 0; i < node_count; i++)
            draw_node(&nodes[i], &canvas, i == state.selected, state.colors);
        if (detail_width) {
            int detail_left = columns - detail_width;
            for (int y = body_top; y < body_top + body_height; y++)
                (void)mvaddch(y, detail_left, ACS_VLINE);
            draw_details(&state, nodes, node_count, body_top, detail_left,
                         detail_width, body_height);
        }
        if (rows > 1) {
            char status[512];
            if (view->kind == SC_VIEW_DYNAMIC && view->relationship_count)
                (void)snprintf(status, sizeof(status),
                               state.italian
                                   ? " %zu/%zu nodi · passo %zu/%zu · Tab nodo · [/] vista · frecce sposta · / cerca · ? aiuto · q "
                                   : " %zu/%zu nodes · step %zu/%zu · Tab node · [/] view · arrows pan · / search · ? help · q ",
                               state.selected + 1U, node_count, state.dynamic_step + 1U,
                               view->relationship_count);
            else
                (void)snprintf(status, sizeof(status),
                               state.italian
                                   ? " %zu/%zu nodi · Tab nodo · [/] vista · frecce sposta · / cerca · Invio approfondisci · ? · q "
                                   : " %zu/%zu nodes · Tab node · [/] view · arrows pan · / search · Enter drill · ? · q ",
                               state.selected + 1U, node_count);
            attron(A_REVERSE);
            (void)mvaddnstr(rows - 1, 0, status, columns);
            for (int x = (int)strlen(status); x < columns; x++) (void)mvaddch(rows - 1, x, ' ');
            attroff(A_REVERSE);
        }
        refresh();
        if (state.help) { draw_help(&state); state.help = 0; }
        int content_right = 0, content_bottom = 0;
        for (size_t i = 0; i < node_count; i++) {
            int right = nodes[i].x + TUI_NODE_WIDTH + 2;
            int bottom = nodes[i].y + TUI_NODE_HEIGHT + 2;
            if (right > content_right) content_right = right;
            if (bottom > content_bottom) content_bottom = bottom;
        }
        int max_pan_x = content_right > canvas_width ? content_right - canvas_width : 0;
        int max_pan_y = content_bottom > body_height ? content_bottom - body_height : 0;
        int key = getch();
        if (key == 'q' || key == 27) done = 1;
        else if (key == '\t' || key == 'n') {
            state.selected = (state.selected + 1U) % node_count;
            ensure_selected_visible(&state, nodes, node_count, canvas_width, body_height);
        } else if (key == KEY_BTAB || key == 'p') {
            state.selected = state.selected ? state.selected - 1U : node_count - 1U;
            ensure_selected_visible(&state, nodes, node_count, canvas_width, body_height);
        } else if (key == KEY_LEFT) state.pan_x = state.pan_x >= 4 ? state.pan_x - 4 : 0;
        else if (key == KEY_RIGHT)
            state.pan_x = state.pan_x + 4 < max_pan_x ? state.pan_x + 4 : max_pan_x;
        else if (key == KEY_UP) state.pan_y = state.pan_y >= 2 ? state.pan_y - 2 : 0;
        else if (key == KEY_DOWN)
            state.pan_y = state.pan_y + 2 < max_pan_y ? state.pan_y + 2 : max_pan_y;
        else if (key == '[' && state.view_index > 0) switch_view(&state, state.view_index - 1U);
        else if (key == ']' && state.view_index + 1U < model->view_count)
            switch_view(&state, state.view_index + 1U);
        else if ((key == '\n' || key == KEY_ENTER)) drill_down(&state, nodes, node_count);
        else if (key == '/') {
            search_nodes(&state, nodes, node_count);
            ensure_selected_visible(&state, nodes, node_count, canvas_width, body_height);
        } else if (key == '>' && view->kind == SC_VIEW_DYNAMIC
                   && state.dynamic_step + 1U < view->relationship_count)
            state.dynamic_step++;
        else if (key == '<' && view->kind == SC_VIEW_DYNAMIC && state.dynamic_step > 0)
            state.dynamic_step--;
        else if (key == KEY_HOME || key == '0') state.pan_x = state.pan_y = 0;
        else if (key == '?') state.help = 1;
        free(nodes);
    }
    endwin();
    return failed ? -1 : 0;
}
