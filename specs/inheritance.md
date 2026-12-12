# Inheritance

Proposed for after Packager 1.0.

Allow `locations` and `components` to be declared at the root of an installer config. Those declarations apply to every platform. Each platform section can extend either list with its own entries. For example, a shared `Core` component can be declared once at the root, and the macOS section can add a macOS-only component alongside it.
