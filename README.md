<img src="docs/brand-concepts/openit-logo.svg" alt="OPENiT" width="260">

# OPENiT

OPENiT has two desktop editions.

| Edition | Features | Downloads |
| --- | --- | --- |
| **Native · 3.x** | Native Qt desktop app with an optional AI sidebar, Markdown, source, PDF, Word text and Excel sheets | [Native downloads for Windows and Linux](https://github.com/Amir3M/OPENiT/releases?q=Native) · [Native source](https://github.com/Amir3M/OPENiT/tree/native) |
| **Lite · 2.x** | Lightweight WebView workspace for Markdown, source code and configuration files | [Lite downloads][release] · [Try in a browser](#try-without-installing) |

## OPENiT Lite

Read project READMEs with their diagrams and task lists. Open a source file to fold a function and edit a line in place. Navigate JSON trees and grouped INI settings.

**[Download OPENiT Lite][release]** · [What’s new in 2.1.1][notes] · [Try without installing](#try-without-installing)

![OPENiT with the Markdown editor, document preview and toolbar in the light theme](docs/screenshots/openit-light.png)

[View the same workspace in OPENiT’s dark theme](docs/screenshots/openit-dark.png).

## Download

The [OPENiT 2.1.1 release][notes] includes Windows and Linux x64 downloads with SHA-256 checksums.

| Platform | Download | Requirements |
| --- | --- | --- |
| Windows | [x64 installer][windows] | Windows 10 or 11 with WebView2 |
| Linux | [x64 .deb][linux-deb] · [x64 AppImage][linux-appimage] | Compatible WebKitGTK 4.1 runtime |

Download and run the Windows installer to install or upgrade OPENiT. On Linux, install the `.deb` with your package manager or make the AppImage executable and run it. For platform details and builds from source, see the [native app guide](docs/native-app.md).

Starting with 2.1.1, **Help → Check for updates** checks this GitHub repository.

## Read and edit source code

The app bundles **186 syntax grammars** for offline use. Search across syntax tokens, follow indentation guides, and fold blocks in supported languages. Turn on **Edit in preview** to type directly in the code pane with undo and redo. Small, unwrapped files can keep their syntax colors while you edit.

![TypeScript edited directly in Preview with syntax colors, indentation guides, and the current line highlighted](docs/screenshots/code-preview.webp)

## Navigate JSON and INI

Expand JSON objects and arrays, select a key to see its path, or read INI settings grouped by section. Turn on **Edit in preview** to change a configuration value. The app can recognize JSON and INI-style settings in files such as `.conf` and `.cfg`. Override detection with **Preview format** in the toolbar or with `Ctrl+Shift+L`.

![JSON tree and grouped INI settings side by side, with the selected JSON path visible](docs/screenshots/configuration-preview.webp)

## Preview SVG and HTML

Open SVG files as images, zoom in for details, or browse reusable SVG symbols in a gallery. Preview HTML offline with local stylesheets, images, and fonts from the document’s folder on desktop. **Preview / Code** switches between the rendered file and its source.

## Read Markdown and Mermaid

Jump between headings in Contents, tick a task in the rendered page, and view Mermaid diagrams offline. Export the document as standalone HTML or save a diagram as SVG. The demo includes flowcharts, sequence diagrams, and math labels. [View the sample document](docs/demo.md)

Keep related files in tabs, compare two documents side by side, or use **Focus** to give one document the full window. On desktop, the last workspace reopens by default with saved files and local drafts. Manage recovery for Default in **File → File settings**. **View → Appearance** offers OPENiT’s light and dark themes, a system option, custom colors and fonts, and adjustable title-bar opacity on supported desktops.

The interface is available in English and Persian. Mixed-direction Markdown renders each block according to its text, so Persian and English can appear in the same document.

## Get started

1. Use **Open** or drag in a file. On Windows and Linux, you can also choose **OPENiT** from the system’s **Open with** menu for supported file types.
2. Choose **Source**, **Split**, or **Preview**. To make changes from the rendered view, turn on **Edit in preview**.
3. Press `Ctrl+S` to save. A new tab suggests a filename that matches its format, such as `Untitled.cpp`. On Android, the first save of an opened file creates a copy.

Paste copied text and images into Markdown from **Source** or **Edit in preview**. Image data included in the clipboard is embedded in the document. For a source that copies only text, use its **Copy image** command to paste the image separately.

| Shortcut | Action |
| --- | --- |
| `Ctrl+O` / `Ctrl+S` | Open / Save |
| `Ctrl+1` / `Ctrl+2` / `Ctrl+3` | Source / Split / Preview |
| `Ctrl+E` | Toggle Edit in preview |
| `Ctrl+Shift+L` | Choose a preview format |
| `Ctrl+Shift+F` / `Ctrl+F` | Find in the document / Filter Contents |
| `Alt+←` / `Alt+→` | Go back or forward through local files visited in the current tab |
| `F8` / `Esc` | Enter / Leave Focus |

## Try without installing

Download the [2.1.1 source ZIP][source], extract the whole archive, and open `index.html` in a browser. Keep the extracted folders together so the preview, syntax grammars, and diagrams work offline. Choose **Load sample document** on the empty screen to try it out.

Chrome and Edge can save back to a file you’ve opened when the browser grants file access. Other browsers download the saved copy. Remote images and external links can still use the network.

## Project documentation

[Native setup and builds](docs/native-app.md) · [Updates and signing](docs/updates.md) · [Size budgets and UI validation](docs/size-and-ui-audit.md) · [Changelog](CHANGELOG.md) · [Report an issue][issues]

Run the JavaScript tests with `npm ci && npm test`. For browser and platform checks, see [validation in the native app guide](docs/native-app.md#validation-status).

[release]: https://github.com/Amir3M/OPENiT/releases/latest
[notes]: https://github.com/Amir3M/OPENiT/releases/tag/v2.1.1
[windows]: https://github.com/Amir3M/OPENiT/releases/download/v2.1.1/OPENiT_2.1.1_x64-setup.exe
[linux-deb]: https://github.com/Amir3M/OPENiT/releases/download/v2.1.1/OPENiT_2.1.1_amd64.deb
[linux-appimage]: https://github.com/Amir3M/OPENiT/releases/download/v2.1.1/OPENiT_2.1.1_amd64.AppImage
[source]: https://github.com/Amir3M/OPENiT/archive/refs/tags/v2.1.1.zip
[issues]: https://github.com/Amir3M/OPENiT/issues
