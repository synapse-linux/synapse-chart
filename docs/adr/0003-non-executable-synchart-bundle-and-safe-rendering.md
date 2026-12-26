<!-- SPDX-License-Identifier: MIT -->
# ADR 0003: Non-Executable `.synchart` ZIP Bundle and Escaped SVG / DOM-Safe HTML Rendering

- **Status**: Accepted
- **Date**: 2026-08-26
- **Scope**: `src/model.c`, `src/render.c`, `src/main.c`

## Context

Compiled diagram interchange files are shared across teams and opened from file
managers or repositories. Embedding JavaScript, HTML, fonts, or arbitrary files
inside an interchange bundle turns chart files into an executable delivery
vehicle and defeats deterministic builds. Likewise, model labels supplied by
untrusted workspaces can contain XML/HTML/script payloads (`</script><script>...`)
or shell metacharacters in file paths.

## Decision

1. **Data-only `.synchart` ZIP container (`src/model.c`)**:
   - Stored (uncompressed) deterministic ZIP written via `libarchive` with
     normalized `uid=0`, `gid=0`, `perm=0644`, empty owner names, and `mtime`
     from `SOURCE_DATE_EPOCH` (default `0`).
   - Strictly permits exactly two regular entries: `manifest.json`
     (`synapse.chart.bundle/v1`, `kind=c4`, `modelSha256`) and `model.json`
     (`synapse.chart.model/v1`). Duplicates, non-regular entries, unexpected
     members, unknown schema majors, symlinks (`lstat`), or SHA-256 mismatches
     fail closed.
   - Knowledge graphs remain derived JSON in Alpha 1 and are rejected by
     `build`.
2. **Atomic no-overwrite publication (`sc_publish_file`)**:
   - Refuses to overwrite existing targets (`lstat` must return `ENOENT`),
     writes to a sibling `mkstemp` temporary file, `fchmod`, `fsync`, `link` to
     the target path, `unlink` the temp file, and `fsync` the parent directory.
3. **Hostile-label safe SVG and offline HTML (`src/render.c`)**:
   - Static SVG escapes `&`, `<`, `>`, `"`, `'` and strips control bytes.
   - Interactive HTML is a single self-contained file with a strict
     `Content-Security-Policy` (`default-src 'none'; connect-src 'none';
     object-src 'none'; base-uri 'none'; form-action 'none'`), escapes `<`, `>`,
     `&` in embedded JSON as `\u003c`, `\u003e`, `\u0026`, and populates the DOM
     exclusively via `textContent` and `createElementNS` (no `innerHTML`,
     `eval`, `fetch`, `XMLHttpRequest`, or external URLs).
   - `view` publishes content-addressed mode-`0600` HTML inside a verified
     caller-owned mode-`0700` `$XDG_RUNTIME_DIR/synapse-chart/` directory,
     launches `xdg-open` via direct `fork`/`execvp` argv with a 5 s timeout, and
     never logs or returns the private path.

## Consequences

- **Positive**: Reproducible byte-identical `.synchart` archives; executable
  viewer code remains owned solely by the installed verified binary; XSS,
  symlink attacks, path traversal, and shell injection fail closed.
- **Negative / Trade-offs**: Re-exporting to an existing path requires removing
  or choosing a new output filename; uncompressed ZIP storage trades slightly
  larger bundles for simpler, fully deterministic archive serialization.
