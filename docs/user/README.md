# Fabulor User Manual

This directory is the single source for Fabulor user documentation. GitHub
renders the Markdown files directly, and any future documentation site must be
generated from these same files rather than maintained separately.

The manual describes Fabulor on Windows 11 x64. Fabulor's current interface
and behaviour are the reference for these instructions. Historical XChat and
HexChat documentation may inform the structure and IRC concepts.

## Available

- [Features](features.md)
- [Getting started](getting-started.md)
- [Networks and connections](networks-and-connections.md)
- [Main window](main-window.md)
- [Keyboard shortcuts](keyboard-shortcuts.md)
- [Commands](commands.md)
- [Settings reference](settings-reference.md)
- [Preferences](preferences.md)
- [Themes and colours](themes-and-colours.md)
- [Sounds and alerts](sounds-and-alerts.md)
- [Input history and conversation logs](history-and-logs.md)
- [Add-ons](addons.md)
- [Security and privacy](security-and-privacy.md)
- [Troubleshooting](troubleshooting.md)
- [Migrating from XChat or HexChat](migration-from-xchat-and-hexchat.md)
- [Glossary](glossary.md)

## Release Verification

The [User Documentation checklist](../../To-Do.md#user-documentation) records
installed checks and remaining walkthroughs. The 1.1.0 release records
verification of the [keyboard fixes and optional SDK](../../To-Do.md#110-release-candidate).
The [main window guide](main-window.md#keyboard-and-accessibility) records the
Narrator limitation observed in 1.1.1.

Plugin authors should use the separate
[plugin authoring guides](../plugin-authoring-guides.md).

## Writing Rules

- Write original Fabulor-specific prose.
- Verify menu names, commands, paths, defaults, and persistence against the
  installed client.
- Target ordinary users first; put implementation details in architecture or
  plugin documentation.
- Use Windows 11 paths and terminology unless a feature explicitly supports
  portable mode.
- Do not promise inherited XChat or HexChat behaviour merely because similar
  code remains.
- Add screenshots only when they clarify a workflow that text cannot explain
  efficiently.
- Keep screenshots under `docs/user/images`. Use a demo profile with sample IRC
  data, capture only the relevant window, and strip embedded text metadata.
- Link to existing technical documentation instead of duplicating it.
- Record unsupported or retired behaviour explicitly where users migrating
  from XChat or HexChat are likely to expect it.

## Reference Policy

Historical HexChat and XChat documentation are research references, not copy
sources. Their factual IRC explanations and topic structure may guide the
manual, but substantial passages must not be copied. The
[reference map](hexchat-reference-map.md) records how each historical HexChat
chapter is handled.

Use these approved sources for optional theme downloads:

- [HexChat colour themes](https://hexchat.github.io/themes.html), for optional
  `.hct` colour themes; and
- [OpenDesktop](https://www.opendesktop.org/), the approved source for optional
  GTK4 desktop themes.

Use repository-relative links for Fabulor downloads, guides, security
information and plugin documentation. Use direct links for Fabulor GitHub
issues, issue forms and network-operator documentation for network-specific
commands.
