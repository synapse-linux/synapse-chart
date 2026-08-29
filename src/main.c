// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "chart_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <synapse/core.h>

typedef enum { OUTPUT_TEXT, OUTPUT_JSON } output_format;

static void usage(FILE *output) {
    fputs("Usage:\n"
          "  synapse-chart inspect INPUT [--format text|json]\n"
          "  synapse-chart build INPUT --output FILE.synchart [--format text|json]\n"
          "  synapse-chart view INPUT [--view KEY] [--format text|json]\n"
          "  synapse-chart tui INPUT [--view KEY]\n"
          "  synapse-chart export INPUT --artifact svg|interactive-html --output FILE\n"
          "                       [--view KEY] [--format text|json]\n"
          "\n"
          "INPUT is a bounded Structurizr workspace.json, safe-profile .dsl,\n"
          "normalized synapse.chart.model/v1 document, .synchart bundle, or\n"
          "synapse.knowledge.graph/v1 document. Build accepts C4 inputs only.\n"
          "Outputs are published atomically without overwrite. DSL includes,\n"
          "scripts, plugins and external resolution are disabled.\n",
          output);
}

static int parse_format(const char *text, output_format *format) {
    if (strcmp(text, "text") == 0) *format = OUTPUT_TEXT;
    else if (strcmp(text, "json") == 0) *format = OUTPUT_JSON;
    else return -1;
    return 0;
}

static int load_model(const char *input, sc_model *model) {
    char error[512] = {0};
    if (sc_model_load(input, model, error, sizeof(error)) != 0) {
        fprintf(stderr, "synapse-chart: %s\n", error[0] ? error : strerror(errno));
        return -1;
    }
    return 0;
}

static int try_knowledge(const char *input, sc_knowledge_graph *graph,
                         char *error, size_t error_size) {
    sc_knowledge_graph_init(graph);
    return sc_knowledge_graph_try_load(input, graph, error, error_size);
}

static int knowledge_scene(const sc_knowledge_graph *graph, sc_scene *scene, int force,
                           char *error, size_t error_size) {
    sc_scene_init(scene);
    if (sc_scene_build_knowledge(graph, scene, error, error_size) != 0) return -1;
    if (force && sc_scene_layout_force(scene, 280, 140, error, error_size) != 0) {
        sc_scene_free(scene);
        return -1;
    }
    return 0;
}

static void output_knowledge_inspect(const sc_knowledge_graph *graph,
                                     output_format format) {
    if (format == OUTPUT_JSON) {
        printf("{\"schema\":\"synapse.chart.inspect/v1\",\"kind\":\"knowledge-graph\",\"name\":\"Knowledge Graph\",\"sourceSha256\":\"%s\",\"summary\":{\"nodes\":%zu,\"edges\":%zu,\"unresolved\":%zu},\"views\":[{\"key\":\"global\",\"title\":\"Knowledge Graph\",\"kind\":\"knowledge-graph\",\"elements\":%zu,\"relationships\":%zu}]}\n",
               graph->vault_sha256, graph->node_count, graph->edge_count,
               graph->unresolved_count, graph->node_count, graph->edge_count);
    } else {
        printf("Knowledge Graph\nKnowledge model: %zu notes, %zu edges, %zu unresolved\n",
               graph->node_count, graph->edge_count, graph->unresolved_count);
    }
}

static void output_inspect(const sc_model *model, output_format format) {
    size_t kinds[5] = {0};
    for (size_t i = 0; i < model->view_count; i++) kinds[model->views[i].kind]++;
    if (format == OUTPUT_JSON) {
        fputs("{\"schema\":\"synapse.chart.inspect/v1\",\"kind\":\"c4\",\"name\":", stdout);
        synapse_json_string(stdout, model->name);
        printf(",\"sourceSha256\":\"%s\",\"summary\":{\"elements\":%zu,\"relationships\":%zu,\"views\":%zu},\"viewsByKind\":{\"system-context\":%zu,\"container\":%zu,\"component\":%zu,\"dynamic\":%zu,\"deployment\":%zu},\"views\":[",
               model->source_sha256, model->element_count, model->relationship_count,
               model->view_count, kinds[SC_VIEW_SYSTEM_CONTEXT], kinds[SC_VIEW_CONTAINER],
               kinds[SC_VIEW_COMPONENT], kinds[SC_VIEW_DYNAMIC], kinds[SC_VIEW_DEPLOYMENT]);
        for (size_t i = 0; i < model->view_count; i++) {
            if (i) fputc(',', stdout);
            fputs("{\"key\":", stdout); synapse_json_string(stdout, model->views[i].key);
            fputs(",\"title\":", stdout); synapse_json_string(stdout, model->views[i].title);
            fputs(",\"kind\":", stdout); synapse_json_string(stdout, sc_view_kind_name(model->views[i].kind));
            printf(",\"elements\":%zu,\"relationships\":%zu}",
                   model->views[i].element_count, model->views[i].relationship_count);
        }
        fputs("]}\n", stdout);
    } else {
        printf("%s\nC4 model: %zu elements, %zu relationships, %zu views\n",
               model->name, model->element_count, model->relationship_count, model->view_count);
        for (size_t i = 0; i < model->view_count; i++)
            printf("  %-18s %s (%s)\n", sc_view_kind_name(model->views[i].kind),
                   model->views[i].key, model->views[i].title);
    }
}

static int hash_published(const char *path, char hash[65], size_t *size_out) {
    struct stat status;
    if (stat(path, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size < 0
        || (uint64_t)status.st_size > SC_OUTPUT_LIMIT) return -1;
    size_t size = 0;
    char *data = synapse_read_file(path, SC_OUTPUT_LIMIT, &size);
    if (!data || size != (size_t)status.st_size || sc_sha256_hex(data, size, hash) != 0) {
        free(data);
        return -1;
    }
    free(data);
    if (size_out) *size_out = size;
    return 0;
}

static int command_inspect(int argc, char **argv) {
    if (argc < 3) return 2;
    const char *input = argv[2];
    output_format format = OUTPUT_TEXT;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) {
            if (parse_format(argv[++i], &format) != 0) return 2;
        } else return 2;
    }
    sc_knowledge_graph knowledge;
    char knowledge_error[512] = {0};
    int knowledge_result = try_knowledge(input, &knowledge, knowledge_error,
                                         sizeof(knowledge_error));
    if (knowledge_result == 0) {
        output_knowledge_inspect(&knowledge, format);
        sc_knowledge_graph_free(&knowledge);
        return 0;
    }
    if (knowledge_result < 0) {
        fprintf(stderr, "synapse-chart: %s\n",
                knowledge_error[0] ? knowledge_error : "invalid knowledge graph");
        sc_knowledge_graph_free(&knowledge);
        return 1;
    }
    sc_model model;
    sc_model_init(&model);
    if (load_model(input, &model) != 0) { sc_model_free(&model); return 1; }
    output_inspect(&model, format);
    sc_model_free(&model);
    return 0;
}

static int command_build(int argc, char **argv) {
    if (argc < 5) return 2;
    const char *input = argv[2];
    const char *output = NULL;
    output_format format = OUTPUT_TEXT;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) output = argv[++i];
        else if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) {
            if (parse_format(argv[++i], &format) != 0) return 2;
        } else return 2;
    }
    if (!output || !*output) return 2;
    sc_knowledge_graph knowledge;
    char knowledge_error[512] = {0};
    int knowledge_result = try_knowledge(input, &knowledge, knowledge_error,
                                         sizeof(knowledge_error));
    if (knowledge_result == 0) {
        fprintf(stderr, "synapse-chart: knowledge graph bundles are not implemented\n");
        sc_knowledge_graph_free(&knowledge);
        return 1;
    }
    if (knowledge_result < 0) {
        fprintf(stderr, "synapse-chart: %s\n",
                knowledge_error[0] ? knowledge_error : "invalid knowledge graph");
        sc_knowledge_graph_free(&knowledge);
        return 1;
    }
    sc_model model;
    sc_model_init(&model);
    if (load_model(input, &model) != 0) { sc_model_free(&model); return 1; }
    size_t model_size = 0;
    char *model_json = sc_model_to_json(&model, &model_size);
    char error[512] = {0};
    if (!model_json || sc_bundle_write(output, &model, model_json, model_size,
                                       error, sizeof(error)) != 0) {
        fprintf(stderr, "synapse-chart: %s\n", error[0] ? error : "cannot build bundle");
        free(model_json); sc_model_free(&model); return 1;
    }
    free(model_json);
    char hash[65]; size_t size = 0;
    if (hash_published(output, hash, &size) != 0) {
        fprintf(stderr, "synapse-chart: cannot verify published bundle\n");
        sc_model_free(&model); return 1;
    }
    if (format == OUTPUT_JSON)
        printf("{\"schema\":\"synapse.chart.build/v1\",\"kind\":\"c4\",\"artifact\":\"synchart\",\"bytes\":%zu,\"sha256\":\"%s\",\"views\":%zu}\n",
               size, hash, model.view_count);
    else printf("synchart: %zu bytes, sha256 %s, %zu views\n", size, hash, model.view_count);
    sc_model_free(&model);
    return 0;
}

static int wait_bounded(pid_t child, unsigned timeout_ms) {
    unsigned elapsed = 0;
    int status = 0;
    while (elapsed < timeout_ms) {
        pid_t result = waitpid(child, &status, WNOHANG);
        if (result == child) return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        if (result < 0 && errno != EINTR) return -1;
        struct timespec delay = {.tv_sec = 0, .tv_nsec = 50 * 1000 * 1000};
        while (nanosleep(&delay, &delay) != 0 && errno == EINTR) {}
        elapsed += 50;
    }
    (void)kill(child, SIGTERM);
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    errno = ETIMEDOUT;
    return -1;
}

static int open_interactive(const char *data, size_t size, const char hash[65],
                            char *error, size_t error_size) {
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (!runtime || runtime[0] != '/' || strlen(runtime) > SYNAPSE_PATH_MAX - 96) {
        (void)snprintf(error, error_size, "XDG_RUNTIME_DIR is unavailable");
        return -1;
    }
    struct stat runtime_status;
    if (lstat(runtime, &runtime_status) != 0 || !S_ISDIR(runtime_status.st_mode)
        || runtime_status.st_uid != getuid()) {
        (void)snprintf(error, error_size, "runtime directory is not owned by this user");
        return -1;
    }
    char directory[SYNAPSE_PATH_MAX];
    (void)snprintf(directory, sizeof(directory), "%s/synapse-chart", runtime);
    if (mkdir(directory, 0700) != 0 && errno != EEXIST) {
        (void)snprintf(error, error_size, "cannot create private viewer directory");
        return -1;
    }
    struct stat directory_status;
    if (lstat(directory, &directory_status) != 0 || !S_ISDIR(directory_status.st_mode)
        || directory_status.st_uid != getuid() || (directory_status.st_mode & 0077) != 0) {
        (void)snprintf(error, error_size, "viewer directory is not private");
        return -1;
    }
    char path[SYNAPSE_PATH_MAX];
    size_t directory_length = strlen(directory);
    if (directory_length + 1U + 64U + 5U >= sizeof(path)) {
        (void)snprintf(error, error_size, "viewer artifact path is too long");
        return -1;
    }
    memcpy(path, directory, directory_length);
    path[directory_length] = '/';
    memcpy(path + directory_length + 1U, hash, 64U);
    memcpy(path + directory_length + 65U, ".html", 6U);
    struct stat existing;
    if (lstat(path, &existing) == 0) {
        if (!S_ISREG(existing.st_mode) || existing.st_uid != getuid()
            || (uint64_t)existing.st_size > SC_OUTPUT_LIMIT) {
            (void)snprintf(error, error_size, "existing viewer artifact is unsafe");
            return -1;
        }
        size_t existing_size = 0;
        char *existing_data = synapse_read_file(path, SC_OUTPUT_LIMIT, &existing_size);
        char existing_hash[65];
        int valid = existing_data && existing_size == (size_t)existing.st_size
                    && sc_sha256_hex(existing_data, existing_size, existing_hash) == 0
                    && strcmp(existing_hash, hash) == 0;
        free(existing_data);
        if (!valid) {
            (void)snprintf(error, error_size, "viewer artifact hash mismatch");
            return -1;
        }
    } else if (errno == ENOENT) {
        if (sc_publish_file(path, data, size, 0600, error, error_size) != 0) return -1;
    } else {
        (void)snprintf(error, error_size, "cannot inspect viewer artifact");
        return -1;
    }
    pid_t child = fork();
    if (child < 0) return -1;
    if (child == 0) {
        int null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
        if (null_fd >= 0) {
            (void)dup2(null_fd, STDIN_FILENO);
            (void)dup2(null_fd, STDOUT_FILENO);
            (void)dup2(null_fd, STDERR_FILENO);
            if (null_fd > STDERR_FILENO) close(null_fd);
        }
        char *arguments[] = {"xdg-open", path, NULL};
        execvp(arguments[0], arguments);
        _exit(127);
    }
    int result = wait_bounded(child, 5000);
    if (result != 0) {
        (void)snprintf(error, error_size, result < 0 && errno == ETIMEDOUT
                       ? "interactive viewer launch timed out"
                       : "interactive viewer is unavailable");
        return -1;
    }
    return 0;
}

static int command_view(int argc, char **argv) {
    if (argc < 3) return 2;
    const char *input = argv[2], *view_key = NULL;
    output_format format = OUTPUT_TEXT;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--view") == 0 && i + 1 < argc) view_key = argv[++i];
        else if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) {
            if (parse_format(argv[++i], &format) != 0) return 2;
        } else return 2;
    }
    sc_knowledge_graph knowledge;
    char knowledge_error[512] = {0};
    int knowledge_result = try_knowledge(input, &knowledge, knowledge_error,
                                         sizeof(knowledge_error));
    if (knowledge_result == 0) {
        if (view_key) {
            fprintf(stderr, "synapse-chart: knowledge graph has only the global view\n");
            sc_knowledge_graph_free(&knowledge);
            return 1;
        }
        sc_scene scene;
        char error[512] = {0};
        size_t size = 0;
        char *html = NULL;
        if (knowledge_scene(&knowledge, &scene, 1, error, sizeof(error)) == 0)
            html = sc_render_scene_interactive_html(&scene, &size, error, sizeof(error));
        else sc_scene_init(&scene);
        char hash[65];
        if (!html || sc_sha256_hex(html, size, hash) != 0
            || open_interactive(html, size, hash, error, sizeof(error)) != 0) {
            fprintf(stderr, "synapse-chart: %s\n",
                    error[0] ? error : "cannot open knowledge graph viewer");
            free(html); sc_scene_free(&scene); sc_knowledge_graph_free(&knowledge);
            return 1;
        }
        free(html); sc_scene_free(&scene);
        if (format == OUTPUT_JSON)
            printf("{\"schema\":\"synapse.chart.view/v1\",\"kind\":\"knowledge-graph\",\"view\":\"global\",\"bytes\":%zu,\"sha256\":\"%s\",\"opened\":true}\n",
                   size, hash);
        else puts("interactive knowledge graph opened: global");
        sc_knowledge_graph_free(&knowledge);
        return 0;
    }
    if (knowledge_result < 0) {
        fprintf(stderr, "synapse-chart: %s\n",
                knowledge_error[0] ? knowledge_error : "invalid knowledge graph");
        sc_knowledge_graph_free(&knowledge);
        return 1;
    }
    sc_model model;
    sc_model_init(&model);
    if (load_model(input, &model) != 0) { sc_model_free(&model); return 1; }
    const sc_view *view = view_key ? sc_find_view(&model, view_key) : &model.views[0];
    if (!view) { fprintf(stderr, "synapse-chart: requested view does not exist\n"); sc_model_free(&model); return 1; }
    char error[512] = {0}; size_t size = 0;
    char *html = sc_render_interactive_html(&model, view->key, &size, error, sizeof(error));
    char hash[65];
    if (!html || sc_sha256_hex(html, size, hash) != 0
        || open_interactive(html, size, hash, error, sizeof(error)) != 0) {
        fprintf(stderr, "synapse-chart: %s\n", error[0] ? error : "cannot open interactive viewer");
        free(html); sc_model_free(&model); return 1;
    }
    free(html);
    if (format == OUTPUT_JSON) {
        fputs("{\"schema\":\"synapse.chart.view/v1\",\"kind\":\"c4\",\"view\":", stdout);
        synapse_json_string(stdout, view->key);
        printf(",\"bytes\":%zu,\"sha256\":\"%s\",\"opened\":true}\n", size, hash);
    } else printf("interactive C4 view opened: %s\n", view->key);
    sc_model_free(&model);
    return 0;
}

static int command_tui(int argc, char **argv) {
    if (argc < 3) return 2;
    const char *input = argv[2], *view_key = NULL;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--view") == 0 && i + 1 < argc) view_key = argv[++i];
        else return 2;
    }
    sc_knowledge_graph knowledge;
    char knowledge_error[512] = {0};
    int knowledge_result = try_knowledge(input, &knowledge, knowledge_error,
                                         sizeof(knowledge_error));
    if (knowledge_result == 0) {
        if (view_key) {
            fprintf(stderr, "synapse-chart: knowledge graph has only the global view\n");
            sc_knowledge_graph_free(&knowledge);
            return 1;
        }
        sc_scene scene;
        char error[512] = {0};
        int result = knowledge_scene(&knowledge, &scene, 0, error, sizeof(error));
        if (result == 0) result = sc_run_scene_tui(&scene, error, sizeof(error));
        if (result != 0)
            fprintf(stderr, "synapse-chart: %s\n",
                    error[0] ? error : "knowledge graph TUI failed");
        sc_scene_free(&scene);
        sc_knowledge_graph_free(&knowledge);
        return result == 0 ? 0 : 1;
    }
    if (knowledge_result < 0) {
        fprintf(stderr, "synapse-chart: %s\n",
                knowledge_error[0] ? knowledge_error : "invalid knowledge graph");
        sc_knowledge_graph_free(&knowledge);
        return 1;
    }
    sc_model model;
    sc_model_init(&model);
    if (load_model(input, &model) != 0) { sc_model_free(&model); return 1; }
    const sc_view *view = view_key ? sc_find_view(&model, view_key) : &model.views[0];
    if (!view) {
        fprintf(stderr, "synapse-chart: requested view does not exist\n");
        sc_model_free(&model);
        return 1;
    }
    char error[512] = {0};
    int result = sc_run_tui(&model, view, error, sizeof(error));
    if (result != 0)
        fprintf(stderr, "synapse-chart: %s\n",
                error[0] ? error : "native TUI failed");
    sc_model_free(&model);
    return result == 0 ? 0 : 1;
}

static int command_export(int argc, char **argv) {
    if (argc < 7) return 2;
    const char *input = argv[2];
    const char *output = NULL;
    const char *artifact = NULL;
    const char *view_key = NULL;
    output_format format = OUTPUT_TEXT;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) output = argv[++i];
        else if (strcmp(argv[i], "--artifact") == 0 && i + 1 < argc) artifact = argv[++i];
        else if (strcmp(argv[i], "--view") == 0 && i + 1 < argc) view_key = argv[++i];
        else if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) {
            if (parse_format(argv[++i], &format) != 0) return 2;
        } else return 2;
    }
    if (!output || !artifact) return 2;
    sc_knowledge_graph knowledge;
    char knowledge_error[512] = {0};
    int knowledge_result = try_knowledge(input, &knowledge, knowledge_error,
                                         sizeof(knowledge_error));
    if (knowledge_result == 0) {
        if (view_key) {
            fprintf(stderr, "synapse-chart: knowledge graph has only the global view\n");
            sc_knowledge_graph_free(&knowledge);
            return 1;
        }
        sc_scene scene;
        char error[512] = {0};
        size_t artifact_size = 0;
        char *artifact_data = NULL;
        if (knowledge_scene(&knowledge, &scene, 1, error, sizeof(error)) == 0) {
            if (strcmp(artifact, "svg") == 0)
                artifact_data = sc_render_scene_svg(&scene, &artifact_size,
                                                    error, sizeof(error));
            else if (strcmp(artifact, "interactive-html") == 0)
                artifact_data = sc_render_scene_interactive_html(&scene, &artifact_size,
                                                                 error, sizeof(error));
            else {
                fprintf(stderr, "synapse-chart: unsupported artifact type\n");
                sc_scene_free(&scene); sc_knowledge_graph_free(&knowledge);
                return 2;
            }
        } else sc_scene_init(&scene);
        if (!artifact_data || sc_publish_file(output, artifact_data, artifact_size, 0644,
                                              error, sizeof(error)) != 0) {
            fprintf(stderr, "synapse-chart: %s\n",
                    error[0] ? error : "knowledge graph render failed");
            free(artifact_data); sc_scene_free(&scene);
            sc_knowledge_graph_free(&knowledge);
            return 1;
        }
        char hash[65];
        if (sc_sha256_hex(artifact_data, artifact_size, hash) != 0) {
            free(artifact_data); sc_scene_free(&scene);
            sc_knowledge_graph_free(&knowledge);
            return 1;
        }
        free(artifact_data); sc_scene_free(&scene);
        if (format == OUTPUT_JSON) {
            fputs("{\"schema\":\"synapse.chart.export/v1\",\"kind\":\"knowledge-graph\",\"artifact\":", stdout);
            synapse_json_string(stdout, artifact);
            printf(",\"view\":\"global\",\"bytes\":%zu,\"sha256\":\"%s\"}\n",
                   artifact_size, hash);
        } else printf("%s: %zu bytes, sha256 %s, view global\n",
                      artifact, artifact_size, hash);
        sc_knowledge_graph_free(&knowledge);
        return 0;
    }
    if (knowledge_result < 0) {
        fprintf(stderr, "synapse-chart: %s\n",
                knowledge_error[0] ? knowledge_error : "invalid knowledge graph");
        sc_knowledge_graph_free(&knowledge);
        return 1;
    }
    sc_model model;
    sc_model_init(&model);
    if (load_model(input, &model) != 0) { sc_model_free(&model); return 1; }
    const sc_view *view = view_key ? sc_find_view(&model, view_key) : &model.views[0];
    if (!view) {
        fprintf(stderr, "synapse-chart: requested view does not exist\n");
        sc_model_free(&model); return 1;
    }
    char error[512] = {0};
    size_t artifact_size = 0;
    char *artifact_data = NULL;
    if (strcmp(artifact, "svg") == 0)
        artifact_data = sc_render_svg(&model, view, &artifact_size, error, sizeof(error));
    else if (strcmp(artifact, "interactive-html") == 0)
        artifact_data = sc_render_interactive_html(&model, view->key, &artifact_size,
                                                   error, sizeof(error));
    else {
        fprintf(stderr, "synapse-chart: unsupported artifact type\n");
        sc_model_free(&model); return 2;
    }
    if (!artifact_data || sc_publish_file(output, artifact_data, artifact_size, 0644,
                                          error, sizeof(error)) != 0) {
        fprintf(stderr, "synapse-chart: %s\n", error[0] ? error : "render failed");
        free(artifact_data); sc_model_free(&model); return 1;
    }
    char hash[65];
    if (sc_sha256_hex(artifact_data, artifact_size, hash) != 0) {
        free(artifact_data); sc_model_free(&model); return 1;
    }
    free(artifact_data);
    if (format == OUTPUT_JSON) {
        fputs("{\"schema\":\"synapse.chart.export/v1\",\"kind\":\"c4\",\"artifact\":", stdout);
        synapse_json_string(stdout, artifact);
        fputs(",\"view\":", stdout); synapse_json_string(stdout, view->key);
        printf(",\"bytes\":%zu,\"sha256\":\"%s\"}\n", artifact_size, hash);
    } else printf("%s: %zu bytes, sha256 %s, view %s\n", artifact, artifact_size, hash, view->key);
    sc_model_free(&model);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        puts("synapse-chart " SC_VERSION);
        return 0;
    }
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        usage(stdout);
        return 0;
    }
    int result = 2;
    if (argc >= 2 && strcmp(argv[1], "inspect") == 0) result = command_inspect(argc, argv);
    else if (argc >= 2 && strcmp(argv[1], "build") == 0) result = command_build(argc, argv);
    else if (argc >= 2 && strcmp(argv[1], "view") == 0) result = command_view(argc, argv);
    else if (argc >= 2 && strcmp(argv[1], "tui") == 0) result = command_tui(argc, argv);
    else if (argc >= 2 && strcmp(argv[1], "export") == 0) result = command_export(argc, argv);
    if (result == 2) {
        usage(stderr);
        return 2;
    }
    return result;
}
