<!-- SPDX-License-Identifier: MIT -->
# ADR 0004: Browser-Independent `ncursesw` TUI as Default Desktop MIME Handler

- **Status**: Accepted
- **Date**: 2026-08-26
- **Scope**: `src/tui.c`, `src/main.c`, `data/org.synapse.Chart.desktop`, `data/application-vnd.synapse.chart.xml`

## Context

Opening `.synchart` bundles via a browser (`xdg-open` on generated HTML) pulls
in a graphical web engine, requires a Wayland/X11 session, and writes runtime
HTML files. Synapse's console-first architecture requires a fast, zero-browser
interactive viewer that works over SSH, in headless TTYs, and when launched
from Synapse Files or desktop MIME dispatch.

## Decision

1. **Native C `ncursesw` viewer (`src/tui.c`)**:
   - Consumes the validated `sc_scene` grid layout while retaining `sc_model`
     for multi-view C4 switching (`[`/`]`), dynamic step stepping (`<`/`>`), and
     scoped drill-down (`Enter`), alongside panning (arrows), node cycling
     (`Tab`/`n`, `Shift+Tab`/`p`), case-insensitive search (`/`), help (`?`),
     and `NO_COLOR` support.
   - Requires an interactive TTY (`isatty(STDIN_FILENO) && isatty(STDOUT_FILENO)`),
     performs zero subprocess launches or source mutations, and strips ASCII
     control characters (`< 0x20`, `0x7f`) from all rendered labels to block
     terminal escape injection (such as OSC 52).
   - Fixes all TUI human presentation strings to deterministic `en_US`
     regardless of session locale (`LC_ALL`/`LANG`), matching Synapse's CLI/TUI
     localization policy.
2. **Desktop MIME association (`data/`)**:
   - Register `application/vnd.synapse.chart` for `*.synchart` (weight 80) in
     `data/application-vnd.synapse.chart.xml`.
   - Bind `data/org.synapse.Chart.desktop` to
     `Exec=foot --title=Synapse\ Chart synapse-chart tui %f` (`TryExec=foot`,
     `Terminal=false`), keeping browser-backed `synapse-chart view` as an
     explicit opt-in command.

## Consequences

- **Positive**: Opening a `.synchart` bundle from Synapse Files or a desktop
  launcher never invokes a browser, never creates temporary HTML files, and
  operates identically across locales and terminal sessions.
- **Negative / Trade-offs**: Desktop launching assumes `foot` is installed
  (`TryExec=foot`); terminal geometry uses a fixed cell grid (`30x7` nodes)
  rather than force-directed coordinates, and non-TTY invocations of `tui` fail
  explicitly by design.
