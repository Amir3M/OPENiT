#include "officeviewer.h"

#include "documenttoolbar.h"
#include "officepackage.h"
#include "officewriter.h"
#include "pdfviewer.h"
#include "toolbaricons.h"

#include <QAbstractTableModel>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QKeySequence>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QSaveFile>
#include <QSet>
#include <QShortcut>
#include <QStandardPaths>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTextDocument>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
#include <signal.h>
#endif

namespace {
const QStringList wordExtensions = { "docx", "docm", "dotx", "dotm", "doc", "odt", "rtf" };
const QStringList sheetExtensions = { "xlsx", "xlsm", "xltx", "xltm", "xls", "xlsb", "ods" };

bool nativeTextFormat(const QString &suffix)
{
    static const QStringList xml = { "docx", "docm", "dotx", "dotm", "xlsx", "xlsm", "xltx", "xltm" };
    return xml.contains(suffix);
}

bool readOfficeDraft(const QJsonObject &draft, bool spreadsheet, OfficeTextContent &content)
{
    if (!spreadsheet) {
        const auto text = draft.value("text");
        content.text = text.toString();
        return text.isString();
    }
    const auto sheets = draft.value("sheets").toArray();
    if (sheets.isEmpty())
        return false;
    for (const auto &entry : sheets) {
        const auto sheet = entry.toObject();
        OfficeSheet recovered;
        recovered.name = sheet.value("name").toString();
        recovered.rows = sheet.value("rows").toInt(-1);
        recovered.columns = sheet.value("columns").toInt(-1);
        const auto cells = sheet.value("cells");
        if (!cells.isArray() || cells.toArray().size() > officeMaxCells
            || recovered.rows < 0 || recovered.rows > officeMaxRows
            || recovered.columns < 0 || recovered.columns > officeMaxColumns)
            return false;
        for (const auto &value : cells.toArray()) {
            const auto cell = value.toArray();
            if (cell.size() != 7)
                return false;
            const int row = cell.at(0).toInt(-1);
            const int column = cell.at(1).toInt(-1);
            const int type = cell.at(5).toInt(-1);
            if (row < 0 || row >= recovered.rows || column < 0 || column >= recovered.columns
                || type < 0 || type > int(OfficeCellType::Error))
                return false;
            recovered.cells.insert(officeCellKey(row, column), {cell.at(2).toString(), cell.at(3).toString(),
                cell.at(4).toBool(), OfficeCellType(type), cell.at(6).toBool()});
        }
        content.sheets.append(std::move(recovered));
    }
    return true;
}

QString quotedTsv(QString value)
{
    if (!value.contains(u'\t') && !value.contains(u'\n') && !value.contains(u'\r') && !value.contains(u'"'))
        return value;
    value.replace(u'"', QStringLiteral("\"\""));
    return u'"' + value + u'"';
}

bool sameFile(const QFileInfo &first, const QFileInfo &second)
{
    const auto fullPath = [](const QFileInfo &file) {
        const auto canonical = file.canonicalFilePath();
        return canonical.isEmpty() ? file.absoluteFilePath() : canonical;
    };
#ifdef Q_OS_WIN
    return fullPath(first).compare(fullPath(second), Qt::CaseInsensitive) == 0;
#else
    return fullPath(first) == fullPath(second);
#endif
}

class OfficeViews final : public QTabWidget {
public:
    explicit OfficeViews(QWidget *parent) : QTabWidget(parent)
    {
        tabBar()->setExpanding(false);
        tabBar()->setMinimumHeight(38);
    }

    void setDocumentTools(DocumentToolbar *toolbar)
    {
        tools = toolbar;
        placeTools();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QTabWidget::resizeEvent(event);
        placeTools();
    }

    bool event(QEvent *event) override
    {
        const bool handled = QTabWidget::event(event);
        if (event->type() == QEvent::Show || event->type() == QEvent::LayoutRequest
            || event->type() == QEvent::LayoutDirectionChange || event->type() == QEvent::FontChange
            || event->type() == QEvent::StyleChange)
            placeTools();
        return handled;
    }

private:
    void placeTools()
    {
        if (!tools)
            return;
        const QRect tabs = tabBar()->geometry();
        const int top = tabs.y() + qMax(0, (tabs.height() - tools->height()) / 2);
        const bool rtl = layoutDirection() == Qt::RightToLeft;
        const int start = rtl ? 3 : tabs.right() + 5;
        const int end = rtl ? tabs.left() - 4 : width() - 3;
        tools->setVisible(end - start >= tools->minimumSizeHint().width());
        tools->setGeometry(start, top, qMax(0, end - start), tools->height());
        tools->raise();
    }

    DocumentToolbar *tools = nullptr;
};

bool parseCellAddress(const QString &address, int *row, int *column)
{
    static const QRegularExpression cell(QStringLiteral(R"(^([A-Za-z]{1,3})([1-9][0-9]{0,6})$)"));
    const auto match = cell.match(address);
    if (!match.hasMatch())
        return false;
    int number = 0;
    for (QChar letter : match.captured(1).toUpper())
        number = number * 26 + letter.unicode() - u'A' + 1;
    *column = number - 1;
    *row = match.captured(2).toInt() - 1;
    return *column < officeMaxColumns && *row < officeMaxRows;
}

bool safeGeneratedFormula(const QString &formula)
{
    static const QRegularExpression token(QStringLiteral(
        R"rx(("(?:[^"\r\n]|"")*")|(\$?[A-Za-z]{1,3}\$[0-9]+|\$[A-Za-z]{1,3}[0-9]+|[A-Za-z_][A-Za-z0-9_.]*)|(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?|([+*/^&%:,()=<>-]))rx"));
    static const QSet<QString> functions = { "ABS", "AND", "AVERAGE", "AVERAGEIF", "AVERAGEIFS", "CEILING",
        "CONCAT", "CONCATENATE", "COUNT", "COUNTA", "COUNTBLANK", "COUNTIF", "COUNTIFS", "DATE", "DAY",
        "EXACT", "FIND", "FLOOR", "HLOOKUP", "IF", "IFERROR", "INDEX", "INT", "LEFT", "LEN", "LOG10",
        "LOWER", "MATCH", "MAX", "MEDIAN", "MID", "MIN", "MOD", "MONTH", "NOT", "OR", "POWER", "PRODUCT",
        "RIGHT", "ROUND", "ROUNDDOWN", "ROUNDUP", "SEARCH", "SQRT", "SUBSTITUTE", "SUM", "SUMIF", "SUMIFS",
        "TEXT", "TODAY", "TRIM", "UPPER", "VALUE", "VLOOKUP", "YEAR" };
    if (formula.isEmpty() || formula.size() > 8192)
        return false;
    int depth = 0;
    qsizetype offset = 0;
    while (offset < formula.size()) {
        if (formula.at(offset).isSpace()) {
            ++offset;
            continue;
        }
        const auto match = token.match(formula, offset, QRegularExpression::NormalMatch,
                                       QRegularExpression::AnchorAtOffsetMatchOption);
        if (!match.hasMatch())
            return false;
        offset = match.capturedEnd();
        const auto word = match.captured(2).toUpper();
        if (!word.isEmpty()) {
            qsizetype next = offset;
            while (next < formula.size() && formula.at(next).isSpace())
                ++next;
            if (next < formula.size() && formula.at(next) == u'(') {
                if (!functions.contains(word))
                    return false;
            } else if (word != "TRUE" && word != "FALSE") {
                int row = 0;
                int column = 0;
                if (!parseCellAddress(QString(word).remove(u'$'), &row, &column))
                    return false;
            }
        }
        const auto symbol = match.capturedView(3);
        if (symbol == u"(") {
            if (++depth > 64)
                return false;
        } else if (symbol == u")" && --depth < 0) {
            return false;
        }
    }
    return depth == 0;
}

bool validCellText(const QString &text)
{
    if (text.size() > 32767 || !text.isValidUtf16())
        return false;
    for (const QChar ch : text) {
        if ((ch.unicode() < 32 && ch != u'\n' && ch != u'\r' && ch != u'\t')
            || ch.unicode() == 0xfffe || ch.unicode() == 0xffff)
            return false;
    }
    return true;
}

bool generatedCell(const QJsonObject &operation, OfficeCell *result)
{
    if (operation.contains("formula")) {
        if (operation.contains("value") || !operation.value("formula").isString())
            return false;
        const QString input = operation.value("formula").toString().trimmed();
        if (!input.startsWith(u'='))
            return false;
        result->formula = input.sliced(1).trimmed();
        result->calculated = true;
        return validCellText(result->formula) && safeGeneratedFormula(result->formula);
    }
    const auto value = operation.value("value");
    if (value.isString()) {
        result->text = value.toString();
        return validCellText(result->text);
    }
    if (value.isBool()) {
        result->text = value.toBool() ? QStringLiteral("TRUE") : QStringLiteral("FALSE");
        result->type = OfficeCellType::Boolean;
        return true;
    }
    if (value.isDouble() && std::isfinite(value.toDouble())) {
        result->text = QString::number(value.toDouble(), 'g', 15);
        result->type = OfficeCellType::Number;
        return true;
    }
    return value.isNull();
}

bool stageWorkbookOperations(QString json, QList<OfficeSheet> &workbook, QSet<int> *changedSheets, QString *error)
{
    const auto invalid = [error](const QString &detail) {
        if (error)
            *error = detail;
        return false;
    };
    json = json.trimmed();
    if ((json.startsWith("```json\n", Qt::CaseInsensitive) || json.startsWith("```\n")) && json.endsWith("\n```"))
        json = json.mid(json.indexOf(u'\n') + 1, json.size() - json.indexOf(u'\n') - 5);
    if (json.size() > 4 * 1024 * 1024)
        return invalid(QObject::tr("The workbook proposal is too large."));
    const auto document = QJsonDocument::fromJson(json.toUtf8());
    const auto object = document.object();
    const auto operations = object.value("operations").toArray();
    if (!document.isObject() || object.size() != 1 || operations.isEmpty() || operations.size() > 10000)
        return invalid(QObject::tr("The response does not contain a valid workbook proposal."));

    QHash<QString, int> byName;
    qsizetype totalCells = 0;
    for (int index = 0; index < workbook.size(); ++index) {
        byName.insert(workbook.at(index).name.toCaseFolded(), index);
        totalCells += workbook.at(index).cells.size();
    }
    for (qsizetype index = 0; index < operations.size(); ++index) {
        const auto operation = operations.at(index).toObject();
        const QString kind = operation.value("op").toString();
        const QString name = operation.value("sheet").toString();
        const QString keyName = name.toCaseFolded();
        const auto failOperation = [&](const QString &detail) {
            return invalid(QObject::tr("Workbook operation %1: %2").arg(index + 1).arg(detail));
        };
        if (kind == "add_sheet") {
            if (operation.size() != 2 || !validOfficeSheetName(name) || byName.contains(keyName)
                || workbook.size() >= 1024)
                return failOperation(QObject::tr("Choose a valid, unique worksheet name."));
            byName.insert(keyName, static_cast<int>(workbook.size()));
            OfficeSheet sheet;
            sheet.name = name;
            workbook.append(std::move(sheet));
            continue;
        }
        const int sheetIndex = byName.value(keyName, -1);
        if (sheetIndex < 0)
            return failOperation(QObject::tr("The worksheet was not found."));
        auto &sheet = workbook[sheetIndex];
        if (kind == "append_rows" || kind == "append_columns") {
            const auto count = operation.value("count").toInt();
            const bool rows = kind == "append_rows";
            auto &dimension = rows ? sheet.rows : sheet.columns;
            if (operation.size() != 3 || count <= 0 || count > (rows ? officeMaxRows : officeMaxColumns) - dimension)
                return failOperation(QObject::tr("The row or column count is outside Excel's limits."));
            dimension += count;
            if (rows)
                sheet.columns = qMax(1, sheet.columns);
            else
                sheet.rows = qMax(1, sheet.rows);
        } else if (kind == "set_cell") {
            int row = 0;
            int column = 0;
            OfficeCell cell;
            if (operation.size() != 4 || !parseCellAddress(operation.value("cell").toString(), &row, &column)
                || !generatedCell(operation, &cell))
                return failOperation(QObject::tr("The cell address, value or formula is unsupported."));
            const auto key = officeCellKey(row, column);
            const auto current = sheet.cells.constFind(key);
            if (current != sheet.cells.cend() && current->complexFormula)
                return failOperation(QObject::tr("A shared or array formula cannot be overwritten by this proposal."));
            if (operation.value("value").isNull()) {
                if (sheet.cells.remove(key))
                    --totalCells;
            } else {
                if (current == sheet.cells.cend() && ++totalCells > officeMaxCells)
                    return failOperation(QObject::tr("The workbook exceeds its supported cell count."));
                sheet.cells.insert(key, std::move(cell));
                sheet.rows = qMax(sheet.rows, row + 1);
                sheet.columns = qMax(sheet.columns, column + 1);
            }
        } else {
            return failOperation(QObject::tr("The operation type is unsupported."));
        }
        if (changedSheets)
            changedSheets->insert(sheetIndex);
    }
    if (error)
        error->clear();
    return true;
}

class SheetModel final : public QAbstractTableModel
{
public:
    explicit SheetModel(OfficeSheet sheet, QObject *parent)
        : QAbstractTableModel(parent), sheet_(std::move(sheet)),
          rows_(qMax(25, sheet_.rows)), columns_(qMax(8, sheet_.columns))
    {}

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : rows_; }
    int columnCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : columns_; }

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid())
            return {};
        const auto it = sheet_.cells.constFind(officeCellKey(index.row(), index.column()));
        if (it == sheet_.cells.cend())
            return {};
        if (role == Qt::DisplayRole)
            return displayValue(*it);
        if (role == Qt::EditRole)
            return it->formula.isEmpty() ? it->text : u'=' + it->formula;
        if (role == Qt::ToolTipRole)
            return it->formula.isEmpty() ? it->text : u'=' + it->formula;
        return {};
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if (role != Qt::DisplayRole)
            return {};
        return orientation == Qt::Horizontal ? QVariant(officeColumnName(section)) : QVariant(section + 1);
    }

    Qt::ItemFlags flags(const QModelIndex &index) const override
    {
        const auto base = QAbstractTableModel::flags(index);
        const auto it = sheet_.cells.constFind(officeCellKey(index.row(), index.column()));
        return index.isValid() && (it == sheet_.cells.cend() || !it->calculated) ? base | Qt::ItemIsEditable : base;
    }

    bool setData(const QModelIndex &index, const QVariant &value, int role) override
    {
        if (role != Qt::EditRole || !flags(index).testFlag(Qt::ItemIsEditable))
            return false;
        return setCellInput(index, value.toString(), false);
    }

    bool setCellInput(const QModelIndex &index, const QString &text, bool allowFormula = true)
    {
        static const QRegularExpression numeric(QStringLiteral(R"(^[+-]?(?:0|[1-9]\d*)(?:\.\d+)?(?:[eE][+-]?\d+)?$)"));
        if (!index.isValid() || index.model() != this || text.size() > 32767)
            return false;
        OfficeCell cell;
        if (allowFormula && text.startsWith(u'=')) {
            cell.formula = text.sliced(1).trimmed();
            if (cell.formula.isEmpty() || cell.formula.size() > 8192)
                return false;
            cell.calculated = true;
        } else {
            cell.text = text;
            bool number = false;
            const auto value = text.toDouble(&number);
            if (number && std::isfinite(value) && numeric.match(text).hasMatch())
                cell.type = OfficeCellType::Number;
        }
        const auto key = officeCellKey(index.row(), index.column());
        const auto current = sheet_.cells.constFind(key);
        if (current != sheet_.cells.cend() && current->text == cell.text && current->formula == cell.formula
            && current->calculated == cell.calculated && !current->complexFormula)
            return true;
        if (text.isEmpty()) {
            if (!sheet_.cells.remove(key))
                return true;
        } else {
            if (current == sheet_.cells.cend() && sheet_.cells.size() >= officeMaxCells)
                return false;
            sheet_.cells.insert(key, std::move(cell));
            sheet_.rows = qMax(sheet_.rows, index.row() + 1);
            sheet_.columns = qMax(sheet_.columns, index.column() + 1);
        }
        emit dataChanged(index, index, {Qt::DisplayRole, Qt::EditRole, Qt::ToolTipRole});
        if (changed)
            changed();
        return true;
    }

    int appendDimension(bool row)
    {
        auto &used = row ? sheet_.rows : sheet_.columns;
        auto &visible = row ? rows_ : columns_;
        if (used >= (row ? officeMaxRows : officeMaxColumns))
            return -1;
        const int added = used++;
        if (row)
            sheet_.columns = qMax(1, sheet_.columns);
        else
            sheet_.rows = qMax(1, sheet_.rows);
        if (added >= visible) {
            if (row)
                beginInsertRows({}, visible, visible);
            else
                beginInsertColumns({}, visible, visible);
            ++visible;
            if (row)
                endInsertRows();
            else
                endInsertColumns();
        }
        if (changed)
            changed();
        return added;
    }

    void invalidateFormulaResults()
    {
        if (showCachedResults_) {
            showCachedResults_ = false;
            emit dataChanged(index(0, 0), index(rows_ - 1, columns_ - 1), {Qt::DisplayRole});
        }
    }

    const OfficeSheet &sheet() const { return sheet_; }

    void replaceSheet(OfficeSheet sheet)
    {
        beginResetModel();
        sheet_ = std::move(sheet);
        rows_ = qMax(25, sheet_.rows);
        columns_ = qMax(8, sheet_.columns);
        showCachedResults_ = false;
        endResetModel();
    }

    std::function<void()> changed;

    QModelIndex nextMatch(const QString &query, const QModelIndex &after) const
    {
        const auto start = after.isValid() ? officeCellKey(after.row(), after.column()) : 0;
        const auto none = std::numeric_limits<quint64>::max();
        quint64 following = none;
        quint64 first = none;
        for (auto cell = sheet_.cells.cbegin(); cell != sheet_.cells.cend(); ++cell) {
            if (!cell->text.contains(query, Qt::CaseInsensitive) && !cell->formula.contains(query, Qt::CaseInsensitive))
                continue;
            first = qMin(first, cell.key());
            if (cell.key() > start)
                following = qMin(following, cell.key());
        }
        const auto key = !after.isValid() || following == none ? first : following;
        return key == none ? QModelIndex() : index(int(key >> 32), int(quint32(key)));
    }

    bool writeTsv(QIODevice &output) const
    {
        for (int row = 0; row < sheet_.rows; ++row) {
            QByteArray line;
            for (int column = 0; column < sheet_.columns; ++column) {
                if (column)
                    line += '\t';
                const auto cell = sheet_.cells.constFind(officeCellKey(row, column));
                if (cell != sheet_.cells.cend())
                    line += quotedTsv(displayValue(*cell)).toUtf8();
            }
            line += '\n';
            if (output.write(line) != line.size())
                return false;
        }
        return true;
    }

    bool fitsTextExport() const { return qint64(sheet_.rows) * sheet_.columns <= 2'000'000; }
private:
    QString displayValue(const OfficeCell &cell) const
    {
        if (cell.calculated && !cell.formula.isEmpty() && (!showCachedResults_ || cell.text.isEmpty()))
            return u'=' + cell.formula;
        return cell.text;
    }

    OfficeSheet sheet_;
    int rows_;
    int columns_;
    bool showCachedResults_ = true;
};

QString officeExecutable()
{
    const QString configured = qEnvironmentVariable("OPENIT_SOFFICE");
    if (!configured.isEmpty()) {
        const QFileInfo program(configured);
        return program.isAbsolute() && program.isFile() && program.isExecutable()
            ? program.absoluteFilePath() : QString();
    }
#ifdef Q_OS_WIN
    for (const char *variable : {"ProgramW6432", "ProgramFiles", "ProgramFiles(x86)"}) {
        const QString root = qEnvironmentVariable(variable);
        if (root.isEmpty())
            continue;
        const QString path = QDir(root).filePath(QStringLiteral("LibreOffice/program/soffice.com"));
        if (QFileInfo(path).isExecutable())
            return path;
    }
    return QStandardPaths::findExecutable(QStringLiteral("soffice.com"));
#else
    return QStandardPaths::findExecutable(QStringLiteral("soffice"));
#endif
}

bool configurePreviewProfile(const QString &path)
{
    const QString userDirectory = QDir(path).filePath(QStringLiteral("user"));
    if (!QDir().mkpath(userDirectory))
        return false;
    QFile settings(QDir(userDirectory).filePath(QStringLiteral("registrymodifications.xcu")));
    const QByteArray configuration = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<oor:items xmlns:oor="http://openoffice.org/2001/registry">
  <item oor:path="/org.openoffice.Office.Common/Security/Scripting">
    <prop oor:name="DisableMacrosExecution" oor:op="fuse"><value>true</value></prop>
    <prop oor:name="BlockUntrustedRefererLinks" oor:op="fuse"><value>true</value></prop>
  </item>
  <item oor:path="/org.openoffice.Office.Calc/Content/Update">
    <prop oor:name="Link" oor:op="fuse"><value>1</value></prop>
  </item>
  <item oor:path="/org.openoffice.Office.Writer/Content/Update">
    <prop oor:name="Link" oor:op="fuse"><value>1</value></prop>
  </item>
</oor:items>)xml";
    return settings.open(QIODevice::WriteOnly) && settings.write(configuration) == configuration.size() &&
           settings.flush();
}

} // namespace

bool isOfficeDocumentSuffix(const QString &suffix)
{
    const QString key = suffix.toLower();
    return wordExtensions.contains(key) || sheetExtensions.contains(key);
}

QString officeDocumentPatterns()
{
    QStringList patterns;
    for (const QString &format : wordExtensions + sheetExtensions)
        patterns.append(QStringLiteral("*.") + format);
    return patterns.join(u' ');
}

class OfficeViewer::ConversionProcess final : public QProcess
{
public:
    explicit ConversionProcess(QObject *parent) : QProcess(parent)
    {
#ifdef Q_OS_WIN
        job_ = CreateJobObjectW(nullptr, nullptr);
        if (!job_)
            return;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
            CloseHandle(job_);
            job_ = nullptr;
            return;
        }
        connect(this, &QProcess::started, this, [this] {
            const HANDLE process = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE,
                                               static_cast<DWORD>(processId()));
            if (process) {
                AssignProcessToJobObject(job_, process);
                CloseHandle(process);
            }
        });
#elif QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
#endif
    }

    ~ConversionProcess() override
    {
#ifdef Q_OS_WIN
        if (job_)
            CloseHandle(job_);
#endif
    }

    void cancel()
    {
        if (state() == QProcess::NotRunning)
            return;
#ifdef Q_OS_WIN
        if (job_)
            TerminateJobObject(job_, 1);
#elif QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        if (processId() > 0)
            ::kill(-static_cast<pid_t>(processId()), SIGKILL);
#endif
        kill();
        waitForFinished(1000);
    }

private:
#ifdef Q_OS_WIN
    HANDLE job_ = nullptr;
#endif
};

OfficeViewer::OfficeViewer(const QString &path, QString *error, QWidget *parent, const QJsonObject &draft)
    : QWidget(parent), path_(path)
{
    if (error)
        error->clear();
    const QFileInfo source(path);
    if (draft.isEmpty() && !source.isFile()) {
        if (error)
            *error = tr("The Office file could not be opened.");
        return;
    }
    const QString extension = source.suffix().toLower();
    const QString executable = source.isFile() && temporary_.isValid() ? officeExecutable() : QString();
    OfficeTextContent content;
    QString nativeError;
    const bool spreadsheet = sheetExtensions.contains(extension);
    const bool recovering = !draft.isEmpty();
    const bool native = recovering ? readOfficeDraft(draft, spreadsheet, content)
        : nativeTextFormat(extension) && readOfficeText(path, spreadsheet, &content, &nativeError);
    if (recovering && !native) {
        if (error)
            *error = tr("The Office draft could not be recovered.");
        return;
    }
    if (!native && executable.isEmpty()) {
        if (error)
            *error = nativeError.isEmpty() ? tr("This Office format requires LibreOffice for page preview.") : nativeError;
        return;
    }

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *views = new OfficeViews(this);
    pages_ = views;
    pages_->setObjectName("officeViews");
    layout->addWidget(pages_);
    if (native) {
        addTextPage(content.text);
        for (auto &sheet : content.sheets)
            addSheetView(std::move(sheet));
        if (recovering) {
            workbookDirty_ = spreadsheet;
            if (wordText_)
                wordText_->document()->setModified(true);
        }
    }
    if (!executable.isEmpty()) {
        previewPage_ = new QWidget(pages_);
        auto *previewLayout = new QVBoxLayout(previewPage_);
        previewLayout->setContentsMargins(0, 0, 0, 0);
        status_ = new QLabel(tr("Preparing page preview…"), previewPage_);
        status_->setAlignment(Qt::AlignCenter);
        status_->setWordWrap(true);
        previewLayout->addWidget(status_, 1);
        const int previewIndex = pages_->addTab(previewPage_, tr("Page preview"));
        if (native) {
            connect(pages_, &QTabWidget::currentChanged, previewPage_, [this, previewIndex, executable](int index) {
                if (index == previewIndex && !previewPage_->property("started").toBool()) {
                    previewPage_->setProperty("started", true);
                    startPreview(executable, path_);
                }
            });
        } else {
            QTimer::singleShot(0, this, [this, executable] { startPreview(executable, path_); });
        }
    }
    createTools();
    auto *tools = new DocumentToolbar(pages_, true);
    tools->setObjectName("officeDocumentTools");
    tools->setProperty("workbookTools", sheetExtensions.contains(extension));
    tools->setAccessibleName(tr("Office document tools"));
    tools->setCompact(true);
    for (auto *command : std::as_const(commands_))
        tools->addCommand(command, true);
    views->setDocumentTools(tools);
    connect(pages_, &QTabWidget::currentChanged, this, &OfficeViewer::updateTools);
    updateTools();
}

OfficeViewer::~OfficeViewer()
{
    stopConversion();
    delete preview_;
}

void OfficeViewer::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() != QEvent::PaletteChange)
        return;
    for (auto *command : std::as_const(commands_))
        command->setIcon(toolbarIcon(command->property("toolbarIcon").toString(), palette().color(QPalette::Text)));
}

void OfficeViewer::focusSearch()
{
    if (pages_ && pages_->currentWidget() == previewPage_ && preview_) {
        preview_->focusSearch();
    } else if (find_ && find_->isVisible()) {
        find_->setFocus();
        find_->selectAll();
    }
}

QList<QAction *> OfficeViewer::toolbarActions() const
{
    return commands_;
}

bool OfficeViewer::hasEditableWorkbook() const
{
    return sheets_ && sheets_->count() > 0;
}

QList<OfficeSheet> OfficeViewer::workbookSheets() const
{
    QList<OfficeSheet> workbook;
    if (!sheets_)
        return workbook;
    workbook.reserve(sheets_->count());
    for (int index = 0; index < sheets_->count(); ++index)
        workbook.append(static_cast<SheetModel *>(static_cast<QTableView *>(sheets_->widget(index))->model())->sheet());
    return workbook;
}

QJsonObject OfficeViewer::recoveryDraft() const
{
    if (wordText_ && wordText_->document()->isModified())
        return {{ "text", wordText_->toPlainText() }};
    if (!workbookDirty_)
        return {};

    QJsonArray sheets;
    for (const auto &sheet : workbookSheets()) {
        QJsonArray cells;
        auto addresses = sheet.cells.keys();
        std::sort(addresses.begin(), addresses.end());
        for (const auto address : addresses) {
            const auto &cell = sheet.cells[address];
            cells.append(QJsonArray{int(address >> 32), int(quint32(address)), cell.text, cell.formula,
                                    cell.calculated, int(cell.type), cell.complexFormula});
        }
        sheets.append(QJsonObject{{"name", sheet.name}, {"rows", sheet.rows}, {"columns", sheet.columns},
                                  {"cells", cells}});
    }
    return {{ "sheets", sheets }};
}

QString OfficeViewer::workbookContext() const
{
    if (!hasEditableWorkbook())
        return {};
    const auto *table = activeSheet();
    const QModelIndex selected = table->currentIndex();
    const auto workbook = workbookSheets();
    const int focusedSheet = sheets_->currentIndex();
    const QString focusAddress = selected.isValid() ? officeColumnName(selected.column()) + QString::number(selected.row() + 1)
                                                     : QString();
    QJsonArray selections;
    const auto selection = table->selectionModel()->selection();
    for (const auto &range : selection) {
        if (selections.size() >= 16)
            break;
        selections.append(officeColumnName(range.left()) + QString::number(range.top() + 1) + u':'
                          + officeColumnName(range.right()) + QString::number(range.bottom() + 1));
    }
    int budget = 500;
    QJsonArray sheets;
    for (int offset = 0; offset < workbook.size(); ++offset) {
        const int sheetIndex = (focusedSheet + offset) % workbook.size();
        const auto &sheet = workbook.at(sheetIndex);
        QJsonArray cells;
        if (budget > 0 && !sheet.cells.isEmpty()) {
            auto keys = sheet.cells.keys();
            std::sort(keys.begin(), keys.end());
            const int firstRow = sheetIndex == focusedSheet && selected.isValid() ? qMax(0, selected.row() - 5) : 0;
            auto key = std::lower_bound(keys.cbegin(), keys.cend(), officeCellKey(firstRow, 0));
            const auto start = key == keys.cend() ? keys.cbegin() : key;
            key = start;
            const int limit = sheetIndex == focusedSheet ? 300 : 80;
            do {
                const auto &cell = sheet.cells.constFind(*key).value();
                const int row = int(*key >> 32);
                const int column = int(quint32(*key));
                const QString value = cell.text.left(320);
                QJsonObject item{ { "cell", officeColumnName(column) + QString::number(row + 1) }, { "value", value } };
                if (!cell.formula.isEmpty())
                    item.insert("formula", (u'=' + cell.formula).left(320));
                if (cell.text.size() > 320 || cell.formula.size() >= 320)
                    item.insert("truncated", true);
                cells.append(item);
                --budget;
                if (++key == keys.cend())
                    key = keys.cbegin();
            } while (key != start && budget > 0 && cells.size() < limit);
        }
        sheets.append(QJsonObject{ { "name", sheet.name }, { "rows", sheet.rows }, { "columns", sheet.columns },
            { "sampleIsPartial", cells.size() < sheet.cells.size() }, { "cells", cells } });
    }
    const QJsonObject context{ { "activeSheet", workbook.at(focusedSheet).name }, { "activeCell", focusAddress },
                              { "selectedRanges", selections }, { "sheets", sheets } };
    return QString::fromUtf8(QJsonDocument(context).toJson(QJsonDocument::Compact));
}

bool OfficeViewer::applyWorkbookOperations(const QString &json, QString *error)
{
    if (!hasEditableWorkbook()) {
        if (error)
            *error = tr("Open an editable Excel workbook first.");
        return false;
    }
    auto workbook = workbookSheets();
    QSet<int> changed;
    if (!stageWorkbookOperations(json, workbook, &changed, error))
        return false;
    const int existing = sheets_->count();
    for (int sheetIndex : std::as_const(changed)) {
        if (sheetIndex >= existing)
            continue;
        auto *table = static_cast<QTableView *>(sheets_->widget(sheetIndex));
        auto *model = static_cast<SheetModel *>(table->model());
        const auto previous = table->currentIndex();
        const int row = qMax(0, previous.row());
        const int column = qMax(0, previous.column());
        model->replaceSheet(std::move(workbook[sheetIndex]));
        const auto current = model->index(row, column);
        if (current.isValid())
            table->setCurrentIndex(current);
    }
    for (int sheetIndex = existing; sheetIndex < workbook.size(); ++sheetIndex)
        addSheetView(std::move(workbook[sheetIndex]));
    markWorkbookDirty();
    pages_->setCurrentIndex(0);
    updateTools();
    return true;
}

bool OfficeViewer::createWorkbookFromOperations(const QString &json, const QString &destination, QString *error)
{
    const QFileInfo target(destination);
    if (target.suffix().compare("xlsx", Qt::CaseInsensitive) != 0 || target.exists() || target.isSymLink()) {
        if (error)
            *error = tr("Choose a new Excel workbook file ending in .xlsx.");
        return false;
    }
    QList<OfficeSheet> workbook;
    return stageWorkbookOperations(json, workbook, nullptr, error) && writeOfficeWorkbook(destination, workbook, error);
}

void OfficeViewer::addTextPage(const QString &plainText)
{
    const bool spreadsheet = sheetExtensions.contains(QFileInfo(path_).suffix().toLower());
    auto *page = new QWidget(pages_);
    auto *column = new QVBoxLayout(page);
    column->setContentsMargins(10, 8, 10, 8);
    auto *tools = new QHBoxLayout;
    auto *notice = new QLabel(spreadsheet ? tr("Workbook copies contain values and formulas. Excel recalculates formulas.")
                                        : tr("Word copies contain the edited text."), page);
    notice->setWordWrap(true);
    tools->addWidget(notice, 1);
    find_ = new QLineEdit(page);
    find_->setObjectName("officeFind");
    find_->setAccessibleName(tr("Find text"));
    find_->setPlaceholderText(tr("Find text"));
    connect(find_, &QLineEdit::returnPressed, this, &OfficeViewer::findText);
    tools->addWidget(find_);
    column->addLayout(tools);
    if (spreadsheet) {
        auto *formulaRow = new QHBoxLayout;
        cellAddress_ = new QLabel(page);
        cellAddress_->setAlignment(Qt::AlignCenter);
        cellAddress_->setMinimumWidth(44);
        cellAddress_->setAccessibleName(tr("Cell address"));
        formulaRow->addWidget(cellAddress_);
        cellInput_ = new QLineEdit(page);
        cellInput_->setObjectName("officeCellInput");
        cellInput_->setAccessibleName(tr("Cell value or formula"));
        cellInput_->setPlaceholderText(tr("Value or formula starting with ="));
        cellInput_->setMaxLength(32767);
        connect(cellInput_, &QLineEdit::returnPressed, this, &OfficeViewer::applyCellInput);
        formulaRow->addWidget(cellInput_, 1);
        auto *apply = new QPushButton(tr("Apply"), page);
        connect(apply, &QPushButton::clicked, this, &OfficeViewer::applyCellInput);
        formulaRow->addWidget(apply);
        column->addLayout(formulaRow);
        sheets_ = new QTabWidget(page);
        sheets_->setObjectName("officeSheets");
        connect(sheets_, &QTabWidget::currentChanged, this, &OfficeViewer::updateTools);
        column->addWidget(sheets_, 1);
    } else {
        wordText_ = new QPlainTextEdit(page);
        wordText_->setObjectName("officeWordText");
        wordText_->setPlainText(plainText);
        wordText_->document()->setModified(false);
        column->addWidget(wordText_, 1);
    }
    auto *shortcut = new QShortcut(QKeySequence::Save, page);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QShortcut::activated, this, &OfficeViewer::saveOfficeCopy);
    pages_->addTab(page, spreadsheet ? tr("Sheets") : tr("Document text"));
}

void OfficeViewer::addSheetView(OfficeSheet sheet)
{
    auto *table = new QTableView(sheets_);
    table->setObjectName("officeSheet");
    const QString name = sheet.name;
    auto *model = new SheetModel(std::move(sheet), table);
    model->changed = [this] { markWorkbookDirty(); };
    table->setModel(model);
    table->setWordWrap(false);
    table->horizontalHeader()->setDefaultSectionSize(120);
    table->verticalHeader()->setDefaultSectionSize(24);
    table->setSortingEnabled(false);
    table->setCurrentIndex(model->index(0, 0));
    connect(table->selectionModel(), &QItemSelectionModel::currentChanged, this, [this, table] {
        if (table == activeSheet())
            updateTools();
    });
    sheets_->addTab(table, name);
}

void OfficeViewer::createTools()
{
    const auto action = [this](const QString &name, const QString &icon, auto slot, bool editorOnly = true) {
        auto *item = new QAction(name, this);
        item->setProperty("toolbarIcon", icon);
        item->setIcon(toolbarIcon(icon, palette().color(QPalette::Text)));
        connect(item, &QAction::triggered, this, slot);
        commands_.append(item);
        if (editorOnly)
            editorCommands_.append(item);
        return item;
    };
    if (sheets_ || wordText_) {
        action(sheets_ ? tr("Save workbook copy…") : tr("Save Word copy…"), "save",
               &OfficeViewer::saveOfficeCopy)->setObjectName("officeSaveCopy");
    }
    if (sheets_) {
        action(tr("Add row"), "addRow", [this] { addRowsOrColumns(true); })->setObjectName("officeAddRow");
        action(tr("Add column"), "addColumn", [this] { addRowsOrColumns(false); })->setObjectName("officeAddColumn");
        action(tr("New sheet…"), "saveAs", &OfficeViewer::addSheet)->setObjectName("officeAddSheet");
        action(tr("Formula"), "formula", [this] {
            if (const auto *table = activeSheet(); table && table->currentIndex().isValid()) {
                if (!cellInput_->text().startsWith(u'='))
                    cellInput_->setText(QStringLiteral("="));
                cellInput_->setFocus();
                cellInput_->setCursorPosition(cellInput_->text().size());
            }
        })->setObjectName("officeFormula");
        copyCell_ = action(tr("Copy cell"), "copy", [this] {
            if (const auto *table = activeSheet())
                QApplication::clipboard()->setText(table->currentIndex().data(Qt::EditRole).toString());
        });
    } else if (wordText_) {
        undoText_ = action(tr("Undo"), "undo", [this] { wordText_->undo(); });
        redoText_ = action(tr("Redo"), "redo", [this] { wordText_->redo(); });
        connect(wordText_, &QPlainTextEdit::undoAvailable, this, &OfficeViewer::updateTools);
        connect(wordText_, &QPlainTextEdit::redoAvailable, this, &OfficeViewer::updateTools);
        action(tr("Replace text…"), "replace", &OfficeViewer::replaceWordText);
        auto *wrap = action(tr("Wrap text"), "wrap", [this](bool on) {
            wordText_->setLineWrapMode(on ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        });
        wrap->setCheckable(true);
        wrap->setChecked(true);
    }
    auto *find = action(tr("Find"), "search", &OfficeViewer::focusSearch, false);
    find->setObjectName("officeFindAction");
    if (sheets_ || wordText_)
        action(tr("Export text copy…"), "export", &OfficeViewer::exportText)->setObjectName("officeExportText");
    if (previewPage_ && (sheets_ || wordText_)) {
        auto *layout = action(tr("Page preview"), "eye", [this](bool on) {
            pages_->setCurrentWidget(on ? previewPage_ : pages_->widget(0));
        }, false);
        layout->setCheckable(true);
        connect(pages_, &QTabWidget::currentChanged, layout, [this, layout] {
            layout->setChecked(pages_->currentWidget() == previewPage_);
        });
    }
}

void OfficeViewer::updateTools()
{
    const bool editing = pages_->currentWidget() != previewPage_;
    for (auto *command : editorCommands_)
        command->setEnabled(editing);
    if (undoText_) {
        undoText_->setEnabled(editing && wordText_->document()->isUndoAvailable());
        redoText_->setEnabled(editing && wordText_->document()->isRedoAvailable());
    }
    if (cellInput_) {
        const auto *table = activeSheet();
        const QModelIndex cell = table ? table->currentIndex() : QModelIndex();
        cellInput_->setEnabled(cell.isValid());
        cellInput_->setText(cell.data(Qt::EditRole).toString());
        cellAddress_->setText(cell.isValid() ? officeColumnName(cell.column()) + QString::number(cell.row() + 1)
                                          : QString());
        if (copyCell_)
            copyCell_->setEnabled(editing && cell.isValid());
    }
}

QTableView *OfficeViewer::activeSheet() const
{
    return sheets_ ? qobject_cast<QTableView *>(sheets_->currentWidget()) : nullptr;
}

void OfficeViewer::markWorkbookDirty()
{
    ++workbookRevision_;
    if (workbookDirty_)
        return;
    workbookDirty_ = true;
    for (int i = 0; i < sheets_->count(); ++i)
        static_cast<SheetModel *>(static_cast<QTableView *>(sheets_->widget(i))->model())->invalidateFormulaResults();
}

void OfficeViewer::addRowsOrColumns(bool rows)
{
    auto *table = activeSheet();
    if (!table)
        return;
    auto *model = static_cast<SheetModel *>(table->model());
    const int added = model->appendDimension(rows);
    if (added < 0) {
        QMessageBox::information(this, tr("Worksheet size"), tr("The worksheet has reached its size limit."));
        return;
    }
    table->setCurrentIndex(model->index(rows ? added : qMax(0, table->currentIndex().row()),
                                        rows ? qMax(0, table->currentIndex().column()) : added));
    table->scrollTo(table->currentIndex());
    table->setFocus();
}

void OfficeViewer::addSheet()
{
    if (!sheets_ || sheets_->count() >= 1024)
        return;
    const auto duplicate = [this](const QString &name) {
        for (int i = 0; i < sheets_->count(); ++i)
            if (sheets_->tabText(i).compare(name, Qt::CaseInsensitive) == 0)
                return true;
        return false;
    };
    int number = sheets_->count() + 1;
    QString proposed;
    do {
        proposed = tr("Sheet %1").arg(number++);
    } while (duplicate(proposed));
    bool accepted = false;
    const QString name = QInputDialog::getText(this, tr("New sheet"), tr("Sheet name"), QLineEdit::Normal,
                                                proposed, &accepted).trimmed();
    if (!accepted)
        return;
    if (!validOfficeSheetName(name) || duplicate(name)) {
        QMessageBox::warning(this, tr("New sheet"), tr("Choose a valid, unique sheet name of up to 31 characters."));
        return;
    }
    OfficeSheet sheet;
    sheet.name = name;
    addSheetView(std::move(sheet));
    sheets_->setCurrentIndex(sheets_->count() - 1);
    markWorkbookDirty();
    if (auto *table = activeSheet())
        table->setFocus();
}

void OfficeViewer::applyCellInput()
{
    auto *table = activeSheet();
    if (!table || !table->currentIndex().isValid())
        return;
    if (!static_cast<SheetModel *>(table->model())->setCellInput(table->currentIndex(), cellInput_->text())) {
        QMessageBox::warning(this, tr("Cell value or formula"),
            tr("The cell could not be updated. Enter a value or a complete formula within Excel's size limits."));
        return;
    }
    updateTools();
    table->setFocus();
}

void OfficeViewer::replaceWordText()
{
    QDialog panel(this);
    panel.setWindowTitle(tr("Replace text"));
    auto *form = new QFormLayout(&panel);
    auto *term = new QLineEdit(find_->text(), &panel);
    auto *replacement = new QLineEdit(&panel);
    form->addRow(tr("Find text"), term);
    form->addRow(tr("Replacement"), replacement);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &panel);
    auto *replace = buttons->addButton(tr("Replace all"), QDialogButtonBox::AcceptRole);
    replace->setEnabled(!term->text().isEmpty());
    connect(term, &QLineEdit::textChanged, replace, [replace](const QString &text) {
        replace->setEnabled(!text.isEmpty());
    });
    connect(buttons, &QDialogButtonBox::accepted, &panel, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &panel, &QDialog::reject);
    form->addRow(buttons);
    if (panel.exec() != QDialog::Accepted || term->text().isEmpty())
        return;
    auto *document = wordText_->document();
    QTextCursor transaction(document);
    transaction.beginEditBlock();
    for (auto match = document->find(term->text(), 0); !match.isNull();
         match = document->find(term->text(), match)) {
        match.insertText(replacement->text());
    }
    transaction.endEditBlock();
}

void OfficeViewer::findText()
{
    const QString query = find_->text();
    if (query.isEmpty())
        return;
    if (wordText_) {
        QTextCursor current = wordText_->textCursor();
        auto match = wordText_->document()->find(query, current);
        if (match.isNull())
            match = wordText_->document()->find(query, 0);
        if (!match.isNull()) {
            wordText_->setTextCursor(match);
            wordText_->setFocus();
        }
    } else if (auto *table = qobject_cast<QTableView *>(sheets_->currentWidget())) {
    const auto *model = static_cast<SheetModel *>(table->model());
        const auto match = model->nextMatch(query, table->currentIndex());
        if (match.isValid()) {
            table->setCurrentIndex(match);
            table->scrollTo(match, QAbstractItemView::EnsureVisible);
            table->setFocus();
        }
    }
}

bool OfficeViewer::saveOfficeCopy()
{
    if (!wordText_ && !sheets_)
        return false;
    const QFileInfo original(path_);
    const QString extension = sheets_ ? QStringLiteral("xlsx") : QStringLiteral("docx");
    const QString title = sheets_ ? tr("Save workbook copy") : tr("Save Word copy");
    QFileDialog dialog(this, title, original.absolutePath());
    dialog.setOption(QFileDialog::DontUseNativeDialog);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setNameFilter(sheets_ ? tr("Excel workbook (*.xlsx)") : tr("Word document (*.docx)"));
    dialog.setDefaultSuffix(extension);
    dialog.selectFile(original.completeBaseName() + tr(" - edited") + u'.' + extension);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    const QString destination = dialog.selectedFiles().value(0);
    const QFileInfo target(destination);
    if (target.suffix().compare(extension, Qt::CaseInsensitive) != 0 || sameFile(target, original)) {
        QMessageBox::warning(this, title, tr("Choose a separate %1 file.").arg(extension.toUpper()));
        return false;
    }

    QString error;
    bool written = false;
    if (sheets_) {
        written = writeOfficeWorkbook(destination, workbookSheets(), &error);
    } else {
        written = writeOfficeDocument(destination, wordText_->toPlainText(), &error);
    }
    if (!written) {
        QMessageBox::warning(this, title, error);
        return false;
    }
    workbookDirty_ = false;
    if (wordText_)
        wordText_->document()->setModified(false);
    return true;
}

bool OfficeViewer::exportText()
{
    auto *table = sheets_ ? qobject_cast<QTableView *>(sheets_->currentWidget()) : nullptr;
    auto *sheet = table ? static_cast<SheetModel *>(table->model()) : nullptr;
    if (sheet && !sheet->fitsTextExport()) {
        QMessageBox::warning(this, tr("Export text copy"), tr("This worksheet spans too many cells for a text copy."));
        return false;
    }
    const QFileInfo file(path_);
    const QString extension = sheet ? QStringLiteral("tsv") : QStringLiteral("txt");
    const QString name = file.completeBaseName() + (sheet ? QStringLiteral(" - %1").arg(sheets_->currentIndex() + 1) : QString());
    QFileDialog dialog(this, tr("Export text copy"), file.absolutePath());
    dialog.setOption(QFileDialog::DontUseNativeDialog);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setNameFilter(sheet ? tr("Tab-separated text (*.tsv)") : tr("Plain text (*.txt)"));
    dialog.setDefaultSuffix(extension);
    dialog.selectFile(name + u'.' + extension);
    if (!dialog.exec())
        return false;
    const QString destination = dialog.selectedFiles().value(0);
    const QFileInfo target(destination);
    if (target.suffix().compare(extension, Qt::CaseInsensitive) != 0
        || sameFile(target, file)) {
        QMessageBox::warning(this, tr("Export text copy"), tr("Choose a separate %1 file.").arg(extension.toUpper()));
        return false;
    }
    QSaveFile output(destination);
    bool written = output.open(QIODevice::WriteOnly);
    if (written && sheet) {
        written = sheet->writeTsv(output);
    } else if (written && wordText_) {
        const auto bytes = wordText_->toPlainText().toUtf8();
        written = output.write(bytes) == bytes.size();
    }
    if (!written || !output.commit()) {
        QMessageBox::warning(this, tr("Export text copy"), tr("The text copy could not be saved."));
        return false;
    }
    if (wordText_)
        wordText_->document()->setModified(false);
    return true;
}

bool OfficeViewer::confirmClose()
{
    if (!workbookDirty_ && (!wordText_ || !wordText_->document()->isModified()))
        return true;
    const auto answer = QMessageBox::question(this, tr("Unsaved Office changes"),
        tr("Save an edited copy of “%1” before closing?").arg(QFileInfo(path_).fileName()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    return answer == QMessageBox::Discard || (answer == QMessageBox::Save && saveOfficeCopy());
}

void OfficeViewer::startPreview(const QString &executable, const QString &path)
{
    const QString extension = QFileInfo(path).suffix().toLower();
    const QString copy = temporary_.filePath(QStringLiteral("document.") + extension);
    if (!QFile::copy(path, copy)) {
        status_->setText(tr("A temporary copy of the Office document could not be created."));
        return;
    }
    const QString pdfFilter = sheetExtensions.contains(extension)
        ? QStringLiteral("pdf:calc_pdf_Export:{\"SinglePageSheets\":{\"type\":\"boolean\",\"value\":\"true\"}}")
        : QStringLiteral("pdf:writer_pdf_Export");
    const QString profilePath = temporary_.filePath(QStringLiteral("profile"));
    if (!configurePreviewProfile(profilePath)) {
        status_->setText(tr("A separate LibreOffice profile could not be created for this preview."));
        return;
    }
    const QString profile = QUrl::fromLocalFile(profilePath).toString(QUrl::FullyEncoded);
    process_ = new ConversionProcess(this);
    process_->setProgram(executable);
    process_->setWorkingDirectory(temporary_.path());
    process_->setArguments({QStringLiteral("-env:UserInstallation=") + profile,
                            QStringLiteral("--headless"), QStringLiteral("--norestore"),
                            QStringLiteral("--nodefault"), QStringLiteral("--convert-to"), pdfFilter,
                            QStringLiteral("--outdir"), temporary_.path(), copy});
    process_->setStandardOutputFile(QProcess::nullDevice());
    process_->setStandardErrorFile(QProcess::nullDevice());
    connect(process_, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus exitStatus) {
        process_->deleteLater();
        process_ = nullptr;
        if (exitStatus == QProcess::NormalExit && exitCode == 0)
            finishPreview();
        else
            status_->setText(tr("LibreOffice could not render this document."));
    });
    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            status_->setText(tr("LibreOffice could not start."));
            process_->deleteLater();
            process_ = nullptr;
        }
    });
    QTimer::singleShot(90000, this, [this] {
        if (!process_)
            return;
        stopConversion();
        status_->setText(tr("LibreOffice did not finish preparing this preview."));
    });
    process_->start();
}

void OfficeViewer::finishPreview()
{
    const QString pdf = temporary_.filePath(QStringLiteral("document.pdf"));
    if (!QFileInfo(pdf).isFile()) {
        status_->setText(tr("LibreOffice could not produce a preview. The document may be protected or empty."));
        return;
    }
    QString error;
    preview_ = new PdfViewer(pdf, &error, previewPage_, false);
    if (!error.isEmpty()) {
        delete preview_;
        preview_ = nullptr;
        status_->setText(error);
        return;
    }
    status_->hide();
    previewPage_->layout()->addWidget(preview_);
}

void OfficeViewer::stopConversion()
{
    if (!process_)
        return;
    disconnect(process_, nullptr, this, nullptr);
    process_->cancel();
    delete process_;
    process_ = nullptr;
}
