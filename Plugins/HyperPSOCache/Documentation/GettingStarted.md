# Hyper PSO Precaching - Getting Started

## What the plugin does

Hyper PSO Precaching coordinates Unreal Engine's runtime PSO precaching and shader pipeline cache during startup. A Slate screen shows while Unreal reports pending precompile work. Once Unreal finishes its loading phase, the screen waits for an empty PSO queue and a short quiet interval. New work resets that interval. A separate finite PSO timeout prevents an indefinite wait.

The plugin also applies a conservative World Partition streaming profile at runtime. The profile spreads expensive streaming work across frames and keeps diagnostic overlays and spike logging disabled by default.

## Plug-and-play installation

1. Copy the plugin to `<YourProject>/Plugins/HyperPSOPrecaching`.
2. Enable the plugin and restart Unreal Editor.
3. The editor automatically fills in missing PSO, stable shader-key, and shared shader-library settings. No Blueprint, C++, or setup-button action is required.
4. Optionally go to **Project Settings > Game > Hyper PSO Precaching** to customize the screen.

Automatic setup writes only when defaults are missing or a legacy PSO setting needs migration. Existing PSO and shader-library choices are kept. **Restore Recommended Setup** explicitly restores the recommended values if needed. Keep `Config/DefaultEngine.ini` and `Config/DefaultGame.ini` writable, and include their changes in source control. Packaged games never edit these source configuration files.

Older `ProxyCreationWhenPSOReady` and `ProxyCreationDelayStrategy` entries are migrated to UE 5.8's `ProxyCreationStrategy` without changing their intended behavior. An initial upgrade launch can still report warnings from old entries that Unreal read before the plugin loaded; subsequent launches use the migrated configuration.

This automates configuration, not your project's PSO collection and cook workflow.

## Customizing the startup screen

The settings page contains only player-facing choices:

- show the startup screen and optionally reuse it for map loads;
- replace every displayed line of text;
- show or hide status text and the progress bar;
- choose a project `Font` asset or keep Unreal's built-in font;
- change interface scale and top, center, or bottom placement;
- change background, accent, track, title, and status colors;
- expand **Advanced** under Style for content width, font sizes, bar height, and bar roundness.

When a project font is selected, the plugin adds that font's directory to `DirectoriesToAlwaysCook` so a font used only by the startup screen is still packaged. Selecting a font already used elsewhere is also supported.

## World Partition behavior

The World Partition profile remains automatic and intentionally has no beginner-facing tuning panel. It covers incremental registration and unregistration, async loading budgets, adaptive AddToWorld timing, streaming-cell limits, incremental garbage collection, and HLOD warmup. Advanced teams can still use the plugin's Blueprint library and `HyperPSO.WP.*` console commands for inspection and runtime control.

Diagnostic overlays, periodic PSO logging, World Partition spike logging, and debug drawing are off by default.

## Test every execution path

PIE, Standalone Game, Launch Game, and packaged builds use different Unreal paths and should be tested separately.

- Packaged builds use MoviePlayer and Slate.
- UnrealEditor standalone launches use the editor-safe viewport overlay.
- The editor preview reports real pending work; it never fabricates compilation progress.
- Project-specific viewport classes are preserved. The preview is skipped for custom viewport classes; PSO preparation remains enabled.
- For Unreal's uncustomized default viewport, CommonUI's engine viewport is selected in memory for PIE and packaged games. Standalone editor preview uses the plugin's safe subclass. No viewport class name is saved to an ini file. A project's custom viewport remains its owner's responsibility and should derive from CommonGameViewportClient when it uses CommonUI.
- A zero-work cache should close after engine loading and the minimum/grace time.
- A stalled cache should close at the safety timeout and emit one warning.

The default PSO timeout is 180 seconds after engine loading finishes. Invalid/non-positive timeout values fall back to 180 seconds; the upper bound is 600 seconds. This bounds the plugin's PSO wait, not arbitrary engine or asset-loading hangs.

Existing startup movies and loading screens keep ownership of MoviePlayer. When another screen is already prepared or playing, the plugin does not replace it; that screen remains responsible for its own completion policy. The plugin only stops its own screen, and never clears another system's loading-screen handlers. Its batching returns to Background after its screen finishes.

## Developer validation

Run the `Hyper.PSO` Unreal Automation tests for completion timing, finite timeouts, idempotent automatic setup, legacy migration, and beginner-facing settings. The editor/cook-only `DeveloperToolSettings` module dependency refreshes packaging settings in the current process; it adds no runtime engine-plugin dependency.

## Important limitation

The plugin does not discover every PSO automatically and does not replace Unreal's representative gameplay traversal, PSO collection, stable-key generation, cook, or shader-library pipeline. The displayed count is live diagnostic progress, not a fixed shader inventory.

## Support

Support and publisher information: https://gamesbyhyper.com/
