# Tanktics Version 0.5

This release improves rendering and frame pacing on Windows and Android, smooths Android crane/cargo presentation while panning, and fixes Smart Tanks patrol departure in Stone Age 5. Further frame-rate optimizations are active.

The public Android build has no FPS counter. Game data, simulation speed and existing saves/settings remain compatible. See the README for downloads and update instructions.

## Native Linux port milestone

Completed: a native Linux build path (Nobara 44 and Ubuntu 24.04.5), an ffmpeg-backed enhanced-movie
decoder behind `EnhancedMovie`, asset-root canonicalisation so relative and absolute launches resolve
identically, per-panel desktop fullscreen plus a persisted `PANEL`/`PANELFILL` setting, and LAN co-op
enabled end to end across two machines (host/join, and a joiner re-establishing after co-op started).

Checks that ran on both targets with the final binaries: `--self-test` (1110 native behaviour, 278
controller menu navigation and selection, 6 menu sound event checks), `--verify`, and `--pc-display-test`
(17 aspect/persistence/window-sizing checks). `--frontend-media-test` still exits 1 identically on the
unmodified Windows-era binary — a pre-existing gap, reported rather than papered over.

Unresolved: an uncaught SDL failure ("That operation is not supported") at mission start on one X11
laptop; the crash payload and the ruled-out display calls are recorded, the failing call site is not yet
identified. New probe drivers (`peer_probe`, `enet_probe`, `lobby_probe`, `session_probe`,
`session_traffic_probe`) are registered in the repository policy.
