# Schema unification

Proposed for after Packager 1.0.

Use a generalisation of the typed PropertySheet syntax that Reflex CLI uses for `reflex generate`. Installer configs and project sheets should share standard rules for tokenisation, inheritance, and platform selectors such as `@macos` and `@windows`. Each sheet can define the fields and types its own schema accepts.

This requires work in Reflex CLI to make the typed sheet handling and inheritance logic reusable outside the project generation schema.
