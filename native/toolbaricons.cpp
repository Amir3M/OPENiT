#include "toolbaricons.h"

#include <QColor>
#include <QHash>
#include <QPainter>
#include <QSvgRenderer>

QIcon toolbarIcon(const QString &name, const QColor &color)
{
    // Openit toolbar and provider glyphs.
    static const QHash<QString, QString> paths {
        { "toc", R"svg(<path d="M8 6h13"/><path d="M8 12h13"/><path d="M8 18h13"/><path d="M3.5 6h.01"/><path d="M3.5 12h.01"/><path d="M3.5 18h.01"/>)svg" },
        { "open", R"svg(<path d="M3 7a2 2 0 0 1 2-2h3.6a2 2 0 0 1 1.6.8l.9 1.2a2 2 0 0 0 1.6.8H19a2 2 0 0 1 2 2v7a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/>)svg" },
        { "save", R"svg(<path d="M19 21H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h11l5 5v11a2 2 0 0 1-2 2z"/><path d="M17 21v-8H7v8"/><path d="M7 3v5h8"/>)svg" },
        { "saveAs", R"svg(<path d="M14 3H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V8z"/><path d="M14 3v5h5"/><path d="M12 12v6"/><path d="M9 15h6"/>)svg" },
        { "reload", R"svg(<path d="M21 12a9 9 0 1 1-2.6-6.4"/><path d="M21 3v5h-5"/>)svg" },
        { "undo", R"svg(<path d="m9 5-5 5 5 5M4 10h10a5 5 0 0 1 0 10h-3"/>)svg" },
        { "sparkles", R"svg(<path d="M9.5 5 11 10l5 1.5-5 1.5-1.5 5L8 13l-5-1.5L8 10zM18 2l.8 2.7 2.7.8-2.7.8-.8 2.7-.8-2.7-2.7-.8 2.7-.8zM18.5 15l.7 2.3 2.3.7-2.3.7-.7 2.3-.7-2.3-2.3-.7 2.3-.7z"/>)svg" },
        { "providerChatGpt", R"svg(<path d="M12 2.8 20 7.4v9.2l-8 4.6-8-4.6V7.4z"/><path d="m12 2.8 4 7-4 2.2m8-4.6-4 7-4-2.4m8 4.6h-8v-4.6m0 9.2-4-7 4-2.2m-8 4.6 4-7 4 2.4m-8-4.6h8V12"/>)svg" },
        { "providerCopilot", R"svg(<path d="M5 8V6.6A2.6 2.6 0 0 1 7.6 4h8.8A2.6 2.6 0 0 1 19 6.6V8M12 4V2"/><rect x="3" y="8" width="18" height="9" rx="4"/><path d="M8 11v3m8-3v3m-7 6h6"/>)svg" },
        { "providerGemini", R"svg(<path d="M12 2C13.5 8 16 10.5 22 12c-6 1.5-8.5 4-10 10-1.5-6-4-8.5-10-10C8 10.5 10.5 8 12 2z"/>)svg" },
        { "providerQwen", R"svg(<path d="M2.5 12 8.2 6.3l5.7 5.7-5.7 5.7zM10.1 12l5.7-5.7 5.7 5.7-5.7 5.7z"/><path d="M12 3v2m0 14v2"/>)svg" },
        { "providerDeepSeek", R"svg(<path d="M2.5 13c2-3 5.8-4.3 10.4-3V7.6c2.3.1 3.5 1.3 4 3.1 1.5-1.6 3-2 5-1.7-.3 3.5-2.4 5.5-5.3 5.5-2 2.6-4.8 4-8 4-2.9 0-5.6-1.7-6.1-5.5z"/><path d="M6.7 12.7h.01"/>)svg" },
        { "providerClaude", R"svg(<path d="m12 2-1 7M19 4.4l-5 5.7m7.9-.7-7 2.6m6.9 3.9-7.4-2.1m3.3 6.9-5.2-5.9M10.6 22l.5-7.5m-6.2 4.1 4.5-5.5M2 13l7.5-.7M3.5 5.6l6.4 4.4"/>)svg" },
        { "providerOllama", R"svg(<path d="M7 8V3.5a1.2 1.2 0 0 1 2.3-.5l2.1 4.1h1.2L14.7 3a1.2 1.2 0 0 1 2.3.5V8l1.7 2.3v5.4a4 4 0 0 1-4 4H9.3a4 4 0 0 1-4-4v-5.4z"/><path d="M9.4 12.6h.01m5.18 0h.01M11 16h2"/>)svg" },
        { "redo", R"svg(<path d="m15 5 5 5-5 5m5-5H10a5 5 0 0 0 0 10h3"/>)svg" },
        { "addRow", R"svg(<rect x="3" y="4" width="18" height="10" rx="1.5"/><path d="M3 9h18m-9-5v10m-3 5h6m-3-3v6"/>)svg" },
        { "addColumn", R"svg(<rect x="3" y="3" width="11" height="18" rx="1.5"/><path d="M8.5 3v18M3 12h11m3 0h5m-2.5-2.5v5"/>)svg" },
        { "formula", R"svg(<path d="M13 4h-1.6A3 3 0 0 0 8.5 6.4L6.6 17A3 3 0 0 1 3.7 19.5H3m1-9h9m2 3 6 6m0-6-6 6"/>)svg" },
        { "replace", R"svg(<path d="M4 6h14m-3-3 3 3-3 3m5 9H6m3-3-3 3 3 3M5 12h14"/>)svg" },
        { "export", R"svg(<path d="M12 3v12m-4-4 4 4 4-4M4 16v4h16v-4"/>)svg" },
        { "back", R"svg(<path d="M19 12H5"/><path d="m11 18-6-6 6-6"/>)svg" },
        { "forward", R"svg(<path d="M5 12h14"/><path d="m13 18 6-6-6-6"/>)svg" },
        { "search", R"svg(<circle cx="11" cy="11" r="7"/><path d="m20.5 20.5-4.2-4.2"/>)svg" },
        { "code", R"svg(<path d="m16 18 6-6-6-6"/><path d="m8 6-6 6 6 6"/>)svg" },
        { "columns", R"svg(<rect x="3" y="3" width="18" height="18" rx="2"/><path d="M12 3v18"/>)svg" },
        { "eye", R"svg(<path d="M2.2 12S6 5.5 12 5.5 21.8 12 21.8 12 18 18.5 12 18.5 2.2 12 2.2 12"/><circle cx="12" cy="12" r="3"/>)svg" },
        { "taskOn", R"svg(<path d="m9 11.5 2.6 2.6L21 4.5"/><path d="M20 12v7a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2h10"/>)svg" },
        { "wrap", R"svg(<path d="M3 6h18"/><path d="M3 18h7"/><path d="M3 12h13a3 3 0 0 1 0 6h-3"/><path d="m11 16-2 2 2 2"/>)svg" },
        { "fileCode", R"svg(<path d="M14 3H6a1 1 0 0 0-1 1v16a1 1 0 0 0 1 1h12a1 1 0 0 0 1-1V8zm0 0v5h5M10 11l-2 2 2 2m4-4 2 2-2 2"/>)svg" },
        { "globe", R"svg(<circle cx="12" cy="12" r="9"/><path d="M12 3a15 15 0 0 1 0 18 15 15 0 0 1 0-18"/><path d="M3 12h18"/>)svg" },
        { "ltr", R"svg(<path d="M4 7h9"/><path d="M4 12h6"/><path d="M4 17h9"/><path d="M16 9.5h4"/><path d="m18 7 2.5 2.5L18 12"/>)svg" },
        { "rtl", R"svg(<path d="M11 7h9"/><path d="M14 12h6"/><path d="M11 17h9"/><path d="M4 9.5h4"/><path d="M6 7 3.5 9.5 6 12"/>)svg" },
        { "minus", R"svg(<path d="M5 12h14"/>)svg" },
        { "plus", R"svg(<path d="M12 5v14"/><path d="M5 12h14"/>)svg" },
        { "appearance", R"svg(<path d="M10 20H9a7 7 0 0 1 0-14h5a7 7 0 0 1 4 1.3M6 10h.01M9 9h.01M6 14h.01"/><path d="m13 15 5.6-5.6a1.4 1.4 0 0 1 2 2L15 17m-2-2a2 2 0 0 0-2 2c0 1-.6 1.8-1.5 2.5 3.4.3 5.5-.5 5.5-2.5a2 2 0 0 0-2-2Z"/>)svg" },
        { "sun", R"svg(<circle cx="12" cy="12" r="4"/><path d="M12 2v2"/><path d="M12 20v2"/><path d="m4.9 4.9 1.4 1.4"/><path d="m17.7 17.7 1.4 1.4"/><path d="M2 12h2"/><path d="M20 12h2"/><path d="m4.9 19.1 1.4-1.4"/><path d="m17.7 6.3 1.4-1.4"/>)svg" },
        { "moon", R"svg(<path d="M20.5 13.3A8.5 8.5 0 1 1 10.7 3.5a6.8 6.8 0 0 0 9.8 9.8"/>)svg" },
        { "monitor", R"svg(<rect x="2" y="3" width="20" height="14" rx="2"/><path d="M8 21h8"/><path d="M12 17v4"/>)svg" },
        { "lineGuide", R"svg(<path d="M3 6h13M8 18h13M17 6a4 4 0 0 1 0 8H7a3 3 0 0 0-3 3v1"/><path d="m2 16 2 2 2-2"/>)svg" },
        { "sync", R"svg(<path d="M7 4v16"/><path d="m3.5 7.5 3.5-3.5 3.5 3.5"/><path d="M17 20V4"/><path d="m13.5 16.5 3.5 3.5 3.5-3.5"/>)svg" },
        { "documents", R"svg(<rect x="2" y="6" width="9" height="15" rx="1.5"/><rect x="13" y="3" width="9" height="15" rx="1.5"/>)svg" },
        { "bookmark", R"svg(<path d="M6 3h12v18l-6-4-6 4z"/>)svg" },
        { "tabsVertical", R"svg(<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M10 4v16M6 8h1m-1 4h1m-1 4h1"/>)svg" },
        { "tabsHorizontal", R"svg(<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M3 10h18M8 7h2m4 0h2"/>)svg" },
        { "pencil", R"svg(<path d="m14.7 5.3 4 4M4 20l4.6-1 11-11a2.8 2.8 0 0 0-4-4l-11 11L4 20Z"/>)svg" },
        { "close", R"svg(<path d="m6 6 12 12"/><path d="m18 6-12 12"/>)svg" },
        { "more", R"svg(<circle cx="5" cy="12" r="1"/><circle cx="12" cy="12" r="1"/><circle cx="19" cy="12" r="1"/>)svg" },
        { "file", R"svg(<path d="M14 3H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V8z"/><path d="M14 3v5h5"/><path d="M9 13h6"/><path d="M9 17h4"/>)svg" },
        { "copy", R"svg(<path d="M9 8h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H9a2 2 0 0 1-2-2v-8a2 2 0 0 1 2-2z"/><path d="M5 16H4a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h10a2 2 0 0 1 2 2v1"/>)svg" },
        { "settings", R"svg(<path d="M4 6h16M4 12h16M4 18h16M8 4v4m8 2v4m-6 2v4"/>)svg" },
    };
    const QString path = paths.value(name);
    if (path.isEmpty())
        return {};

    auto render = [&path](const QColor &stroke) {
        const auto markup = QStringLiteral(R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="%1" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round">%2</svg>)svg")
            .arg(stroke.name(), path);
        QSvgRenderer svg(markup.toUtf8());
        QPixmap pixmap(36, 36);
        pixmap.fill(Qt::transparent);
        {
            QPainter painter(&pixmap);
            painter.setOpacity(stroke.alphaF());
            svg.render(&painter);
        }
        pixmap.setDevicePixelRatio(2);
        return pixmap;
    };
    QIcon result(render(color));
    QColor disabled = color;
    disabled.setAlpha(100);
    result.addPixmap(render(disabled), QIcon::Disabled);
    return result;
}
