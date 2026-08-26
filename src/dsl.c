// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "chart_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DSL_LINE_LIMIT 16384U
#define DSL_TOKEN_LIMIT 64U
#define DSL_DEPTH_LIMIT 64U

typedef struct {
    char *text;
    int quoted;
} dsl_token;

typedef enum {
    DSL_FRAME_WORKSPACE,
    DSL_FRAME_MODEL,
    DSL_FRAME_VIEWS,
    DSL_FRAME_ELEMENT,
    DSL_FRAME_DEPLOYMENT_ENVIRONMENT,
    DSL_FRAME_DEPLOYMENT_NODE,
    DSL_FRAME_GROUP,
    DSL_FRAME_VIEW,
    DSL_FRAME_RELATIONSHIP,
    DSL_FRAME_IGNORE
} dsl_frame_kind;

typedef struct {
    dsl_frame_kind kind;
    char id[SC_ID_LIMIT + 1];
    char environment[SC_NAME_LIMIT + 1];
    size_t relationship_index;
} dsl_frame;

typedef struct {
    sc_model *model;
    dsl_frame frames[DSL_DEPTH_LIMIT];
    size_t depth;
    sc_view active_view;
    int active_view_open;
    int active_view_include_all;
    int hierarchical_ids;
    size_t relationship_serial;
    size_t deployment_serial;
    size_t instance_serial;
    size_t line;
    char *error;
    size_t error_size;
} dsl_parser;

static void dsl_error(dsl_parser *parser, const char *format, ...) {
    if (!parser->error || parser->error_size == 0 || parser->error[0]) return;
    size_t used = (size_t)snprintf(parser->error, parser->error_size,
                                   "DSL line %zu: ", parser->line);
    if (used >= parser->error_size) return;
    va_list arguments;
    va_start(arguments, format);
    (void)vsnprintf(parser->error + used, parser->error_size - used, format, arguments);
    va_end(arguments);
}

static int copy_bound(dsl_parser *parser, char *destination, size_t capacity,
                      const char *source, const char *field) {
    size_t length = source ? strlen(source) : 0;
    if (length >= capacity) {
        dsl_error(parser, "%s exceeds its bound", field);
        return -1;
    }
    if (length) memcpy(destination, source, length);
    destination[length] = '\0';
    return 0;
}

static int utf8_valid(const unsigned char *data, size_t size) {
    size_t i = 0;
    while (i < size) {
        unsigned char ch = data[i++];
        if (ch < 0x80U) { if (ch == 0) return 0; continue; }
        unsigned length;
        uint32_t code;
        if ((ch & 0xe0U) == 0xc0U) { length = 2; code = ch & 0x1fU; if (code < 2) return 0; }
        else if ((ch & 0xf0U) == 0xe0U) { length = 3; code = ch & 0x0fU; }
        else if ((ch & 0xf8U) == 0xf0U) { length = 4; code = ch & 0x07U; }
        else return 0;
        if (i + length - 1 > size) return 0;
        for (unsigned j = 1; j < length; j++) {
            unsigned char next = data[i++];
            if ((next & 0xc0U) != 0x80U) return 0;
            code = (code << 6) | (next & 0x3fU);
        }
        if ((length == 3 && code < 0x800U) || (length == 4 && code < 0x10000U)
            || code > 0x10ffffU || (code >= 0xd800U && code <= 0xdfffU)) return 0;
    }
    return 1;
}

static void tokens_free(dsl_token *tokens, size_t count) {
    for (size_t i = 0; i < count; i++) free(tokens[i].text);
}

static int token_add(dsl_parser *parser, dsl_token *tokens, size_t *count,
                     const char *text, size_t size, int quoted) {
    if (*count >= DSL_TOKEN_LIMIT || size > SC_DESCRIPTION_LIMIT) {
        dsl_error(parser, "statement exceeds token or text bound");
        return -1;
    }
    char *copy = malloc(size + 1);
    if (!copy) {
        dsl_error(parser, "allocation failure");
        return -1;
    }
    if (size) memcpy(copy, text, size);
    copy[size] = '\0';
    tokens[*count].text = copy;
    tokens[*count].quoted = quoted;
    (*count)++;
    return 0;
}

static int lex_quoted(dsl_parser *parser, const char *line, size_t size, size_t *offset,
                      dsl_token *tokens, size_t *count) {
    char decoded[SC_DESCRIPTION_LIMIT + 1];
    size_t output = 0;
    size_t i = *offset + 1;
    int closed = 0;
    while (i < size) {
        unsigned char ch = (unsigned char)line[i++];
        if (ch == '"') { closed = 1; break; }
        if (ch == '\\') {
            if (i >= size) break;
            ch = (unsigned char)line[i++];
            if (ch == 'n') ch = '\n';
            else if (ch == 'r') ch = '\r';
            else if (ch == 't') ch = '\t';
            else if (ch != '"' && ch != '\\') {
                dsl_error(parser, "unsupported string escape");
                return -1;
            }
        }
        if (ch == 0 || output >= SC_DESCRIPTION_LIMIT) {
            dsl_error(parser, "quoted text exceeds bound or contains NUL");
            return -1;
        }
        decoded[output++] = (char)ch;
    }
    if (!closed) {
        dsl_error(parser, "unterminated quoted string");
        return -1;
    }
    *offset = i;
    return token_add(parser, tokens, count, decoded, output, 1);
}

static int lex_line(dsl_parser *parser, const char *line, size_t size,
                    dsl_token *tokens, size_t *count) {
    *count = 0;
    size_t i = 0;
    while (i < size) {
        unsigned char ch = (unsigned char)line[i];
        if (ch == ' ' || ch == '\t' || ch == '\r') { i++; continue; }
        if (ch == '/' && i + 1 < size && line[i + 1] == '/') break;
        if (ch == '"') {
            if (lex_quoted(parser, line, size, &i, tokens, count) != 0) goto fail;
            continue;
        }
        if (ch == '-' && i + 1 < size && line[i + 1] == '>') {
            if (token_add(parser, tokens, count, "->", 2, 0) != 0) goto fail;
            i += 2;
            continue;
        }
        if (ch == '{' || ch == '}' || ch == '=' || ch == ',') {
            char symbol[2] = {(char)ch, '\0'};
            if (token_add(parser, tokens, count, symbol, 1, 0) != 0) goto fail;
            i++;
            continue;
        }
        size_t start = i;
        while (i < size) {
            ch = (unsigned char)line[i];
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '"'
                || ch == '{' || ch == '}' || ch == '=' || ch == ',') break;
            if ((ch == '/' && i + 1 < size && line[i + 1] == '/')
                || (ch == '-' && i + 1 < size && line[i + 1] == '>')) break;
            i++;
        }
        if (i == start || token_add(parser, tokens, count, line + start, i - start, 0) != 0)
            goto fail;
    }
    return 0;
fail:
    tokens_free(tokens, *count);
    *count = 0;
    return -1;
}

static int token_is(const dsl_token *token, const char *text) {
    return token && strcmp(token->text, text) == 0;
}

static int has_token(const dsl_token *tokens, size_t count, const char *text) {
    for (size_t i = 0; i < count; i++) if (token_is(&tokens[i], text)) return 1;
    return 0;
}

static int push_frame(dsl_parser *parser, dsl_frame_kind kind, const char *id,
                      const char *environment, size_t relationship_index) {
    if (parser->depth >= DSL_DEPTH_LIMIT) {
        dsl_error(parser, "nesting exceeds limit");
        return -1;
    }
    dsl_frame *frame = &parser->frames[parser->depth++];
    memset(frame, 0, sizeof(*frame));
    frame->kind = kind;
    frame->relationship_index = relationship_index;
    if (copy_bound(parser, frame->id, sizeof(frame->id), id ? id : "", "frame id") != 0
        || copy_bound(parser, frame->environment, sizeof(frame->environment),
                      environment ? environment : "", "environment") != 0) {
        parser->depth--;
        return -1;
    }
    return 0;
}

static const dsl_frame *nearest_frame(const dsl_parser *parser, dsl_frame_kind kind) {
    for (size_t i = parser->depth; i > 0; i--)
        if (parser->frames[i - 1].kind == kind) return &parser->frames[i - 1];
    return NULL;
}

static const char *current_element_id(const dsl_parser *parser) {
    for (size_t i = parser->depth; i > 0; i--) {
        dsl_frame_kind kind = parser->frames[i - 1].kind;
        if (kind == DSL_FRAME_ELEMENT || kind == DSL_FRAME_DEPLOYMENT_NODE)
            return parser->frames[i - 1].id;
    }
    return "";
}

static const char *current_environment(const dsl_parser *parser) {
    const dsl_frame *frame = nearest_frame(parser, DSL_FRAME_DEPLOYMENT_ENVIRONMENT);
    return frame ? frame->environment : "";
}

static int grow_items(void **items, size_t *capacity, size_t count, size_t item_size,
                      size_t maximum) {
    if (count < *capacity) return 0;
    if (count >= maximum) return -1;
    size_t next = *capacity ? *capacity * 2U : 32U;
    if (next > maximum) next = maximum;
    if (next <= count || next > SIZE_MAX / item_size) return -1;
    void *grown = realloc(*items, next * item_size);
    if (!grown) return -1;
    memset((char *)grown + *capacity * item_size, 0, (next - *capacity) * item_size);
    *items = grown;
    *capacity = next;
    return 0;
}

static int model_add_element(dsl_parser *parser, const sc_element *element) {
    if (sc_find_element(parser->model, element->id)) {
        dsl_error(parser, "duplicate element id: %s", element->id);
        return -1;
    }
    if (grow_items((void **)&parser->model->elements, &parser->model->element_capacity,
                   parser->model->element_count, sizeof(*parser->model->elements),
                   SC_MAX_ELEMENTS) != 0) {
        dsl_error(parser, "element limit or allocation failure");
        return -1;
    }
    parser->model->elements[parser->model->element_count++] = *element;
    return 0;
}

static int model_add_relationship(dsl_parser *parser, const sc_relationship *relationship,
                                  size_t *index_out) {
    if (parser->model->relationship_count >= SC_MAX_RELATIONSHIPS
        || grow_items((void **)&parser->model->relationships,
                      &parser->model->relationship_capacity,
                      parser->model->relationship_count,
                      sizeof(*parser->model->relationships), SC_MAX_RELATIONSHIPS) != 0) {
        dsl_error(parser, "relationship limit or allocation failure");
        return -1;
    }
    if (index_out) *index_out = parser->model->relationship_count;
    parser->model->relationships[parser->model->relationship_count++] = *relationship;
    return 0;
}

static int model_add_view(dsl_parser *parser, sc_view *view) {
    if (sc_find_view(parser->model, view->key)) {
        dsl_error(parser, "duplicate view key: %s", view->key);
        return -1;
    }
    if (grow_items((void **)&parser->model->views, &parser->model->view_capacity,
                   parser->model->view_count, sizeof(*parser->model->views),
                   SC_MAX_VIEWS) != 0) {
        dsl_error(parser, "view limit or allocation failure");
        return -1;
    }
    parser->model->views[parser->model->view_count++] = *view;
    memset(view, 0, sizeof(*view));
    return 0;
}

static const sc_element *resolve_element(const dsl_parser *parser, const char *reference,
                                         int report_error) {
    const sc_element *exact = sc_find_element(parser->model, reference);
    if (exact) return exact;
    const sc_element *match = NULL;
    size_t reference_size = strlen(reference);
    for (size_t i = 0; i < parser->model->element_count; i++) {
        const char *id = parser->model->elements[i].id;
        size_t id_size = strlen(id);
        if (id_size > reference_size && id[id_size - reference_size - 1] == '.'
            && strcmp(id + id_size - reference_size, reference) == 0) {
            if (match) {
                if (report_error) dsl_error((dsl_parser *)parser,
                                            "ambiguous element reference: %s", reference);
                return NULL;
            }
            match = &parser->model->elements[i];
        }
    }
    if (!match && report_error)
        dsl_error((dsl_parser *)parser, "unknown element reference: %s", reference);
    return match;
}

static int append_tags(dsl_parser *parser, char *destination, size_t capacity,
                       const dsl_token *tokens, size_t count, size_t start) {
    for (size_t i = start; i < count; i++) {
        if (!tokens[i].quoted || token_is(&tokens[i], ",")) continue;
        size_t used = strlen(destination);
        size_t add = strlen(tokens[i].text);
        if (used + (used ? 1U : 0U) + add >= capacity) {
            dsl_error(parser, "tags exceed bound");
            return -1;
        }
        if (used) destination[used++] = ',';
        memcpy(destination + used, tokens[i].text, add + 1);
    }
    return 0;
}

static int view_has_element(const sc_view *view, const char *id) {
    for (size_t i = 0; i < view->element_count; i++)
        if (strcmp(view->elements[i].id, id) == 0) return 1;
    return 0;
}

static int view_add_element(dsl_parser *parser, sc_view *view, const char *reference) {
    const sc_element *element = resolve_element(parser, reference, 1);
    if (!element) return -1;
    if (view_has_element(view, element->id)) return 0;
    if (view->element_count >= SC_MAX_VIEW_REFS) {
        dsl_error(parser, "view element limit exceeded");
        return -1;
    }
    sc_view_element *grown = realloc(view->elements,
                                     (view->element_count + 1) * sizeof(*view->elements));
    if (!grown) { dsl_error(parser, "allocation failure"); return -1; }
    view->elements = grown;
    memset(&view->elements[view->element_count], 0, sizeof(*view->elements));
    if (copy_bound(parser, view->elements[view->element_count].id,
                   sizeof(view->elements[view->element_count].id), element->id,
                   "view element id") != 0) return -1;
    view->element_count++;
    return 0;
}

static void view_remove_element(sc_view *view, const char *id) {
    for (size_t i = 0; i < view->element_count; i++) {
        if (strcmp(view->elements[i].id, id) != 0) continue;
        memmove(&view->elements[i], &view->elements[i + 1],
                (view->element_count - i - 1) * sizeof(*view->elements));
        view->element_count--;
        return;
    }
}

static int view_has_relationship(const sc_view *view, const char *id) {
    for (size_t i = 0; i < view->relationship_count; i++)
        if (strcmp(view->relationships[i].id, id) == 0) return 1;
    return 0;
}

static int view_add_relationship(dsl_parser *parser, sc_view *view,
                                 const sc_relationship *relationship, int order) {
    if (view_has_relationship(view, relationship->id)) return 0;
    if (view->relationship_count >= SC_MAX_VIEW_REFS) {
        dsl_error(parser, "view relationship limit exceeded");
        return -1;
    }
    sc_view_relationship *grown = realloc(view->relationships,
        (view->relationship_count + 1) * sizeof(*view->relationships));
    if (!grown) { dsl_error(parser, "allocation failure"); return -1; }
    view->relationships = grown;
    memset(&view->relationships[view->relationship_count], 0,
           sizeof(*view->relationships));
    if (copy_bound(parser, view->relationships[view->relationship_count].id,
                   sizeof(view->relationships[view->relationship_count].id),
                   relationship->id, "view relationship id") != 0) return -1;
    view->relationships[view->relationship_count].order = order;
    view->relationship_count++;
    return 0;
}

static int relation_match(const sc_relationship *relationship, const char *source,
                          const char *destination, const char *description,
                          const char *technology) {
    return strcmp(relationship->source_id, source) == 0
           && strcmp(relationship->destination_id, destination) == 0
           && strcmp(relationship->description, description) == 0
           && strcmp(relationship->technology, technology) == 0;
}

static sc_relationship *find_relationship_match(dsl_parser *parser, const char *source,
                                                const char *destination,
                                                const char *description,
                                                const char *technology) {
    for (size_t i = 0; i < parser->model->relationship_count; i++)
        if (relation_match(&parser->model->relationships[i], source, destination,
                           description, technology))
            return &parser->model->relationships[i];
    return NULL;
}

static int add_relationship_statement(dsl_parser *parser, const dsl_token *tokens,
                                      size_t count, int dynamic) {
    if (count < 3 || !token_is(&tokens[1], "->")) {
        dsl_error(parser, "invalid relationship statement");
        return -1;
    }
    const sc_element *source = resolve_element(parser, tokens[0].text, 1);
    const sc_element *destination = resolve_element(parser, tokens[2].text, 1);
    if (!source || !destination) return -1;
    const char *description = count > 3 && tokens[3].quoted ? tokens[3].text : "";
    const char *technology = count > 4 && tokens[4].quoted ? tokens[4].text : "";
    sc_relationship *existing = find_relationship_match(parser, source->id, destination->id,
                                                         description, technology);
    size_t relationship_index = 0;
    if (!existing) {
        sc_relationship relationship = {0};
        parser->relationship_serial++;
        char id[SC_ID_LIMIT + 1];
        (void)snprintf(id, sizeof(id), "dsl-relationship-%06zu",
                       parser->relationship_serial);
        if (copy_bound(parser, relationship.id, sizeof(relationship.id), id, "relationship id")
            || copy_bound(parser, relationship.source_id, sizeof(relationship.source_id),
                          source->id, "relationship source")
            || copy_bound(parser, relationship.destination_id,
                          sizeof(relationship.destination_id), destination->id,
                          "relationship destination")
            || copy_bound(parser, relationship.description,
                          sizeof(relationship.description), description,
                          "relationship description")
            || copy_bound(parser, relationship.technology,
                          sizeof(relationship.technology), technology,
                          "relationship technology")
            || model_add_relationship(parser, &relationship, &relationship_index)) return -1;
        existing = &parser->model->relationships[relationship_index];
    } else {
        relationship_index = (size_t)(existing - parser->model->relationships);
    }
    if (dynamic) {
        int order = (int)parser->active_view.relationship_count + 1;
        existing->order = order;
        if (view_add_element(parser, &parser->active_view, source->id)
            || view_add_element(parser, &parser->active_view, destination->id)
            || view_add_relationship(parser, &parser->active_view, existing, order)) return -1;
    }
    if (has_token(tokens, count, "{"))
        return push_frame(parser, DSL_FRAME_RELATIONSHIP, "", "", relationship_index);
    return 0;
}

static int parse_element_kind(const char *text, sc_element_kind *kind) {
    if (strcmp(text, "person") == 0) *kind = SC_ELEMENT_PERSON;
    else if (strcmp(text, "softwareSystem") == 0) *kind = SC_ELEMENT_SOFTWARE_SYSTEM;
    else if (strcmp(text, "container") == 0) *kind = SC_ELEMENT_CONTAINER;
    else if (strcmp(text, "component") == 0) *kind = SC_ELEMENT_COMPONENT;
    else return -1;
    return 0;
}

static int add_element_statement(dsl_parser *parser, const dsl_token *tokens, size_t count) {
    if (count < 4 || !token_is(&tokens[1], "=") || !tokens[3].quoted) {
        dsl_error(parser, "invalid element declaration");
        return -1;
    }
    sc_element_kind kind;
    if (parse_element_kind(tokens[2].text, &kind) != 0) return 1;
    const char *parent = current_element_id(parser);
    char identifier[SC_ID_LIMIT + 1];
    if (parser->hierarchical_ids && parent[0]
        && kind != SC_ELEMENT_PERSON && kind != SC_ELEMENT_SOFTWARE_SYSTEM) {
        int written = snprintf(identifier, sizeof(identifier), "%s.%s", parent, tokens[0].text);
        if (written < 0 || (size_t)written >= sizeof(identifier)) {
            dsl_error(parser, "hierarchical element id exceeds bound");
            return -1;
        }
    } else if (copy_bound(parser, identifier, sizeof(identifier), tokens[0].text,
                          "element id") != 0) return -1;
    sc_element element = {.kind = kind};
    if (copy_bound(parser, element.id, sizeof(element.id), identifier, "element id")
        || copy_bound(parser, element.name, sizeof(element.name), tokens[3].text, "element name")
        || (count > 4 && tokens[4].quoted
            && copy_bound(parser, element.description, sizeof(element.description),
                          tokens[4].text, "element description"))
        || (count > 5 && tokens[5].quoted
            && copy_bound(parser, element.technology, sizeof(element.technology),
                          tokens[5].text, "element technology"))) return -1;
    if (parent[0] && kind != SC_ELEMENT_PERSON && kind != SC_ELEMENT_SOFTWARE_SYSTEM
        && copy_bound(parser, element.parent_id, sizeof(element.parent_id), parent,
                      "element parent") != 0) return -1;
    if (model_add_element(parser, &element) != 0) return -1;
    if (has_token(tokens, count, "{"))
        return push_frame(parser, DSL_FRAME_ELEMENT, element.id, "", 0);
    return 0;
}

static int append_environment_tag(dsl_parser *parser, sc_element *element,
                                  const char *environment) {
    int written = snprintf(element->tags, sizeof(element->tags),
                           "deployment-environment:%s", environment);
    if (written < 0 || (size_t)written >= sizeof(element->tags)) {
        dsl_error(parser, "deployment environment tag exceeds bound");
        return -1;
    }
    return 0;
}

static int add_deployment_node(dsl_parser *parser, const dsl_token *tokens, size_t count,
                               sc_element_kind kind) {
    if (count < 2 || !tokens[1].quoted) {
        dsl_error(parser, "invalid deployment node declaration");
        return -1;
    }
    const char *environment = current_environment(parser);
    if (!environment[0]) { dsl_error(parser, "deployment node outside environment"); return -1; }
    sc_element element = {.kind = kind};
    parser->deployment_serial++;
    (void)snprintf(element.id, sizeof(element.id), "dsl-deployment-%06zu",
                   parser->deployment_serial);
    const char *parent = current_element_id(parser);
    if (copy_bound(parser, element.name, sizeof(element.name), tokens[1].text,
                   "deployment node name")
        || (count > 2 && tokens[2].quoted
            && copy_bound(parser, element.description, sizeof(element.description),
                          tokens[2].text, "deployment node description"))
        || (count > 3 && tokens[3].quoted
            && copy_bound(parser, element.technology, sizeof(element.technology),
                          tokens[3].text, "deployment node technology"))
        || (parent[0] && copy_bound(parser, element.parent_id, sizeof(element.parent_id),
                                    parent, "deployment node parent"))
        || append_environment_tag(parser, &element, environment)
        || model_add_element(parser, &element)) return -1;
    if (has_token(tokens, count, "{"))
        return push_frame(parser, DSL_FRAME_DEPLOYMENT_NODE, element.id, environment, 0);
    return 0;
}

static int add_instance(dsl_parser *parser, const dsl_token *tokens, size_t count,
                        sc_element_kind kind) {
    if (count < 2 || tokens[1].quoted) {
        dsl_error(parser, "invalid deployment instance declaration");
        return -1;
    }
    const sc_element *reference = resolve_element(parser, tokens[1].text, 1);
    const char *parent = current_element_id(parser);
    const char *environment = current_environment(parser);
    if (!reference || !parent[0] || !environment[0]) {
        if (!parser->error || !parser->error_size || !parser->error[0])
            dsl_error(parser, "instance outside deployment node");
        return -1;
    }
    sc_element element = {.kind = kind};
    parser->instance_serial++;
    (void)snprintf(element.id, sizeof(element.id), "dsl-instance-%06zu",
                   parser->instance_serial);
    if (copy_bound(parser, element.parent_id, sizeof(element.parent_id), parent,
                   "instance parent")
        || copy_bound(parser, element.referenced_id, sizeof(element.referenced_id),
                      reference->id, "instance reference")
        || copy_bound(parser, element.name, sizeof(element.name), reference->name,
                      "instance name")
        || copy_bound(parser, element.description, sizeof(element.description),
                      reference->description, "instance description")
        || copy_bound(parser, element.technology, sizeof(element.technology),
                      reference->technology, "instance technology")
        || append_environment_tag(parser, &element, environment)
        || model_add_element(parser, &element)) return -1;
    return 0;
}

static int parse_view_kind(const char *text, sc_view_kind *kind) {
    if (strcmp(text, "systemContext") == 0) *kind = SC_VIEW_SYSTEM_CONTEXT;
    else if (strcmp(text, "container") == 0) *kind = SC_VIEW_CONTAINER;
    else if (strcmp(text, "component") == 0) *kind = SC_VIEW_COMPONENT;
    else if (strcmp(text, "dynamic") == 0) *kind = SC_VIEW_DYNAMIC;
    else if (strcmp(text, "deployment") == 0) *kind = SC_VIEW_DEPLOYMENT;
    else return -1;
    return 0;
}

static int open_view(dsl_parser *parser, const dsl_token *tokens, size_t count) {
    sc_view_kind kind;
    if (parse_view_kind(tokens[0].text, &kind) != 0) return 1;
    if (parser->active_view_open || count < 3 || !has_token(tokens, count, "{")) {
        dsl_error(parser, "invalid or nested view declaration");
        return -1;
    }
    sc_view view = {.kind = kind};
    size_t key_index = 2;
    if (kind == SC_VIEW_DEPLOYMENT) {
        size_t environment_index = 1;
        if (!tokens[1].quoted) {
            const sc_element *scope = resolve_element(parser, tokens[1].text, 1);
            if (!scope || count < 4
                || copy_bound(parser, view.scope_id, sizeof(view.scope_id), scope->id,
                              "deployment view scope") != 0) return -1;
            environment_index = 2;
            key_index = 3;
        }
        if (count <= key_index || !tokens[environment_index].quoted
            || !tokens[key_index].quoted
            || copy_bound(parser, view.environment, sizeof(view.environment),
                          tokens[environment_index].text,
                          "deployment view environment") != 0) return -1;
    } else {
        const sc_element *scope = resolve_element(parser, tokens[1].text, 1);
        if (!scope || !tokens[2].quoted
            || copy_bound(parser, view.scope_id, sizeof(view.scope_id), scope->id,
                          "view scope") != 0) return -1;
    }
    if (copy_bound(parser, view.key, sizeof(view.key), tokens[key_index].text, "view key")
        || copy_bound(parser, view.title, sizeof(view.title), tokens[key_index].text, "view title"))
        return -1;
    if (count > key_index + 1 && tokens[key_index + 1].quoted
        && copy_bound(parser, view.description, sizeof(view.description),
                      tokens[key_index + 1].text, "view description") != 0) return -1;
    parser->active_view = view;
    parser->active_view_open = 1;
    parser->active_view_include_all = 0;
    return push_frame(parser, DSL_FRAME_VIEW, view.key, view.environment, 0);
}

static int include_all_for_view(dsl_parser *parser, sc_view *view) {
    if (view->kind == SC_VIEW_SYSTEM_CONTEXT) {
        for (size_t i = 0; i < parser->model->element_count; i++) {
            sc_element_kind kind = parser->model->elements[i].kind;
            if ((kind == SC_ELEMENT_PERSON || kind == SC_ELEMENT_SOFTWARE_SYSTEM)
                && view_add_element(parser, view, parser->model->elements[i].id) != 0) return -1;
        }
    } else if (view->kind == SC_VIEW_CONTAINER || view->kind == SC_VIEW_COMPONENT) {
        for (size_t i = 0; i < parser->model->element_count; i++) {
            const sc_element *element = &parser->model->elements[i];
            if (strcmp(element->parent_id, view->scope_id) == 0
                && view_add_element(parser, view, element->id) != 0) return -1;
        }
    } else if (view->kind == SC_VIEW_DEPLOYMENT) {
        char tag[SC_NAME_LIMIT + 32];
        int written = snprintf(tag, sizeof(tag), "deployment-environment:%s", view->environment);
        if (written < 0 || (size_t)written >= sizeof(tag)) {
            dsl_error(parser, "deployment view environment exceeds bound");
            return -1;
        }
        for (size_t i = 0; i < parser->model->element_count; i++) {
            const sc_element *element = &parser->model->elements[i];
            if (strstr(element->tags, tag)
                && view_add_element(parser, view, element->id) != 0) return -1;
        }
    } else {
        for (size_t i = 0; i < parser->model->element_count; i++)
            if (view_add_element(parser, view, parser->model->elements[i].id) != 0) return -1;
    }
    return 0;
}

static int finalize_view(dsl_parser *parser) {
    sc_view *view = &parser->active_view;
    if (!parser->active_view_open) return 0;
    if (parser->active_view_include_all && include_all_for_view(parser, view) != 0) return -1;
    if (view->kind != SC_VIEW_DYNAMIC) {
        for (size_t i = 0; i < parser->model->relationship_count; i++) {
            sc_relationship *relationship = &parser->model->relationships[i];
            if (view_has_element(view, relationship->source_id)
                && view_has_element(view, relationship->destination_id)
                && view_add_relationship(parser, view, relationship, relationship->order) != 0)
                return -1;
        }
    }
    if (view->element_count == 0) {
        dsl_error(parser, "view %s contains no elements", view->key);
        return -1;
    }
    if (model_add_view(parser, view) != 0) return -1;
    parser->active_view_open = 0;
    parser->active_view_include_all = 0;
    return 0;
}

static int close_frame(dsl_parser *parser) {
    if (parser->depth == 0) { dsl_error(parser, "unmatched closing brace"); return -1; }
    dsl_frame frame = parser->frames[--parser->depth];
    if (frame.kind == DSL_FRAME_VIEW) return finalize_view(parser);
    return 0;
}

static int handle_tags(dsl_parser *parser, const dsl_token *tokens, size_t count) {
    for (size_t i = parser->depth; i > 0; i--) {
        dsl_frame *frame = &parser->frames[i - 1];
        if (frame->kind == DSL_FRAME_ELEMENT || frame->kind == DSL_FRAME_DEPLOYMENT_NODE) {
            sc_element *element = (sc_element *)sc_find_element(parser->model, frame->id);
            if (!element) { dsl_error(parser, "internal element frame error"); return -1; }
            return append_tags(parser, element->tags, sizeof(element->tags), tokens, count, 1);
        }
        if (frame->kind == DSL_FRAME_RELATIONSHIP) {
            if (frame->relationship_index >= parser->model->relationship_count) {
                dsl_error(parser, "internal relationship frame error"); return -1;
            }
            sc_relationship *relationship =
                &parser->model->relationships[frame->relationship_index];
            return append_tags(parser, relationship->tags, sizeof(relationship->tags),
                               tokens, count, 1);
        }
    }
    return 0;
}

static int handle_ignore_line(dsl_parser *parser, const dsl_token *tokens, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (token_is(&tokens[i], "{")) {
            if (push_frame(parser, DSL_FRAME_IGNORE, "", "", 0) != 0) return -1;
        } else if (token_is(&tokens[i], "}")) {
            if (close_frame(parser) != 0) return -1;
        }
    }
    return 0;
}

static int ignored_block_keyword(const char *text) {
    return strcmp(text, "properties") == 0 || strcmp(text, "perspectives") == 0
           || strcmp(text, "styles") == 0 || strcmp(text, "configuration") == 0
           || strcmp(text, "branding") == 0 || strcmp(text, "terminology") == 0
           || strcmp(text, "element") == 0 || strcmp(text, "relationship") == 0;
}

static int handle_view_statement(dsl_parser *parser, const dsl_token *tokens, size_t count) {
    if (token_is(&tokens[0], "title") || token_is(&tokens[0], "description")) {
        if (count < 2 || !tokens[1].quoted) {
            dsl_error(parser, "view text must be quoted"); return -1;
        }
        return token_is(&tokens[0], "title")
            ? copy_bound(parser, parser->active_view.title,
                         sizeof(parser->active_view.title), tokens[1].text, "view title")
            : copy_bound(parser, parser->active_view.description,
                         sizeof(parser->active_view.description), tokens[1].text,
                         "view description");
    }
    if (token_is(&tokens[0], "include")) {
        if (count < 2) { dsl_error(parser, "empty include statement"); return -1; }
        for (size_t i = 1; i < count; i++) {
            if (token_is(&tokens[i], ",")) continue;
            if (token_is(&tokens[i], "*")) parser->active_view_include_all = 1;
            else if (view_add_element(parser, &parser->active_view, tokens[i].text) != 0)
                return -1;
        }
        return 0;
    }
    if (token_is(&tokens[0], "exclude")) {
        for (size_t i = 1; i < count; i++) {
            const sc_element *element = resolve_element(parser, tokens[i].text, 1);
            if (!element) return -1;
            view_remove_element(&parser->active_view, element->id);
        }
        return 0;
    }
    if (token_is(&tokens[0], "autolayout") || token_is(&tokens[0], "autoLayout")
        || token_is(&tokens[0], "animation") || token_is(&tokens[0], "default")) return 0;
    if (count > 1 && token_is(&tokens[1], "->"))
        return add_relationship_statement(parser, tokens, count,
                                          parser->active_view.kind == SC_VIEW_DYNAMIC);
    dsl_error(parser, "unsupported statement inside view: %s", tokens[0].text);
    return -1;
}

static int handle_statement(dsl_parser *parser, const dsl_token *tokens, size_t count) {
    if (count == 0) return 0;
    if (parser->depth && parser->frames[parser->depth - 1].kind == DSL_FRAME_IGNORE)
        return handle_ignore_line(parser, tokens, count);
    if (count == 1 && token_is(&tokens[0], "}")) return close_frame(parser);
    if (token_is(&tokens[0], "}")) {
        if (close_frame(parser) != 0) return -1;
        if (count == 1) return 0;
        dsl_error(parser, "content after closing brace is unsupported");
        return -1;
    }
    if (tokens[0].text[0] == '!') {
        if (token_is(&tokens[0], "!identifiers") && count == 2
            && (token_is(&tokens[1], "hierarchical") || token_is(&tokens[1], "flat"))) {
            parser->hierarchical_ids = token_is(&tokens[1], "hierarchical");
            return 0;
        }
        dsl_error(parser, "directive is disabled: %s", tokens[0].text);
        return -1;
    }
    if (token_is(&tokens[0], "workspace")) {
        if (count < 3 || !tokens[1].quoted || !tokens[2].quoted
            || copy_bound(parser, parser->model->name, sizeof(parser->model->name),
                          tokens[1].text, "workspace name")
            || copy_bound(parser, parser->model->description,
                          sizeof(parser->model->description), tokens[2].text,
                          "workspace description")
            || !has_token(tokens, count, "{")) {
            if (!parser->error || !parser->error_size || !parser->error[0])
                dsl_error(parser, "invalid workspace declaration");
            return -1;
        }
        return push_frame(parser, DSL_FRAME_WORKSPACE, "", "", 0);
    }
    if (token_is(&tokens[0], "model") && has_token(tokens, count, "{"))
        return push_frame(parser, DSL_FRAME_MODEL, "", "", 0);
    if (token_is(&tokens[0], "views") && has_token(tokens, count, "{"))
        return push_frame(parser, DSL_FRAME_VIEWS, "", "", 0);
    if (ignored_block_keyword(tokens[0].text) && has_token(tokens, count, "{"))
        return push_frame(parser, DSL_FRAME_IGNORE, "", "", 0);
    if (token_is(&tokens[0], "theme") || token_is(&tokens[0], "themes")) return 0;
    if (token_is(&tokens[0], "tags")) return handle_tags(parser, tokens, count);
    if (token_is(&tokens[0], "group") && has_token(tokens, count, "{"))
        return push_frame(parser, DSL_FRAME_GROUP, current_element_id(parser), "", 0);
    if (token_is(&tokens[0], "deploymentEnvironment")) {
        if (count < 2 || !tokens[1].quoted || !has_token(tokens, count, "{")) {
            dsl_error(parser, "invalid deployment environment declaration"); return -1;
        }
        return push_frame(parser, DSL_FRAME_DEPLOYMENT_ENVIRONMENT, "", tokens[1].text, 0);
    }
    if (token_is(&tokens[0], "deploymentNode"))
        return add_deployment_node(parser, tokens, count, SC_ELEMENT_DEPLOYMENT_NODE);
    if (token_is(&tokens[0], "infrastructureNode"))
        return add_deployment_node(parser, tokens, count, SC_ELEMENT_INFRASTRUCTURE_NODE);
    if (token_is(&tokens[0], "containerInstance"))
        return add_instance(parser, tokens, count, SC_ELEMENT_CONTAINER_INSTANCE);
    if (token_is(&tokens[0], "softwareSystemInstance"))
        return add_instance(parser, tokens, count, SC_ELEMENT_SOFTWARE_SYSTEM_INSTANCE);
    if (nearest_frame(parser, DSL_FRAME_VIEW)) return handle_view_statement(parser, tokens, count);
    if (nearest_frame(parser, DSL_FRAME_VIEWS)) {
        int opened = open_view(parser, tokens, count);
        if (opened <= 0) return opened;
        dsl_error(parser, "unsupported statement inside views: %s", tokens[0].text);
        return -1;
    }
    if (count > 2 && token_is(&tokens[1], "=")) {
        int result = add_element_statement(parser, tokens, count);
        if (result <= 0) return result;
    }
    if (count > 1 && token_is(&tokens[1], "->"))
        return add_relationship_statement(parser, tokens, count, 0);
    if (token_is(&tokens[0], "url")) return 0;
    dsl_error(parser, "unsupported DSL statement: %s", tokens[0].text);
    return -1;
}

static int validate_model(dsl_parser *parser) {
    if (parser->depth != 0 || parser->active_view_open) {
        dsl_error(parser, "unclosed DSL block");
        return -1;
    }
    if (!parser->model->name[0] || parser->model->element_count == 0
        || parser->model->view_count == 0) {
        dsl_error(parser, "workspace must contain a name, elements and views");
        return -1;
    }
    for (size_t i = 0; i < parser->model->element_count; i++) {
        sc_element *element = &parser->model->elements[i];
        if (element->parent_id[0] && !sc_find_element(parser->model, element->parent_id)) {
            dsl_error(parser, "element %s has missing parent", element->id); return -1;
        }
        if (element->referenced_id[0]
            && !sc_find_element(parser->model, element->referenced_id)) {
            dsl_error(parser, "instance %s has missing reference", element->id); return -1;
        }
    }
    for (size_t i = 0; i < parser->model->relationship_count; i++) {
        sc_relationship *relationship = &parser->model->relationships[i];
        if (!sc_find_element(parser->model, relationship->source_id)
            || !sc_find_element(parser->model, relationship->destination_id)) {
            dsl_error(parser, "relationship %s has missing endpoint", relationship->id);
            return -1;
        }
    }
    return 0;
}

int sc_model_from_structurizr_dsl(const char *data, size_t size, sc_model *model,
                                  char *error, size_t error_size) {
    if (error && error_size) error[0] = '\0';
    if (!data || size == 0 || size > SC_INPUT_LIMIT
        || !utf8_valid((const unsigned char *)data, size)) {
        if (error && error_size) (void)snprintf(error, error_size,
                                                "DSL input is empty, oversized or invalid UTF-8");
        return -1;
    }
    dsl_parser parser = {.model = model, .error = error, .error_size = error_size};
    size_t offset = 0;
    while (offset < size) {
        size_t end = offset;
        while (end < size && data[end] != '\n') end++;
        size_t length = end - offset;
        parser.line++;
        if (length > DSL_LINE_LIMIT) {
            dsl_error(&parser, "line exceeds 16 KiB bound");
            goto fail;
        }
        dsl_token tokens[DSL_TOKEN_LIMIT] = {0};
        size_t count = 0;
        if (lex_line(&parser, data + offset, length, tokens, &count) != 0) goto fail;
        int result = handle_statement(&parser, tokens, count);
        tokens_free(tokens, count);
        if (result != 0) {
            if (!error || !error_size || !error[0])
                dsl_error(&parser, "parser rejected statement without a diagnostic");
            goto fail;
        }
        offset = end < size ? end + 1 : end;
    }
    if (validate_model(&parser) != 0) goto fail;
    return 0;
fail:
    free(parser.active_view.elements);
    free(parser.active_view.relationships);
    return -1;
}
