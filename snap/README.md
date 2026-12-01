# Snap packaging for Bonbon

`snapcraft.yaml` is the official recipe: it builds Bonbon 0.3.38 from the
`v0.3.38` tag, with `base: core24`, `grade: stable`, and `confinement: strict`.
`snapcraft-local.yaml` is the same recipe with `source: .` for a local
checkout (needed until the tag is pushed, and useful when a build should
follow the current Git revision).

Snapcraft has no flag for an alternate project file, so a helper swaps
the recipe for the duration of the build:

```
snap/build-local.sh
```

The `kde-neon-6` extension supplies Qt 6.8+ via `kf6-core24`. Extra plugs
are `home`, `removable-media`, and `raw-input` (tablet evdev; not
auto-connected). Qt stylus events usually work through the `wayland`/`x11`
plugs alone.

If a Wacom or similar tablet is silent until connected:

```
sudo snap connect bonbon:raw-input
```
