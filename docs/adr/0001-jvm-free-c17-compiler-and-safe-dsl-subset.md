<!-- SPDX-License-Identifier: MIT -->
# ADR 0001: JVM-Free C17 Compiler and Safe Data-Only Structurizr DSL Subset

- **Status**: Accepted
- **Date**: 2026-08-26
- **Scope**: `src/main.c`, `src/model.c`, `src/dsl.c`, `Makefile`, `docs/provenance.md`

## Context

Synapse requires an offline, console-first architecture diagram compiler and
renderer compatible with C4 semantics and common Structurizr workspace files.
Bundling upstream Structurizr Lite/CLI would pull in a JVM/JRE and large WAR
artifacts, violate Synapse's native C17 footprint and repository size limits,
and introduce scripting/include attack surfaces (`!include`, `!script`, plugins,
and remote resolution) when opening untrusted workspace files.

## Decision

Implement Synapse Chart as an independent, clean-room MIT C17 binary linked
against released `libsynapse-core`, `json-c`, `libarchive`, OpenSSL `libcrypto`,
and `ncursesw`, with zero copied, translated, or bundled upstream Structurizr
code, fonts, or icons.

Support two bounded C4 source adapters:

1. **Structurizr `workspace.json` (`src/model.c`)** — bounded to 16 MiB input,
   JSON depth 128, 4,096 elements, 16,384 relationships, 512 views, and 8,192
   view references; globally validates IDs, instance references, relationship
   endpoints, and view references.
2. **Safe-profile Structurizr `.dsl` (`src/dsl.c`)** — valid UTF-8, ≤ 16 MiB,
   line length ≤ 16,384 bytes, ≤ 64 tokens/line, nesting depth ≤ 64. Supports
   `!identifiers hierarchical|flat`, `person`, `softwareSystem`, `container`,
   `component`, relationships, `deploymentEnvironment` / `deploymentNode` /
   `infrastructureNode` / `containerInstance` / `softwareSystemInstance`, and
   the five C4 view kinds (`systemContext`, `container`, `component`, `dynamic`,
   `deployment`). **Explicitly rejects** `!include`, `!script`, plugins, macros,
   expressions, external resolution, and unknown semantic statements. Bounded
   `properties`, `perspectives`, `styles`, `configuration`, `branding`,
   `terminology`, `element`, and `relationship` blocks are skipped cleanly.

## Consequences

- **Positive**: Small, auditable, hardened C17 binary (`x86-64-baseline`,
  `FORTIFY_SOURCE=3`, PIE, full RELRO) usable without Wayland, a browser, or a
  JVM; hostile DSL directives fail closed before reading extra files or
  executing code.
- **Negative / Trade-offs**: Full Structurizr DSL parity (includes, archetypes,
  expressions, custom themes/styles, manual vertices) is intentionally out of
  scope in Alpha 1; unsupported statements fail explicitly rather than degrading
  silently.
- **Attribution**: Product surfaces state "C4-compatible" or "Structurizr
  workspace compatible (safe profile)" and never claim to be the official
  Structurizr renderer (see [provenance.md](../provenance.md)).
