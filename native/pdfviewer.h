#pragma once

#include <QWidget>

#include "pdfannotations.h"

class QLabel;
class QLineEdit;
class QPdfSearchModel;
class QPdfView;
class QPdfDocument;

QString pdfArticleText(QPdfDocument *document, qsizetype maxChars, bool *truncated = nullptr);

class PdfViewer final : public QWidget
{
public:
    explicit PdfViewer(const QString &path, QString *error, QWidget *parent = nullptr,
                       bool enableAnnotations = true);
    void focusSearch();
    QString articleTextForAssistant(qsizetype maxChars, bool *truncated = nullptr) const;

private:
    void moveSearchResult(int direction);
    void updateSearchStatus();
    void addAnnotation(PdfAnnotation::Kind kind);

    QPdfView *view_ = nullptr;
    QPdfSearchModel *searchModel_ = nullptr;
    QLineEdit *search_ = nullptr;
    QLabel *matches_ = nullptr;
    QString source_;
    QString annotationTool_;
    qint64 sourceSize_ = 0;
    qint64 sourceModified_ = 0;
};
