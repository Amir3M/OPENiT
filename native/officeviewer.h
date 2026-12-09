#pragma once

#include <QList>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QWidget>

bool isOfficeDocumentSuffix(const QString &suffix);
QString officeDocumentPatterns();

class QLabel;
class QAction;
class QLineEdit;
class QPlainTextEdit;
class QTableView;
class QTabWidget;
class PdfViewer;
struct OfficeSheet;

class OfficeViewer final : public QWidget
{
public:
    explicit OfficeViewer(const QString &path, QString *error, QWidget *parent = nullptr,
                          const QJsonObject &draft = {});
    ~OfficeViewer() override;
    void focusSearch();
    bool confirmClose();
    QJsonObject recoveryDraft() const;
    QList<QAction *> toolbarActions() const;
    bool hasEditableWorkbook() const;
    quint64 workbookRevision() const { return workbookRevision_; }
    QString workbookContext() const;
    bool applyWorkbookOperations(const QString &json, QString *error);
    static bool createWorkbookFromOperations(const QString &json, const QString &destination, QString *error);

protected:
    void changeEvent(QEvent *event) override;

private:
    class ConversionProcess;

    void addTextPage(const QString &plainText);
    void addSheetView(OfficeSheet sheet);
    void createTools();
    void updateTools();
    void addSheet();
    void addRowsOrColumns(bool rows);
    void applyCellInput();
    void markWorkbookDirty();
    QTableView *activeSheet() const;
    void replaceWordText();
    bool saveOfficeCopy();
    bool exportText();
    void findText();
    void startPreview(const QString &executable, const QString &path);
    void finishPreview();
    void stopConversion();
    QList<OfficeSheet> workbookSheets() const;

    QTemporaryDir temporary_;
    QString path_;
    ConversionProcess *process_ = nullptr;
    QLabel *status_ = nullptr;
    PdfViewer *preview_ = nullptr;
    QTabWidget *pages_ = nullptr;
    QPlainTextEdit *wordText_ = nullptr;
    QLineEdit *find_ = nullptr;
    QWidget *previewPage_ = nullptr;
    QTabWidget *sheets_ = nullptr;
    QLineEdit *cellInput_ = nullptr;
    QLabel *cellAddress_ = nullptr;
    QList<QAction *> commands_;
    QList<QAction *> editorCommands_;
    QAction *undoText_ = nullptr;
    QAction *redoText_ = nullptr;
    QAction *copyCell_ = nullptr;
    bool workbookDirty_ = false;
    quint64 workbookRevision_ = 0;
};
