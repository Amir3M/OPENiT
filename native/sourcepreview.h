#pragma once

#include <QPointer>
#include <QStringList>
#include <QWidget>

class QLabel;
class QPlainTextEdit;
class QStackedWidget;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

class SourcePreview final : public QWidget
{
    Q_OBJECT
public:
    explicit SourcePreview(QPlainTextEdit *sourceEditor, QWidget *parent = nullptr);
    ~SourcePreview() override;

    void setFileType(const QString &suffix);
    void setFormatOverride(const QString &format);
    void setTabWidth(int spaces);
    void setEditingEnabled(bool enabled);
    QString effectiveFormat() const;
    static QStringList availableSyntaxLanguages();
    bool usesBundledSyntax() const;
    bool find(const QString &term, bool backwards = false);
    void clearFind();

signals:
    void formatChanged();

protected:
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    class CodeView;
    class Highlighter;

    void refresh();
    void updateSyntaxPalette();
    void changeValue(QTreeWidgetItem *item, int column);
    void editRawJson(QTreeWidgetItem *item);
    void replaceRange(int position, int length, const QString &replacement);
    void navigateTo(QTreeWidgetItem *item);
    void updateVisiblePage();

    QPointer<QPlainTextEdit> source_;
    CodeView *code_;
    Highlighter *highlighter_;
    QLabel *path_;
    QLabel *status_;
    QTreeWidget *tree_;
    QStackedWidget *view_;
    QToolButton *structure_;
    QTimer *refreshTimer_;
    QString suffix_;
    QString formatOverride_;
    QString effectiveFormat_;
    QString sourceSnapshot_;
    int sourceRevision_ = -1;
    bool editingEnabled_ = false;
    bool hasStructure_ = false;
};
