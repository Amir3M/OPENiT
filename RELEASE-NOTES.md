# OPENiT Native 3.0.2

- Fixed a Copilot CLI 1.0.123 session creation error. The signed-in assistant can now send prompts through OPENiT.
- Closing the application saves open tabs and unsaved text, Word and Excel edits into the local profile. Reopening returns to the last workspace session. Switch to another workspace or session to bring back its tabs.
- New text tabs take their names from the first 20 visible characters, once they have content. Saved files keep their filenames and manually renamed tabs keep their names.
- The AI sidebar has a GitHub Copilot setup guide. Choose the installation folder, let OPENiT download and verify the official Copilot CLI, then select **Sign in with GitHub**. An existing CLI on PATH can also connect.

## Downloads

| Platform | File | Installation |
| --- | --- | --- |
| Windows x64 | `OPENiT-3.0.2-windows-x64-setup.exe` | Close OPENiT and run the per-user installer in your existing installation folder. The installer is unsigned. |
| Windows x64 portable | `OPENiT-3.0.2-windows-x64.zip` | Extract all files and run `Openit.exe`. |
| Linux x86-64 portable | `OPENiT-3.0.2-linux-x86_64.tar.xz` | Extract and run `./Openit`. Requires glibc 2.38+ and OpenSSL 3. |

## نکات نسخه

- خطای ساخت نشست GitHub Copilot برطرف شد و ارسال پرامپت با حساب متصل آزمایش شد.
- پیش‌نویس‌ها و تب‌های هر ورک‌اسپیس پس از خروج حفظ می‌شوند. برای دیدن تب‌های یک ورک‌اسپیس دیگر، آن را از انتخابگر باز کن.
- برای نصب Copilot از پنل هوش مصنوعی **راه‌اندازی GitHub Copilot** را بزن، محل نصب را انتخاب کن و سپس **ورود با GitHub** را بزن.
- برای ارتقای ویندوز فایل Setup را اجرا کن. نصب‌های نیتیو از همان پروفایل قبلی استفاده می‌کنند.

The WebView edition remains on the 2.x release line. [OPENiT Lite downloads](https://github.com/Amir3M/OPENiT/releases/latest)
