# Hyper PSO Precaching

Hyper PSO Precaching is a UE 5.8 Win64 runtime plugin that enables Unreal's PSO preparation, presents a customizable startup progress screen, and applies a conservative World Partition streaming profile. It is designed to work without Blueprint or C++ setup.

## Install

1. Copy the `HyperPSOPrecaching` folder into your project's `Plugins` folder.
2. Enable **Hyper PSO Precaching** in **Edit > Plugins** and restart Unreal Editor.
3. Recommended PSO and shader-library defaults are configured automatically when the editor loads the plugin. No setup button is required.
4. Optionally open **Project Settings > Game > Hyper PSO Precaching** to change the text, font, colors, scale, position, and progress-bar style.

Existing PSO and shader-library configuration values are preserved. **Restore Recommended Setup** is an optional recovery action, not an installation step. Keep the project's `Config` files writable so automatic setup can be saved.

See [Documentation/GettingStarted.md](Documentation/GettingStarted.md) for behavior, testing, custom-font cooking, World Partition details, and limitations.

## Requirements

- Unreal Engine 5.8
- Win64
- CommonUI engine plugin (enabled automatically by the plugin descriptor)

No AsyncLoadingScreen or other third-party loading-screen plugin is required.
