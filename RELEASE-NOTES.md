# OPENiT Native 3.0.0

The first stable version of the native desktop edition includes an optional AI sidebar, Markdown reading and editing, workspaces, PDF viewing, Word text and Excel sheet tools. OPENiT Lite continues as the WebView edition on the 2.x release line.

## Downloads

| Platform | File | Instructions |
| --- | --- | --- |
| Windows x64 | `OPENiT-3.0.0-windows-x64-setup.exe` | Save open documents, close OPENiT, and run the per-user installer. Use this download to replace an existing installation. |
| Windows x64 portable | `OPENiT-3.0.0-windows-x64.zip` | Extract the entire archive, then run `Openit.exe`. |
| Linux x86-64 portable | `OPENiT-3.0.0-linux-x86_64.tar.xz` | Extract the archive and start `./Openit` from the extracted folder. Requires glibc 2.38+ and OpenSSL 3. Tested on Ubuntu 24.04 x86-64. |

The native edition stores preferences, chat history, workspaces and draft recovery in its own profile. Save any open WebView drafts to files before upgrading. Open your saved documents in Native, then set up its workspaces and preferences. Existing Native preview profiles are reused.

The Windows installer is unsigned and can trigger a SmartScreen prompt. Use the SHA-256 checksums alongside the downloads to verify the files.

## Highlights

- Ask about a selection, attach a file, draft new content or apply an answer to a Markdown document. Choose a cloud provider or connect to a locally installed Ollama model.
- Edit Markdown in preview, insert inline code, zoom with Ctrl+wheel, and fit large images to the reading column. Persian and Arabic text detection, light and dark menus, and workspace controls are included.
- Read PDFs and edit Word text or Excel cells, rows, columns, formulas and sheets. Save edited Office content as a separate copy.

Open **Help → Native releases** for future native builds. Lite users can continue receiving 2.x releases through their existing update check. [OPENiT Lite downloads](https://github.com/Amir3M/OPENiT/releases/latest)

## راهنمای نصب

برای جایگزین کردن نسخهٔ قبلی در ویندوز، ابتدا پیش‌نویس‌های باز را در فایل ذخیره کن، برنامه را ببند و `OPENiT-3.0.0-windows-x64-setup.exe` را اجرا کن. برنامهٔ نیتیو تنظیمات و ورک‌اسپیس‌های خودش را دارد. در لینوکس، بستهٔ `tar.xz` را استخراج کن و از داخل پوشهٔ آن `./Openit` را اجرا کن. نسخهٔ ۲ همچنان شاخهٔ سبک WebView است و نسخهٔ ۳ شاخهٔ نیتیو همراه با هوش مصنوعی.
