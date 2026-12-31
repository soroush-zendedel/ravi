# Stage 25 — Configuration manager and TUI boundary

Stage 25 should build its configuration manager and interactive TUI on the
shared `common_params` configuration model. For compute controls, the
authoritative state is `common_params::compute`; CLI and TUI must use the same
policy selection, validation, inheritance, and effective-settings formatter.
UI actions should update this state through shared helpers and refresh their
display from the resolved state, including explicit parameter overrides and
backend limitations.

The configuration manager will own the future persistent settings lifecycle:
XDG configuration storage, user-selected GGUF model directories, model
selection, saved profiles, output plugin selection, and persistent inference
and compute settings. Invoking Ravi without arguments may open an interactive
TUI. Model discovery, profile selection, and output-plugin choices should
produce ordinary shared configuration consumed by the same inference entry
points as CLI arguments.

This note sets the integration boundary only. It does not choose a serialized
format, add persistent configuration, or implement TUI controls. Keep CLI
compatibility and headless server operation independent of TUI availability.
