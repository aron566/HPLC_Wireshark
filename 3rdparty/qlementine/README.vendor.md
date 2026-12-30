# Qlementine (vendored)

- Upstream: https://github.com/oclero/qlementine
- Version: v1.6.0 (tag `v1.6.0`, commit `ed5dafb`)
- License: MIT (see LICENSE), Copyright (c) 2022 Olivier Cléro
- Requires Qt 6.8+; this project builds with Qt 6.11.
- Included: upstream `lib/include`, `lib/src` and `lib/resources`
  (message-box SVG icons, dark/light theme JSON, Inter / Inter Display
  and Roboto Mono fonts) plus the upstream LICENSE file.
- Omitted: the `QlementineStylePlugin` Qt style plugin sources
  (`src/style/QlementineStylePlugin.*`, `qlementine_style_plugin.json`)
  and the upstream CMake files, showcase and sandbox. This project
  instantiates `oclero::qlementine::QlementineStyle` directly.
- Local modifications: none to upstream sources. The only added files
  are `qlementine.pri` (qmake integration, source list mirrors the
  upstream `lib/CMakeLists.txt`), this README, and
  `include/oclero/qlementine/qlementine_export.h`, a locally generated
  equivalent of the header upstream produces with CMake
  GenerateExportHeader for a static build (export macros empty).
- Build integration: `qlementine.pri`, included from the main project
  and from the toolbar-serial probe. It adds `QT += svg` (Qlementine
  renders its SVG icons with QSvgRenderer) and picks the platform
  window backend (Windows / macOS Objective-C++ / Linux). The optional
  Linux DBus/XCB integration (`QLEMENTINE_WITH_DBUS`,
  `QLEMENTINE_WITH_XCB`) is not enabled.
- Fonts: Inter and Inter Display are licensed under the SIL Open Font
  License 1.1; Roboto Mono under the Apache License 2.0. See
  `../../THIRD_PARTY_LICENSES.md` for the full notices.
