#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

enum class MarkdownEncoding {
    Auto,
    Utf8,
    Utf16LE,
    Utf16BE,
    Utf32LE,
    Utf32BE,
    Windows1252,
    Windows1256,
};

enum class MarkdownLineEnding { Lf, CrLf, Cr };

class MarkdownDocument {
public:
    bool load(const QString &path, QString *error, MarkdownEncoding encoding = MarkdownEncoding::Auto);
    bool save(const QString &path, const QString &source, QString *error);

    const QString &path() const { return m_path; }
    const QString &source() const { return m_source; }
    const QByteArray &revision() const { return m_revision; }
    QString encodingName() const;
    QString lineEndingName() const;

private:
    QString m_path;
    QString m_resolvedPath;
    QString m_source;
    QByteArray m_revision;
    QByteArray m_bom;
    MarkdownEncoding m_encoding = MarkdownEncoding::Utf8;
    QList<MarkdownLineEnding> m_endings;
};

struct MarkdownTask {
    qsizetype offset; // UTF-16 position of the state character in the source marker
    int line; // zero-based source line
    bool checked;
    QString label;
};

// Positions refer to LF-normalized Markdown source.
QList<MarkdownTask> markdownTasks(const QString &source);
QString documentLanguage(QStringView text);
QString markdownCodeSpan(QStringView text, int minimumDelimiter = 1);
