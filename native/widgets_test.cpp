#include "mainwindow.h"
#include "appearance.h"
#include "chatgptsidebar.h"
#include "interface_language.h"
#include "markdownpane.h"
#include "officewriter.h"
#include "pdfviewer.h"
#include "readingmarks.h"
#include "readingguide.h"
#include "svgpreview.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QAbstractItemView>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFrame>
#include <QHostAddress>
#include <QImage>
#include <QInputMethodEvent>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QPdfDocument>
#include <QPdfSelection>
#include <QPdfView>
#include <QPdfWriter>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QStatusBar>
#include <QStyleFactory>
#include <QStyleHints>
#include <QStyleOptionComboBox>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextTable>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>
#include <QTreeWidget>
#include <QUrlQuery>

#include <functional>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
const QString sample = QStringLiteral(
    "# Openit\n\n"
    "## یادداشت مطالعه\n\n"
    "یک پاراگراف فارسی با **Openit** و عدد ۱۲۳. می‌توانیم فارسی و English را در یک خط بنویسیم.\n\n"
    "## Checklist\n\n"
    "- [ ] بررسی پیش‌نمایش\n"
    "- [x] Save the draft\n\n"
    "## مثال\n\n"
    "> در تم روشن و تیره، متن ترکیبی و نیم‌فاصله را بررسی کنید.\n\n"
    "| بخش | وضعیت |\n"
    "| --- | --- |\n"
    "| Markdown | آماده |\n\n"
    "```cpp\n"
    "const auto message = QStringLiteral(\"Openit\");\n"
    "```\n\n"
    "[Qt Widgets](https://doc.qt.io/qt-6/qtwidgets-index.html)\n");

bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool selectFileThroughPicker(const QString &path, const std::function<void()> &openPicker,
                             QColor *pickerWindowColor = nullptr)
{
    const QFileInfo target(path);
    bool accepted = false;
    QTimer picker;
    picker.setInterval(30);
    QObject::connect(&picker, &QTimer::timeout, &picker, [&] {
        auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        picker.stop();
        if (pickerWindowColor)
            *pickerWindowColor = dialog->palette().color(QPalette::Window);
        QObject::connect(dialog, &QDialog::accepted, &picker, [&accepted] { accepted = true; });
        dialog->setDirectory(target.absolutePath());
        // Let QFileDialog update its filename suggestions after changing folders.
        QTimer::singleShot(120, dialog, [dialog, name = target.fileName()] {
            if (auto *filename = dialog->findChild<QLineEdit *>("fileNameEdit")) {
                filename->setText(u'"' + name + u'"');
                filename->setFocus();
                QTest::keyClick(filename, Qt::Key_Return);
            }
        });
    });
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &timeout, [] {
        if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget()))
            dialog->reject();
    });
    // The file dialog can initialize its filesystem model slowly on a cold runner.
    timeout.start(15000);
    picker.start();
    openPicker();
    return accepted;
}

void dragSplitter(QSplitter *splitter, int distance)
{
    auto *grip = splitter->handle(1);
    const QPoint center = grip->rect().center();
    const QPoint delta(distance, 0);
    const QPoint destination = grip->mapToGlobal(center) + delta;
    QTest::mousePress(grip, Qt::LeftButton, Qt::NoModifier, center);
    QMouseEvent move(QEvent::MouseMove, center + delta, destination, Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(grip, &move);
    QTest::mouseRelease(grip, Qt::LeftButton, Qt::NoModifier, grip->mapFromGlobal(destination));
}

class PreviewPasteAccess : public QTextBrowser {
public:
    using QTextBrowser::canInsertFromMimeData;
    using QTextBrowser::insertFromMimeData;
};
}

class WidgetsTest : public QObject {
    Q_OBJECT

public slots:
    void captureChatGptSignIn(const QUrl &url) { chatGptSignInUrl = url; }

private slots:
    void assistantProviderSelectionAndLocalResponse()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString profile = temp.filePath("profile");
        QSettings prefs(QDir(profile).filePath("preferences.ini"), QSettings::IniFormat);
        prefs.setValue("workspaceCatalog", QByteArrayLiteral(R"({"version":1,"activeWorkspace":"default","workspaces":[
            {"id":"default","name":"Default workspace","activeSession":"default","sessions":[{"id":"default","name":"General"}]},
            {"id":"a30dc173-c4f3-46ff-aa85-9fe84a127075","name":"Research","activeSession":"default",
             "sessions":[{"id":"default","name":"General"}]}]})"));
        prefs.sync();
        QString path = temp.filePath("notes.md");
        QVERIFY(writeFile(path, "Selected document text."));
        MainWindow window(profile);
        QVERIFY(window.openDocument(path));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *action = window.findChild<QAction *>("chatGptAction");
        auto *sidebar = window.findChild<ChatGptSidebar *>();
        QVERIFY(action && sidebar);
        action->trigger();
        auto *selector = sidebar->findChild<QToolButton *>("chatGptProviderSelect");
        QVERIFY(selector && selector->isVisible() && selector->menu());
        auto *menu = selector->menu();
        QCOMPARE(menu->actions().size(), 7);
        for (auto *choice : menu->actions())
            QVERIFY(!choice->icon().isNull());
        QCOMPARE(menu->findChildren<QLabel *>("chatGptProviderBadge").size(), 4);
        auto *ollama = menu->findChild<QAction *>("chatGptProvider-ollama");
        auto *cloud = menu->findChild<QAction *>("chatGptProvider-chatgpt");
        auto *gemini = menu->findChild<QAction *>("chatGptProvider-gemini");
        QVERIFY(ollama && cloud && gemini);
        const QString captures = qEnvironmentVariable("OPENIT_CAPTURE_DIR");
        if (!captures.isEmpty()) {
            QVERIFY(QDir().mkpath(captures));
            for (const QString &mode : {QStringLiteral("light"), QStringLiteral("dark")}) {
                window.setAppearance(mode);
                menu->popup(selector->mapToGlobal(QPoint(0, selector->height())));
                QTRY_VERIFY(menu->isVisible());
                QVERIFY(menu->grab().save(QDir(captures).filePath("openit-ai-providers-" + mode + ".png")));
                menu->hide();
            }
        }
        menu->popup(selector->mapToGlobal(QPoint(0, selector->height())));
        QTRY_VERIFY(menu->isVisible());
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(gemini).center());
        QTRY_COMPARE(sidebar->providerId(), QStringLiteral("gemini"));
        QVERIFY(sidebar->findChild<QToolButton *>("chatGptAttachFiles")->isVisible());
        QVERIFY(!sidebar->findChild<QCheckBox *>("chatGptUseWeb")->isVisible());
        cloud->trigger();
        QCOMPARE(sidebar->providerId(), QStringLiteral("chatgpt"));
        QVERIFY(sidebar->findChild<QPushButton *>("chatGptSignIn")->isVisible());
        ollama->trigger();
        QCOMPARE(sidebar->providerId(), QStringLiteral("ollama"));

        QTcpServer local;
        if (!local.listen(QHostAddress::LocalHost, 11434))
            QSKIP("The standard local Ollama port is already in use.");
        QByteArray request;
        connect(&local, &QTcpServer::newConnection, &local, [&] {
            auto *socket = local.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                request += socket->readAll();
                const auto separator = request.indexOf("\r\n\r\n");
                if (separator < 0 || !QJsonDocument::fromJson(request.mid(separator + 4)).isObject())
                    return;
                const QByteArray payload = R"({"message":{"content":"Local answer"},"done":true})";
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                    + QByteArray::number(payload.size()) + "\r\n\r\n" + payload);
                socket->disconnectFromHost();
            });
        });
        auto *connectButton = sidebar->findChild<QPushButton *>("chatGptProviderConnect");
        auto *generate = sidebar->findChild<QPushButton *>("chatGptGenerate");
        auto *prompt = sidebar->findChild<QPlainTextEdit *>("chatGptPrompt");
        QVERIFY(connectButton && generate && prompt);
        QTimer::singleShot(30, &window, [&window] {
            auto *settings = window.findChild<QDialog *>("assistantProviderSettings");
            if (settings)
                settings->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
        QTimer::singleShot(3000, &window, [&window] {
            if (auto *settings = window.findChild<QDialog *>("assistantProviderSettings"))
                settings->reject();
        });
        connectButton->click();
        const QString imagePath = temp.filePath("example.png");
        QImage exampleImage(24, 18, QImage::Format_RGB32);
        exampleImage.fill(QColor("#8bb6d9"));
        QVERIFY(exampleImage.save(imagePath));
        auto *attach = sidebar->findChild<QToolButton *>("chatGptAttachFiles");
        QVERIFY(attach && attach->isVisible());
        QVERIFY2(selectFileThroughPicker(imagePath, [attach] { attach->click(); }),
                 "The attachment file picker did not accept the image.");
        auto *attachments = sidebar->findChild<QWidget *>("chatGptAttachments");
        auto *status = sidebar->findChild<QLabel *>("chatGptStatus");
        QVERIFY(attachments && status);
        QVERIFY2(attachments->isVisible(), qPrintable(status->text()));
        auto *pane = window.activeMarkdown();
        auto cursor = pane->editor->textCursor();
        cursor.select(QTextCursor::Document);
        pane->editor->setTextCursor(cursor);
        prompt->setPlainText("Summarize this.");
        QVERIFY(generate->isEnabled());
        generate->click();
        QTRY_COMPARE(sidebar->completedOutput(), QStringLiteral("Local answer"));
        QVERIFY(request.startsWith("POST /api/chat HTTP/1.1"));
        const auto body = QJsonDocument::fromJson(request.mid(request.indexOf("\r\n\r\n") + 4)).object();
        QCOMPARE(body.value("model").toString(), QStringLiteral("qwen3.5:4b"));
        const auto sent = body.value("messages").toArray().last().toObject();
        const QString input = sent.value("content").toString();
        QVERIFY(input.contains("Summarize this.") && input.contains("Selected document text."));
        const auto images = sent.value("images").toArray();
        QCOMPARE(images.size(), 1);
        QCOMPARE(QByteArray::fromBase64(images.first().toString().toLatin1()), readFile(imagePath));
        local.close();

        auto *newChat = sidebar->findChild<QToolButton *>("chatGptNewChat");
        auto *chatHistory = sidebar->findChild<QMenu *>("chatGptChatsMenu");
        auto *question = sidebar->findChild<QPushButton *>("chatGptQuestionMode");
        QVERIFY(newChat && chatHistory && question);
        QCOMPARE(chatHistory->actions().size(), 1);
        const QString archived = chatHistory->actions().first()->data().toString();
        question->click();
        prompt->setPlainText(QStringLiteral("An unsent follow-up"));
        newChat->click();
        QVERIFY(prompt->toPlainText().isEmpty() && sidebar->completedOutput().isEmpty());
        QCOMPARE(chatHistory->actions().size(), 1);
        QCOMPARE(chatHistory->actions().first()->data().toString(), archived);
        chatHistory->actions().first()->trigger();
        QTRY_COMPARE(sidebar->completedOutput(), QStringLiteral("Local answer"));
        QCOMPARE(prompt->toPlainText(), QStringLiteral("An unsent follow-up"));
        QVERIFY(question->isChecked());

        cloud->trigger();
        QVERIFY(sidebar->completedOutput().isEmpty() && chatHistory->actions().isEmpty());
        ollama->trigger();
        QCOMPARE(sidebar->completedOutput(), QStringLiteral("Local answer"));

        auto *workspace = window.findChild<QToolButton *>("workspaceSelector");
        QVERIFY(workspace && workspace->menu());
        const auto selectWorkspace = [workspace](int index) {
            if (!QMetaObject::invokeMethod(workspace->menu(), "aboutToShow", Qt::DirectConnection))
                return false;
            auto *choice = workspace->menu()->findChild<QComboBox *>("workspaceSelect");
            return choice && index < choice->count()
                && QMetaObject::invokeMethod(choice, "activated", Qt::DirectConnection, Q_ARG(int, index));
        };
        QVERIFY(selectWorkspace(1));
        QVERIFY(sidebar->completedOutput().isEmpty() && chatHistory->actions().isEmpty());
        prompt->setPlainText(QStringLiteral("Research workspace draft"));
        QVERIFY(selectWorkspace(0));
        QCOMPARE(sidebar->completedOutput(), QStringLiteral("Local answer"));
        QCOMPARE(prompt->toPlainText(), QStringLiteral("An unsent follow-up"));

        QDirIterator saved(QDir(profile).filePath("assistant-history-v1"), {"*.json"}, QDir::Files,
                           QDirIterator::Subdirectories);
        int files = 0;
        while (saved.hasNext()) {
            const auto record = readFile(saved.next());
            QVERIFY(!record.contains("Selected document text."));
            QVERIFY(!record.contains(readFile(imagePath).toBase64()));
            ++files;
        }
        QCOMPARE(files, 2);
        QVERIFY(window.close());

        MainWindow reopened(profile);
        reopened.show();
        QVERIFY(QTest::qWaitForWindowExposed(&reopened));
        auto *reopenAction = reopened.findChild<QAction *>("chatGptAction");
        auto *reopenSidebar = reopened.findChild<ChatGptSidebar *>();
        QVERIFY(reopenAction && reopenSidebar);
        reopenAction->trigger();
        QCOMPARE(reopenSidebar->providerId(), QStringLiteral("ollama"));
        QCOMPARE(reopenSidebar->completedOutput(), QStringLiteral("Local answer"));
        QCOMPARE(reopenSidebar->draftPrompt(), QStringLiteral("An unsent follow-up"));
        QVERIFY(!reopenSidebar->isContentMode());
    }

    void inlineCodeAndControlWheel()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QChar tick(0x60);
        const QString source = QStringLiteral("در حافظه دستور ") + tick + "ld" + tick
            + QStringLiteral(" را اجرا کن.\n\n") + QString(2, tick) + "x" + tick + "y" + QString(2, tick);
        const QString path = temp.filePath("inline.md");
        QVERIFY(writeFile(path, source.toUtf8()));
        MainWindow window(temp.filePath("profile"));
        QVERIFY(window.openDocument(path));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *pane = window.activeMarkdown();
        auto *preview = pane->preview;
        QTRY_VERIFY(preview->document()->find("ld").hasSelection());
        const auto tokenFormat = [&] { return preview->document()->find("ld").charFormat(); };
        const auto editorSize = pane->editor->font().pixelSize();
        const auto initialSize = preview->document()->defaultFont().pixelSize();
        const auto wheel = [&](int delta) {
            const QPoint p(40, 32);
            QWheelEvent event(p, preview->viewport()->mapToGlobal(p), {}, QPoint(0, delta),
                              Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(preview->viewport(), &event);
        };
        wheel(60);
        QCOMPARE(preview->font().pixelSize(), initialSize);
        wheel(60);
        QVERIFY(preview->document()->defaultFont().pixelSize() > initialSize);
        wheel(-120);
        QCOMPARE(preview->document()->defaultFont().pixelSize(), initialSize);
        QCOMPARE(pane->editor->font().pixelSize(), editorSize);
        for (const auto &theme : {QStringLiteral("light"), QStringLiteral("dark")}) {
            window.setAppearance(theme);
            QCOMPARE(tokenFormat().fontFamilies().toStringList().first(), QStringLiteral("Fira Mono"));
            QCOMPARE(tokenFormat().background().color(), openitTheme(theme).raised);
            QVERIFY(preview->document()->find("x" + QString(tick) + "y").hasSelection());
        }
        QCOMPARE(pane->source(), source);
    }

    void bundledReadingFontsAndMixedScriptPreview()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath("reading.md");
        const QString markdown = QStringLiteral(
            "# مسیر انتشار OPENiT\n\n"
            "در این یادداشت، وضعیت انتشار و فایل‌های پروژه را مرور می‌کنیم.\n\n"
            "## معیارهای پذیرش\n\n"
            "- [ ] بررسی نمایش فارسی و English در هر دو تم\n"
            "- [x] ثبت تغییرات نسخه و یادداشت انتشار\n\n"
            "| بخش | وضعیت |\n| --- | --- |\n| نمایش سند | آماده |\n| چک‌لیست | بررسی نهایی |\n\n"
            "```text\nپروژه OPENiT\n├── src/\n└── docs/  # مستندات\n```\n");
        QVERIFY(writeFile(path, markdown.toUtf8()));
        MainWindow window(temp.filePath("profile"));
        window.resize(1120, 800);
        QVERIFY(window.openDocument(path));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *mode = window.findChild<QAction *>("documentPreviewMode");
        QVERIFY(mode);
        mode->trigger();
        auto *pane = window.activeMarkdown();
        pane->setDirection(Qt::RightToLeft);
        QTRY_VERIFY(pane->preview->toPlainText().contains("OPENiT"));
        auto *document = pane->preview->document();
        const QTextBlock task = document->find(QStringLiteral("بررسی نمایش")).block();
        QVERIFY(task.isValid() && task.layout()->lineCount() > 0);
        const auto taskText = task.layout()->lineAt(0).naturalTextRect().translated(
            document->documentLayout()->blockBoundingRect(task).topLeft() - previewDocumentOffset(*pane->preview));
        QVERIFY(previewTaskMarkerRect(*pane->preview, task).left() >= taskText.right() + 6);
        const auto code = document->find(QStringLiteral("پروژه OPENiT")).block().blockFormat();
        QCOMPARE(code.layoutDirection(), Qt::LeftToRight);
        QVERIFY(code.alignment().testFlag(Qt::AlignLeft));
        QTextLayout layout(QStringLiteral("Openit فارسی"), pane->preview->font());
        layout.beginLayout();
        layout.createLine().setLineWidth(400);
        layout.endLayout();
        QStringList renderedFamilies;
        for (const auto &run : layout.glyphRuns())
            renderedFamilies.append(run.rawFont().familyName());
        QVERIFY2(renderedFamilies.contains("Inter") && renderedFamilies.contains("Vazirmatn"),
                 qPrintable(renderedFamilies.join(", ")));
        const QString captures = qEnvironmentVariable("OPENIT_CAPTURE_DIR");
        if (!captures.isEmpty()) {
            QVERIFY(QDir().mkpath(captures));
            for (const auto &theme : {QStringLiteral("light"), QStringLiteral("dark")}) {
                window.setAppearance(theme);
                QTest::qWait(120);
                QVERIFY(window.grab().save(QDir(captures).filePath("openit-reading-" + theme + ".png")));
            }
        }
    }

    void fitsPastedImagesInRtlReadingWidth()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QImage wide(2920, 440, QImage::Format_RGB32);
        wide.fill(QColor("#d7e7ee"));
        QByteArray encoded;
        QBuffer storage(&encoded);
        QVERIFY(storage.open(QIODevice::WriteOnly));
        QVERIFY(wide.save(&storage, "PNG"));
        const QString image = QStringLiteral("![Pasted image](data:image/png;base64,%1)")
            .arg(QString::fromLatin1(encoded.toBase64()));
        const QString markdown = QStringLiteral("# یادداشت و Openit\n\n") + image
            + QStringLiteral("\n\n> متن فارسی و English\n>\n> ") + image
            + QStringLiteral("\n\n- متن داخل فهرست\n  - ") + image + u'\n';
        const QString profile = temp.filePath("profile");
        QSettings prefs(QDir(profile).filePath("preferences.ini"), QSettings::IniFormat);
        prefs.setValue("reading/width", 500);
        prefs.setValue("view/direction", "RTL");
        prefs.sync();
        const QString path = temp.filePath("pasted.md");
        QVERIFY(writeFile(path, markdown.toUtf8()));
        MainWindow window(profile);
        window.resize(1200, 780);
        QVERIFY(window.openDocument(path));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *pane = window.activeMarkdown();
        auto *preview = pane->preview;
        const auto images = [preview] {
            QList<QTextImageFormat> formats;
            for (auto block = preview->document()->begin(); block.isValid(); block = block.next())
                for (auto it = block.begin(); !it.atEnd(); ++it)
                    if (it.fragment().charFormat().isImageFormat())
                        formats.append(it.fragment().charFormat().toImageFormat());
            return formats;
        };
        QTRY_COMPARE(images().size(), 3);
        QTRY_COMPARE(preview->horizontalScrollBar()->maximum(), 0);
        const auto large = images();
        QVERIFY(large.last().width() < large.first().width());
        window.resize(740, 550);
        QTRY_VERIFY(images().first().width() < large.first().width());
        QTRY_COMPARE(preview->horizontalScrollBar()->maximum(), 0);
        for (const auto &format : images()) {
            QVERIFY(format.width() > 0 && format.height() > 0);
            QVERIFY(qAbs(format.width() / format.height() - 2920.0 / 440) < 0.05);
        }
        QCOMPARE(pane->source(), markdown);
    }

    void paintsBothEdgesOfAnAbsolutePathImage()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QColor leading("#ed1959"), trailing("#126af2");
        QImage wide(1800, 420, QImage::Format_RGB32);
        wide.fill(QColor("#f0f2f4"));
        {
            QPainter painter(&wide);
            painter.fillRect(0, 0, 160, wide.height(), leading);
            painter.fillRect(wide.width() - 160, 0, 160, wide.height(), trailing);
        }
        const QString chart = temp.filePath(QStringLiteral("نمودار با فاصله chart.png"));
        QVERIFY(wide.save(chart));
        const QString markdown = QStringLiteral("# نمودار CXL\n\nرفتار خواندن و non-temporal store در حالت راست‌به‌چپ.\n\n"
            "![System B](<%1>)\n").arg(QDir::fromNativeSeparators(chart));
        const QString path = temp.filePath("absolute-chart.md");
        QVERIFY(writeFile(path, markdown.toUtf8()));

        const QString profile = temp.filePath("profile");
        QSettings prefs(QDir(profile).filePath("preferences.ini"), QSettings::IniFormat);
        prefs.setValue("reading/width", 680);
        prefs.setValue("view/direction", "RTL");
        prefs.sync();
        MainWindow window(profile);
        window.resize(1200, 800);
        QVERIFY(window.openDocument(path));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *pane = window.activeMarkdown();
        auto *preview = pane->preview;
        const auto displayedEnds = [preview, leading, trailing] {
            const QImage pixels = preview->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
            bool leftSeen = false, rightSeen = false;
            for (int y = 0; y < pixels.height() && !(leftSeen && rightSeen); ++y) {
                const auto *row = reinterpret_cast<const QRgb *>(pixels.constScanLine(y));
                for (int x = 0; x < pixels.width() && !(leftSeen && rightSeen); ++x) {
                    leftSeen |= row[x] == leading.rgb();
                    rightSeen |= row[x] == trailing.rgb();
                }
            }
            return std::pair{leftSeen, rightSeen};
        };
        const auto both = std::pair{true, true};
        QTRY_COMPARE(displayedEnds(), both);
        QTRY_COMPARE(preview->horizontalScrollBar()->maximum(), 0);
        window.resize(740, 550);
        QTRY_COMPARE(displayedEnds(), both);
        QTRY_COMPARE(preview->horizontalScrollBar()->maximum(), 0);

        auto *previewMode = window.findChild<QAction *>("documentPreviewMode");
        auto *editPreview = window.findChild<QAction *>("editPreview");
        QVERIFY(previewMode && editPreview);
        previewMode->trigger();
        editPreview->trigger();
        QTRY_COMPARE(displayedEnds(), both);
        QTRY_COMPARE(preview->horizontalScrollBar()->maximum(), 0);
        const auto zoomIn = [](QTextBrowser *view, int steps) {
            const QPoint point = view->viewport()->rect().center();
            QWheelEvent event(point, view->viewport()->mapToGlobal(point), QPoint(), QPoint(0, 120 * steps),
                              Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(view->viewport(), &event);
        };
        const int baseSize = preview->font().pixelSize();
        zoomIn(preview, 1);
        QTRY_VERIFY(preview->font().pixelSize() > baseSize);
        QTRY_COMPARE(displayedEnds(), both);
        QTRY_COMPARE(preview->horizontalScrollBar()->maximum(), 0);
        QCOMPARE(pane->source(), markdown);
        QCOMPARE(readFile(path), markdown.toUtf8());

        const QString visualChart = qEnvironmentVariable("OPENIT_ABSOLUTE_CHART");
        const QString captures = qEnvironmentVariable("OPENIT_CAPTURE_DIR");
        if (!visualChart.isEmpty() && !captures.isEmpty()) {
            const QFileInfo asset(visualChart);
            QVERIFY(asset.isAbsolute() && asset.isFile());
            const QString visualPath = temp.filePath("chart-visual-check.md");
            const QString visualMarkdown = QStringLiteral("# بررسی نمودار سامانهٔ B\n\n"
                "در متن راست‌به‌چپ، مقادیر خواندن، نوشتن و non-temporal store را کنار هم می‌بینیم.\n\n"
                "![System B](<%1>)\n").arg(QDir::fromNativeSeparators(asset.absoluteFilePath()));
            QVERIFY(writeFile(visualPath, visualMarkdown.toUtf8()));
            QVERIFY(QDir().mkpath(captures));
            window.resize(1120, 790);
            QVERIFY(window.openDocument(visualPath));
            auto *visualPreview = window.activeMarkdown()->preview;
            QTRY_COMPARE(visualPreview->horizontalScrollBar()->maximum(), 0);
            const QUrl assetUrl(QDir::fromNativeSeparators(asset.absoluteFilePath()));
            QVERIFY(!visualPreview->document()->resource(QTextDocument::ImageResource, assetUrl).value<QImage>().isNull());
            QTest::qWait(50);
            const QDir directory(captures);
            QVERIFY(window.grab().save(directory.filePath("openit-absolute-chart-fitted.png")));
            const int visualSize = visualPreview->font().pixelSize();
            zoomIn(visualPreview, 4);
            QTRY_VERIFY(visualPreview->font().pixelSize() > visualSize);
            QTRY_COMPARE(visualPreview->horizontalScrollBar()->maximum(), 0);
            visualPreview->verticalScrollBar()->setValue(0);
            QTest::qWait(50);
            QVERIFY(window.grab().save(directory.filePath("openit-absolute-chart-zoomed.png")));
        }
    }

    void pastesLinksInEditablePreview()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString original = QStringLiteral("Original sentence.\n");
        const QString path = temp.filePath("links.md");
        QVERIFY(writeFile(path, original.toUtf8()));
        MainWindow window(temp.filePath("profile"));
        QVERIFY(window.openDocument(path));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *edit = window.findChild<QAction *>("editPreview");
        QVERIFY(edit);
        edit->trigger();
        auto *pane = window.activeMarkdown();
        auto *preview = pane->preview;
        auto selection = preview->document()->find(QStringLiteral("Original sentence."));
        QVERIFY(selection.hasSelection());
        preview->setTextCursor(selection);

        QMimeData mime;
        mime.setText(QStringLiteral("راهنما\n\nReference"));
        mime.setHtml(QStringLiteral("<p><a href='https://example.com/guide?x=1&amp;y=2'>راهنما</a></p>"
                                    "<p><a href='https://example.org/reference'>Reference</a></p>"));
        const auto canInsert = &PreviewPasteAccess::canInsertFromMimeData;
        const auto insert = &PreviewPasteAccess::insertFromMimeData;
        QVERIFY((preview->*canInsert)(&mime));
        (preview->*insert)(&mime);

        QVERIFY(pane->source().contains(QStringLiteral("https://example.com/guide?x=1&y=2")));
        QVERIFY(pane->source().contains(QStringLiteral("https://example.org/reference")));
        const auto anchor = [preview](const QString &text) {
            return preview->document()->find(text).charFormat().anchorHref();
        };
        QCOMPARE(anchor(QStringLiteral("راهنما")), QStringLiteral("https://example.com/guide?x=1&y=2"));
        QCOMPARE(anchor(QStringLiteral("Reference")), QStringLiteral("https://example.org/reference"));
        QTest::keyClick(preview, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(pane->source(), original);
    }

    void themeChangesReuseDocumentPreviews()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString profile = temp.filePath("profile");
        QSettings prefs(QDir(profile).filePath("preferences.ini"), QSettings::IniFormat);
        prefs.setValue("view/outline", true);
        prefs.sync();
        QList<int> rebuilds(4, 0);
        QList<MarkdownPane *> panes;
        MainWindow window(profile);
        window.setAppearance("light");
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const QString content = QStringLiteral(
            "## یادداشت مطالعه\n\nنتیجهٔ بررسی و [Theme probe](https://example.com/).\n\n"
            "```cpp\nconst int value = 42;\n```\n\n").repeated(220);
        for (int index = 0; index < rebuilds.size(); ++index) {
            const QString path = temp.filePath(QStringLiteral("Document %1.md").arg(index));
            QVERIFY(writeFile(path, content.toUtf8()));
            QVERIFY(window.openDocument(path));
            QVERIFY(window.activeMarkdown());
            panes.append(window.activeMarkdown());
        }
        auto *tabs = window.findChild<QTabWidget *>("documentTabs");
        auto *dark = window.findChild<QAction *>("appearance-dark");
        auto *light = window.findChild<QAction *>("appearance-light");
        QVERIFY(tabs && dark && light);
        for (int index = 0; index < panes.size(); ++index) {
            auto *pane = panes.at(index);
            pane->renderFinished = [&, index, original = pane->renderFinished] {
                ++rebuilds[index];
                if (original)
                    original();
            };
        }
        auto *active = panes.constLast();
        const auto linkColor = [](const MarkdownPane *pane) {
            return pane->preview->document()->find(QStringLiteral("Theme probe")).charFormat().foreground().color();
        };
        QCOMPARE(linkColor(active), QApplication::palette().color(QPalette::Link));
        auto selection = active->preview->document()->find(QStringLiteral("نتیجهٔ بررسی"));
        QVERIFY(selection.hasSelection());
        const QString selectedText = selection.selectedText();
        active->preview->setTextCursor(selection);

        QElapsedTimer switchTime;
        switchTime.start();
        dark->trigger();
        qInfo() << "Dark theme action with four Markdown documents took" << switchTime.elapsed() << "ms";
        QTRY_COMPARE(linkColor(active), QApplication::palette().color(QPalette::Link));
        QCOMPARE(active->preview->textCursor().selectedText(), selectedText);
        QVERIFY(rebuilds.constLast() <= 1);
        for (int index = 0; index < panes.size() - 1; ++index)
            QCOMPARE(rebuilds.at(index), 0);

        for (int index = 0; index < panes.size(); ++index) {
            tabs->setCurrentWidget(panes.at(index));
            QTRY_COMPARE(linkColor(panes.at(index)), QApplication::palette().color(QPalette::Link));
            QVERIFY(rebuilds.at(index) <= 1);
            QCOMPARE(panes.at(index)->source(), content);
        }
        const auto completed = rebuilds;
        window.setAppearance("dark");
        QCoreApplication::processEvents();
        QCOMPARE(rebuilds, completed);
        light->trigger();
        QTRY_COMPARE(linkColor(active), QApplication::palette().color(QPalette::Link));
        QVERIFY(rebuilds.constLast() <= completed.constLast() + 1);
    }

    void resizesDocumentNavigationAndPersists()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString profile = temp.filePath("profile");
        const QString longName = QStringLiteral("گزارش جلسه و یادداشت‌های فنی — Openit documentation.md");
        const QString title = QStringLiteral("گزارش نشست و فهرست جزئیات پیاده‌سازی — Openit technical review");
        const QString markdown = "# " + title + "\n\n```text\n# not an outline heading\n```\n\n"
            "## **نقاط مهم**\n\nA paragraph.\n\n### Implementation details\n\nMore text.\n\n"
            "### معیارهای بررسی\n\n## گام بعدی\n\n### Review notes\n\n# Appendix\n";
        const QString path = temp.filePath(longName);
        const QString secondPath = temp.filePath("Other notes.md");
        QVERIFY(writeFile(path, markdown.toUtf8()));
        QVERIFY(writeFile(secondPath, "# Next notes\n"));
        QSettings prefs(QDir(profile).filePath("preferences.ini"), QSettings::IniFormat);
        prefs.setValue("view/outline", true);
        prefs.sync();

        int railWidth = 0;
        int outlineWidth = 0;
        {
            MainWindow window(profile);
            window.resize(1200, 780);
            QVERIFY(window.openDocument(path));
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *rail = window.findChild<QSplitter *>("documentColumns");
            auto *pane = window.activeMarkdown();
            QVERIFY(rail && pane);
            auto *contents = pane->findChild<QSplitter *>("contentsSplitter");
            auto *outline = pane->findChild<QListWidget *>("documentOutline");
            auto *filter = pane->findChild<QLineEdit *>("outlineFilter");
            auto *empty = pane->findChild<QLabel *>("outlineEmpty");
            QVERIFY(contents && outline && filter && empty);
            QTRY_COMPARE(rail->widget(0)->width(), 161);
            QTRY_COMPARE(contents->widget(0)->width(), 210);
            QCOMPARE(outline->count(), 7);
            QCOMPARE(outline->item(0)->text(), title);
            QCOMPARE(outline->item(1)->text(), QStringLiteral("نقاط مهم"));
            QCOMPARE(outline->item(2)->data(Qt::UserRole).toInt(), 3);
            QVERIFY(outline->item(0)->toolTip().contains(title));
            QCOMPARE(rail->findChild<QLabel *>("railDocumentName")->text(), longName);

            const int railStart = rail->widget(0)->width();
            dragSplitter(rail, 94);
            QTRY_VERIFY(rail->widget(0)->width() > railStart + 60);
            railWidth = rail->widget(0)->width();
            const int outlineStart = contents->widget(0)->width();
            dragSplitter(contents, 72);
            QTRY_VERIFY(contents->widget(0)->width() > outlineStart + 45);
            outlineWidth = contents->widget(0)->width();

            filter->setText(QStringLiteral("Implementation"));
            QVERIFY(outline->item(0)->isHidden());
            QVERIFY(!outline->item(2)->isHidden());
            QTest::keyClick(filter, Qt::Key_Return);
            QCOMPARE(pane->editor->textCursor().block().text(), QStringLiteral("### Implementation details"));
            filter->setText("zzzz");
            QVERIFY(empty->isVisible());
            filter->clear();
            QVERIFY(outline->isVisible());
            outline->setCurrentRow(1);

            const QString captures = qEnvironmentVariable("OPENIT_CAPTURE_DIR");
            if (!captures.isEmpty()) {
                QVERIFY(QDir().mkpath(captures));
                for (const QString &mode : { QStringLiteral("light"), QStringLiteral("dark") }) {
                    window.setAppearance(mode);
                    QTest::qWait(35);
                    QVERIFY(window.grab().save(QDir(captures).filePath("openit-contents-" + mode + ".png")));
                }
            }

            QVERIFY(window.openDocument(secondPath));
            QTRY_COMPARE(window.activeMarkdown()->findChild<QSplitter *>("contentsSplitter")->widget(0)->width(), outlineWidth);
            window.resize(640, 450);
            QTRY_COMPARE(window.size(), QSize(640, 450));
            QVERIFY(rail->isVisible());
            window.resize(1200, 780);
            QTRY_COMPARE(rail->widget(0)->width(), railWidth);
        }

        MainWindow reopened(profile);
        QVERIFY(reopened.openDocument(path));
        reopened.resize(1200, 780);
        reopened.show();
        QVERIFY(QTest::qWaitForWindowExposed(&reopened));
        auto *rail = reopened.findChild<QSplitter *>("documentColumns");
        auto *contents = reopened.activeMarkdown()->findChild<QSplitter *>("contentsSplitter");
        QVERIFY(rail && contents);
        QTRY_COMPARE(rail->widget(0)->width(), railWidth);
        QTRY_COMPARE(contents->widget(0)->width(), outlineWidth);
    }

    void previewsReadableTablesAndMedia()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QImage reference(1600, 300, QImage::Format_RGB32);
        reference.fill(QColor("#edfade"));
        {
            QPainter painter(&reference);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(QColor("#20834a"), 8));
            painter.drawLine(350, 150, 1250, 150);
            painter.setBrush(QColor("#103d33"));
            painter.drawEllipse(QPoint(340, 150), 72, 72);
            painter.drawEllipse(QPoint(800, 150), 72, 72);
            painter.drawEllipse(QPoint(1260, 150), 72, 72);
        }
        QVERIFY(reference.save(temp.filePath("reference.png")));
        const QString markdown = QStringLiteral(
            "# یادداشت پژوهشی — Openit\n\n"
            "| مرحله | شناسه | Status | Owner | Type | Count | Notes |\n"
            "| --- | --- | :---: | --- | --- | ---: | --- |\n"
            "| ورود داده | A-01 | Ready | Team A | PNG | 120 | Checked against the original reference |\n"
            "| مرور نتیجه | B-02 | Review | Team B | SVG | 28 | Confirm the result with the second dataset |\n\n"
            "![Reference](reference.png)\n\n"
            "```mermaid\nflowchart LR\n"
            "A[ورود داده و بررسی منابع اولیه پژوهش] -->|اعتبارسنجی| B[آماده‌سازی داده برای تحلیل]\n"
            "B --> C[Review in Openit]\n```\n");
        const QString path = temp.filePath("research.md");
        QVERIFY(writeFile(path, markdown.toUtf8()));
        MainWindow window(temp.filePath("profile"));
        window.resize(1200, 780);
        QVERIFY(window.openDocument(path));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *mode = window.findChild<QAction *>("documentPreviewMode");
        QVERIFY(mode);
        mode->trigger();
        auto *preview = window.activeMarkdown()->preview;
        auto *doc = preview->document();
        const auto imageFormat = [doc](const QString &name) {
            for (auto block = doc->begin(); block.isValid(); block = block.next()) {
                for (auto fragment = block.begin(); !fragment.atEnd(); ++fragment) {
                    const auto format = fragment.fragment().charFormat();
                    if (format.isImageFormat() && format.toImageFormat().name().startsWith(name))
                        return format.toImageFormat();
                }
            }
            return QTextImageFormat();
        };
        const auto tableFormat = [doc]() {
            for (auto *frame : doc->rootFrame()->childFrames()) {
                if (auto *table = qobject_cast<QTextTable *>(frame))
                    return table->format();
            }
            return QTextTableFormat();
        };
        QTRY_VERIFY(imageFormat("reference.png").width() > 500);
        QTRY_VERIFY(imageFormat("openit-diagram:").width() > 0);
        const auto wideImage = imageFormat("reference.png");
        QVERIFY(wideImage.width() < reference.width());
        QVERIFY(qAbs(wideImage.width() / wideImage.height() - 1600.0 / 300) < 0.05);
        QCOMPARE(tableFormat().headerRowCount(), 1);
        QCOMPARE(tableFormat().columnWidthConstraints().size(), 7);
        QVERIFY(tableFormat().cellPadding() >= 6);

        window.setAppearance("light");
        const QUrl diagramUrl(imageFormat("openit-diagram:").name());
        const auto diagramImage = [doc, &diagramUrl] {
            return doc->resource(QTextDocument::ImageResource, diagramUrl).value<QImage>();
        };
        QTRY_VERIFY(!diagramImage().isNull());
        const QImage lightDiagram = diagramImage();
        window.setAppearance("dark");
        QTRY_VERIFY(!diagramImage().isNull() && diagramImage() != lightDiagram);
        QCOMPARE(QUrl(imageFormat("openit-diagram:").name()), diagramUrl);

        const QString captures = qEnvironmentVariable("OPENIT_CAPTURE_DIR");
        if (!captures.isEmpty()) {
            QVERIFY(QDir().mkpath(captures));
            for (const QString &appearance : { QStringLiteral("light"), QStringLiteral("dark") }) {
                window.setAppearance(appearance);
                QTest::qWait(35);
                QVERIFY(window.grab().save(QDir(captures).filePath("openit-rich-preview-" + appearance + ".png")));
            }
        }

        window.resize(640, 520);
        QTRY_VERIFY(imageFormat("reference.png").width() < wideImage.width() - 100);
        QTRY_VERIFY(preview->horizontalScrollBar()->maximum() > 0);
        const auto narrowImage = imageFormat("reference.png");
        QVERIFY(qAbs(narrowImage.width() / narrowImage.height() - 1600.0 / 300) < 0.05);
        QCOMPARE(window.activeMarkdown()->source(), markdown);
        QCOMPARE(readFile(path), markdown.toUtf8());
    }

    void chatGptSidebarSelectionAndMarkdownActions()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString original = QStringLiteral("# یادگیری\n\nمتن آموزشی برای پرسش.\n");
        const QString path = temp.filePath("notes.md");
        QVERIFY(writeFile(path, original.toUtf8()));
        MainWindow window(temp.filePath("profile"));
        QVERIFY(window.openDocument(path));
        window.resize(1200, 780);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *action = window.findChild<QAction *>("chatGptAction");
        auto *sidebar = window.findChild<ChatGptSidebar *>();
        auto *sparkles = window.findChild<QToolButton *>("chatGptButton");
        auto *workspaceSelector = window.findChild<QToolButton *>("workspaceSelector");
        QVERIFY(action && sidebar && sparkles && workspaceSelector);
        QVERIFY(!sparkles->icon().isNull());
        QCOMPARE(sparkles->parentWidget(), workspaceSelector->parentWidget());
        QVERIFY(!sidebar->isVisible());
        auto *pane = window.activeMarkdown();
        QVERIFY(pane);
        auto editorSelection = pane->editor->document()->find(QStringLiteral("متن آموزشی"));
        QVERIFY(editorSelection.hasSelection());
        pane->editor->setTextCursor(editorSelection);
        sparkles->click();
        QTRY_VERIFY(sidebar->isVisible());
        auto *context = sidebar->findChild<QLabel *>("chatGptContextText");
        auto *signIn = sidebar->findChild<QPushButton *>("chatGptSignIn");
        auto *signOut = sidebar->findChild<QToolButton *>("chatGptSignOut");
        auto *generate = sidebar->findChild<QPushButton *>("chatGptGenerate");
        auto *insert = sidebar->findChild<QPushButton *>("chatGptInsert");
        auto *newMarkdown = sidebar->findChild<QPushButton *>("chatGptNewMarkdown");
        auto *replace = sidebar->findChild<QPushButton *>("chatGptReplaceSelection");
        auto *web = sidebar->findChild<QCheckBox *>("chatGptUseWeb");
        auto *newChat = sidebar->findChild<QToolButton *>("chatGptNewChat");
        auto *attachFile = sidebar->findChild<QToolButton *>("chatGptAttachFiles");
        auto *profileButton = sidebar->findChild<QToolButton *>("chatGptProfile");
        QVERIFY(context && signIn && signOut && generate && insert && newMarkdown && replace && web && newChat);
        QVERIFY(attachFile && profileButton && attachFile->isEnabled());
        QVERIFY(!web->isChecked());
        QVERIFY(sidebar->findChild<QPushButton *>("chatGptContentMode"));
        QVERIFY(sidebar->findChild<QPushButton *>("chatGptQuestionMode"));
        QVERIFY(generate->parentWidget()->rect().contains(generate->geometry()));
        QCOMPARE(context->text(), QStringLiteral("متن آموزشی"));
        QVERIFY(!generate->isEnabled());

        QDesktopServices::setUrlHandler("https", this, "captureChatGptSignIn");
        const auto restoreBrowser = qScopeGuard([] { QDesktopServices::unsetUrlHandler("https"); });
        chatGptSignInUrl.clear();
        signIn->click();
        QTRY_COMPARE(chatGptSignInUrl.host(), QStringLiteral("auth.openai.com"));
        const QUrlQuery oauth(chatGptSignInUrl);
        QCOMPARE(oauth.queryItemValue("client_id"), QStringLiteral("dynamic_agent_client"));
        QCOMPARE(oauth.queryItemValue("code_challenge_method"), QStringLiteral("S256"));
        QVERIFY(!oauth.queryItemValue("state").isEmpty());
        QVERIFY(!oauth.queryItemValue("nonce").isEmpty());
        QVERIFY(oauth.queryItemValue("scope", QUrl::FullyDecoded).contains("chatgpt.tokens.use.direct"));
        QTRY_VERIFY(signOut->isVisible());
        const QUrl callback(oauth.queryItemValue("redirect_uri", QUrl::FullyDecoded));
        QCOMPARE(callback.host(), QStringLiteral("127.0.0.1"));
        QNetworkAccessManager browser;
        const auto decline = [&](const QString &state) {
            QUrl target = callback;
            QUrlQuery query;
            query.addQueryItem("state", state);
            query.addQueryItem("error", "access_denied");
            target.setQuery(query);
            return browser.get(QNetworkRequest(target));
        };
        auto *wrongState = decline("unrelated-state");
        QTRY_VERIFY(wrongState->isFinished());
        QVERIFY(signOut->isVisible());
        auto *denied = decline(oauth.queryItemValue("state"));
        QTRY_VERIFY(denied->isFinished());
        QTRY_VERIFY(signIn->isVisible());
        const auto callbackHtml = denied->readAll();
        QVERIFY(callbackHtml.contains("data:image/svg+xml;base64,"));
        QVERIFY(callbackHtml.contains("history.replaceState"));
        QVERIFY(!callbackHtml.contains(oauth.queryItemValue("state").toUtf8()));
        QVERIFY(denied->rawHeader("Content-Security-Policy").contains("frame-ancestors 'none'"));

        QTimer::singleShot(0, &window, [&window, &path] {
            if (auto *dialog = window.findChild<QFileDialog *>()) {
                QTimer::singleShot(2000, dialog, &QDialog::reject);
                dialog->selectFile(path);
                QMetaObject::invokeMethod(dialog, "accept");
            }
        });
        attachFile->click();
        auto *removeFile = sidebar->findChild<QToolButton *>("chatGptRemoveAttachment");
        QVERIFY(removeFile && removeFile->isVisible());
        removeFile->click();
        QTRY_VERIFY(sidebar->findChild<QToolButton *>("chatGptRemoveAttachment") == nullptr);

        auto previewSelection = pane->preview->document()->find(QStringLiteral("برای پرسش"));
        QVERIFY(previewSelection.hasSelection());
        pane->preview->setTextCursor(previewSelection);
        QCOMPARE(context->text(), QStringLiteral("برای پرسش"));
        const QString result = QStringLiteral("## درس‌نامه\n\nیک مثال برای یادگیری.\n");
        sidebar->setAccount("Demo account", true, false);
        QVERIFY(profileButton->isVisible() && profileButton->width() == profileButton->height());
        QVERIFY(profileButton->menu() && profileButton->menu()->findChild<QAction *>("chatGptProfileSignOut"));
        QVERIFY(!signIn->isVisible());
        QVERIFY(generate->isEnabled());
        sidebar->setGenerating(true);
        sidebar->setOutput(result.left(12), false);
        QVERIFY(!insert->isEnabled());
        QVERIFY(!newMarkdown->isEnabled());
        sidebar->setGenerating(false);
        sidebar->setOutput(result, true);
        sidebar->setStatus("Response ready.");
        QVERIFY(insert->isEnabled());
        QVERIFY(newMarkdown->isEnabled());

        const QString captures = qEnvironmentVariable("OPENIT_CAPTURE_DIR");
        if (!captures.isEmpty()) {
            QVERIFY(QDir().mkpath(captures));
            QVERIFY(writeFile(QDir(captures).filePath("openit-sign-in.html"), callbackHtml));
            for (const QString &mode : { QStringLiteral("light"), QStringLiteral("dark") }) {
                window.setAppearance(mode);
                QTest::qWait(60);
                QVERIFY(window.grab().save(QDir(captures).filePath("openit-chatgpt-" + mode + ".png")));
            }
        }

        insert->click();
        QCOMPARE(pane->source(), original + u'\n' + result);
        pane->editor->undo();
        QCOMPARE(pane->source(), original);
        QCOMPARE(readFile(path), original.toUtf8());

        window.findChild<QAction *>("documentSourceMode")->trigger();
        pane->editor->setTextCursor(pane->editor->document()->find(QStringLiteral("متن آموزشی")));
        sidebar->setOutput(QStringLiteral("توضیح تازه"), true);
        QTRY_VERIFY(replace->isEnabled());
        replace->click();
        QCOMPARE(pane->source(), QString(original).replace(QStringLiteral("متن آموزشی"), QStringLiteral("توضیح تازه")));
        pane->editor->undo();
        QCOMPARE(pane->source(), original);
        sidebar->setOutput(result, true);

        const QString newPath = temp.filePath("lesson.md");
        QTimer::singleShot(0, &window, [&window, newPath] {
            auto *dialog = window.findChild<QFileDialog *>();
            if (dialog) {
                QTimer::singleShot(2000, dialog, &QDialog::reject);
                dialog->selectFile(newPath);
                QMetaObject::invokeMethod(dialog, "accept");
            }
        });
        newMarkdown->click();
        QVERIFY(window.activeMarkdown() != pane);
        QCOMPARE(window.activeMarkdown()->source(), result);
        QCOMPARE(readFile(newPath), result.toUtf8());

        window.resize(640, 450);
        auto *workspace = window.findChild<QFrame *>("workspaceIsland");
        QVERIFY(workspace);
        QTRY_VERIFY(!workspace->isVisible());
        QCOMPARE(window.size(), QSize(640, 450));
        QVERIFY(generate->parentWidget()->rect().contains(generate->geometry()));
        sidebar->setConversation({ { "First prompt", "First reply" } });
        QVERIFY(sidebar->findChild<QToolButton *>("chatGptHistoryButton")->isVisible());
        newChat->click();
        QVERIFY(sidebar->outputMarkdown().isEmpty());
        QVERIFY(sidebar->findChild<QToolButton *>("chatGptHistoryButton")->isHidden());
        action->trigger();
        QTRY_VERIFY(workspace->isVisible() && !sidebar->isVisible());
    }

    void welcomePageFitsAndReopensRecentFiles_data()
    {
        QTest::addColumn<QString>("language");
        QTest::newRow("English") << QStringLiteral("en");
        QTest::newRow("Persian") << QStringLiteral("fa");
    }

    void welcomePageFitsAndReopensRecentFiles()
    {
        QFETCH(QString, language);
        applyInterfaceLanguage(*qApp, language);
        const auto restoreLanguage = qScopeGuard([] { applyInterfaceLanguage(*qApp, "en"); });
        const QString suffix = language == "fa" ? "-fa.png" : ".png";
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString profile = temp.filePath("profile");
        QStringList paths;
        for (const auto &name : { QStringLiteral("Project notes.md"), QStringLiteral("Overview.html"),
                                 QStringLiteral("parse_documents.py"),
                                 QStringLiteral("یادداشت‌های بررسی پروژه - A very long reference filename for the "
                                                "welcome screen at the smallest supported window width.md") }) {
            const QString path = temp.filePath(name);
            QVERIFY(writeFile(path, sample.toUtf8()));
            paths.append(path);
        }
        QSettings prefs(QDir(profile).filePath("preferences.ini"), QSettings::IniFormat);
        prefs.setValue("files/recent", paths);
        prefs.setValue("appearance/theme", "light");
        prefs.sync();

        MainWindow window(profile);
        window.resize(1200, 780);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *page = window.findChild<QScrollArea *>("welcomePage");
        auto *logo = window.findChild<QWidget *>("welcomeLogo");
        auto *title = window.findChild<QLabel *>("emptyTitle");
        auto *hint = window.findChild<QLabel *>("emptyHint");
        auto *open = window.findChild<QPushButton *>("homeOpen");
        auto *sampleButton = window.findChild<QPushButton *>("homeSample");
        auto *heading = window.findChild<QLabel *>("recentHeading");
        QVERIFY(page && logo && title && hint && open && sampleButton && heading);
        if (language == "fa")
            QCOMPARE(hint->text(), QStringLiteral("سندی باز کنید یا فایل را اینجا رها کنید."));
        const auto cards = page->findChildren<QPushButton *>("recentFileCard");
        QCOMPARE(cards.size(), paths.size());
        const auto bounds = [page](const QWidget *widget) {
            return QRect(widget->mapTo(page->viewport(), QPoint()), widget->size());
        };
        const QString captures = qEnvironmentVariable("OPENIT_CAPTURE_DIR");
        for (const QString &mode : { QStringLiteral("light"), QStringLiteral("dark") }) {
            window.setAppearance(mode);
            QTRY_VERIFY(bounds(cards.first()).bottom() < bounds(cards.at(1)).top());
            QTRY_COMPARE(page->verticalScrollBar()->maximum(), 0);
            QVERIFY(page->viewport()->rect().contains(bounds(logo)));
            QVERIFY(bounds(logo).bottom() < bounds(title).top());
            QVERIFY(bounds(title).bottom() < bounds(hint).top());
            QVERIFY(hint->height() >= hint->heightForWidth(hint->width()));
            QVERIFY(bounds(hint).bottom() < bounds(open).top());
            QVERIFY(bounds(open).bottom() < bounds(heading).top());
            QVERIFY(!bounds(open).intersects(bounds(sampleButton)));
            QVERIFY(page->viewport()->rect().contains(bounds(cards.last())));
            const QImage screenshot = window.grab().toImage();
            const auto logoPixel = [&](const QPoint &point) {
                return screenshot.pixelColor(logo->mapTo(&window, point) * screenshot.devicePixelRatio());
            };
            QCOMPARE(logoPixel({ 18, 7 }), logoPixel({ 18, -5 }));
            QCOMPARE(logoPixel({ 72, 28 }), QColor(mode == "dark" ? "#edfade" : "#103d33"));
            for (int i = 0; i < cards.size(); ++i) {
                auto *card = cards.at(i);
                if (i > 0)
                    QVERIFY(bounds(cards.at(i - 1)).bottom() < bounds(card).top());
                auto *name = card->findChild<QLabel *>("recentFileName");
                auto *path = card->findChild<QLabel *>("recentFilePath");
                QVERIFY(name && path);
                QVERIFY(card->rect().contains(name->geometry()));
                QVERIFY(card->rect().contains(path->geometry()));
                QVERIFY(name->geometry().bottom() < path->geometry().top());
                QCOMPARE(path->text(), QDir::toNativeSeparators(paths.at(i)));
                QCOMPARE(card->toolTip(), path->text());
            }
            if (!captures.isEmpty()) {
                QVERIFY(QDir().mkpath(captures));
                QVERIFY(screenshot.save(QDir(captures).filePath("openit-home-" + mode + suffix)));
            }
        }

        window.resize(window.minimumSize());
        QTRY_VERIFY(page->verticalScrollBar()->maximum() > 0);
        QCOMPARE(window.size(), QSize(640, 450));
        QCOMPARE(page->horizontalScrollBar()->maximum(), 0);
        QVERIFY(page->viewport()->rect().contains(bounds(hint)));
        QVERIFY(page->viewport()->rect().contains(bounds(open)));
        QVERIFY(page->viewport()->rect().contains(bounds(sampleButton)));
        QVERIFY(bounds(hint).bottom() < bounds(open).top());
        const QString initialHint = hint->text();
        hint->setText((initialHint + u' ').repeated(5).trimmed());
        QTRY_VERIFY(hint->heightForWidth(hint->width()) > hint->fontMetrics().height());
        QTRY_VERIFY(hint->height() >= hint->heightForWidth(hint->width()));
        QVERIFY(bounds(hint).bottom() < bounds(open).top());
        hint->setText(initialHint);
        QTRY_VERIFY(hint->height() < hint->fontMetrics().height() * 2);
        if (!captures.isEmpty())
            QVERIFY(window.grab().save(QDir(captures).filePath("openit-home-narrow" + suffix)));

        page->ensureWidgetVisible(cards.last(), 0, 0);
        QVERIFY(page->viewport()->rect().contains(bounds(cards.last())));
        QTest::mouseClick(cards.last(), Qt::LeftButton);
        QTRY_VERIFY(window.activeMarkdown());
        QCOMPARE(window.activeMarkdown()->file.path(), QFileInfo(paths.last()).canonicalFilePath());
        QVERIFY(window.closeAllDocuments());
        QTRY_COMPARE(page->findChildren<QPushButton *>("recentFileCard").size(), paths.size());
        auto *latest = page->findChild<QPushButton *>("recentFileCard");
        QCOMPARE(latest->accessibleName(), QFileInfo(paths.last()).fileName());
        latest->setFocus();
        QTest::keyClick(latest, Qt::Key_Return);
        QTRY_VERIFY(window.activeMarkdown());
        QCOMPARE(window.activeMarkdown()->file.path(), QFileInfo(paths.last()).canonicalFilePath());
    }

    void opensHtmlByDropAndSwitchesViews()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath("local.xhtml");
        const QByteArray source = "<!doctype html><html><head><link rel='stylesheet' href='a.css'></head>"
            "<body><h1>Local page</h1><p class='accent'>Styled text</p><img src='local.png'>"
            "<script>document.write('Script output')</script></body></html>";
        QVERIFY(writeFile(path, source));
        QVERIFY(writeFile(temp.filePath("a.css"), ".accent { color: #b92345; font-weight: bold; }"));
        QImage local(6, 8, QImage::Format_ARGB32);
        local.fill(Qt::green);
        QVERIFY(local.save(temp.filePath("local.png")));
        MainWindow window(temp.filePath("profile"));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QMimeData urls;
        urls.setUrls({QUrl::fromLocalFile(path)});
        QDragEnterEvent enter(QPoint(15, 15), Qt::CopyAction, &urls, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(15, 15), Qt::CopyAction, &urls, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &drop);
        auto *pane = window.activeMarkdown();
        QVERIFY(pane && pane->renderedHtml());
        QCOMPARE(pane->source().toUtf8(), source);
        auto *document = pane->preview->document();
        const auto styled = document->find("Styled text");
        QVERIFY(!styled.isNull());
        QCOMPARE(styled.charFormat().foreground().color(), QColor("#b92345"));
        QVERIFY(!document->toPlainText().contains("Script output"));
        const auto image = document->resource(QTextDocument::ImageResource,
            QUrl::fromLocalFile(temp.filePath("local.png")));
        QVERIFY(image.isValid());
        auto *showSource = window.findChild<QAction *>("documentSourceMode");
        auto *showPreview = window.findChild<QAction *>("documentPreviewMode");
        QVERIFY(showSource && showPreview);
        showSource->trigger();
        QVERIFY(pane->editor->isVisible());
        QVERIFY(!pane->preview->isVisible());
        showPreview->trigger();
        QVERIFY(pane->preview->isVisible());
        QVERIFY(!pane->editor->isVisible());
    }

    void exposesOfficeToolbar()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        OfficeSheet sheet;
        sheet.name = "Sheet 1";
        sheet.rows = 3;
        sheet.columns = 3;
        sheet.cells.insert(officeCellKey(0, 0), {QStringLiteral("شرح کالا"), {}, false});
        sheet.cells.insert(officeCellKey(0, 1), {QStringLiteral("مقدار"), {}, false});
        sheet.cells.insert(officeCellKey(1, 0), {QStringLiteral("دفتر"), {}, false});
        sheet.cells.insert(officeCellKey(1, 1), {QStringLiteral("12"), {}, false, OfficeCellType::Number});
        sheet.cells.insert(officeCellKey(2, 1), {{}, QStringLiteral("SUM(B2:B2)"), true});
        const QString xlsx = temp.filePath("Example.xlsx");
        const QString docx = temp.filePath("Example.docx");
        QString error;
        QVERIFY2(writeOfficeWorkbook(xlsx, {sheet}, &error), qPrintable(error));
        QVERIFY2(writeOfficeDocument(docx, QStringLiteral("Openit document"), &error), qPrintable(error));
        MainWindow window(temp.filePath("profile"));
        window.resize(1200, 780);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *standard = window.findChild<QFrame *>("documentTools");
        QVERIFY(standard && standard->isVisible());
        QVERIFY(window.openDocument(xlsx));
        auto *office = window.findChild<QFrame *>("officeDocumentTools");
        QVERIFY(office && office->isVisible() && standard->isVisible());
        QCOMPARE(office->parentWidget()->objectName(), QStringLiteral("officeViews"));
        QVERIFY(office->property("workbookTools").toBool());
        QCOMPARE(office->frameWidth(), 0);
        const auto hasCommand = [](const QFrame *office, const QString &name) {
            for (auto *button : office->findChildren<QToolButton *>())
                if (button->defaultAction() && button->defaultAction()->objectName() == name)
                    return !button->icon().isNull();
            return false;
        };
        QVERIFY(hasCommand(office, "officeAddRow"));
        QVERIFY(hasCommand(office, "officeAddColumn"));
        QVERIFY(hasCommand(office, "officeFormula"));
        QVERIFY(hasCommand(office, "officeAddSheet"));
        const QString captures = qEnvironmentVariable("OPENIT_CAPTURE_DIR");
        if (!captures.isEmpty()) {
            QVERIFY(QDir().mkpath(captures));
            for (const QString &mode : { QStringLiteral("light"), QStringLiteral("dark") }) {
                window.setAppearance(mode);
                QTest::qWait(100);
                QCOMPARE(office->frameWidth(), 0);
                QVERIFY(window.grab().save(QDir(captures).filePath("openit-workbook-tools-" + mode + ".png")));
            }
        }
        window.resize(640, 500);
        auto *more = office->findChild<QToolButton *>("moreOfficeDocumentTools");
        QTRY_VERIFY(more && more->isVisible() && more->menu() && !more->menu()->actions().isEmpty());
        window.resize(1200, 780);
        QVERIFY(window.openDocument(docx));
        auto *documentTabs = window.findChild<QTabWidget *>("documentTabs");
        QVERIFY(documentTabs && documentTabs->currentWidget());
        auto *wordTools = documentTabs->currentWidget()->findChild<QFrame *>("officeDocumentTools");
        QVERIFY(wordTools && wordTools->isVisible() && !office->isVisible() && standard->isVisible());
        QVERIFY(!wordTools->property("workbookTools").toBool());
        QVERIFY(hasCommand(wordTools, "officeSaveCopy"));
        QVERIFY(!hasCommand(wordTools, "officeAddRow"));
        if (!captures.isEmpty()) {
            QTest::qWait(100);
            QVERIFY(window.grab().save(QDir(captures).filePath("openit-word-tools.png")));
        }
        QVERIFY(window.closeAllDocuments());
        QVERIFY(standard->isVisible());
    }

    void appearanceDropdownsWorkInBothThemes()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString profile = temp.filePath("profile");
        MainWindow window(profile);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QSettings settings(QDir(profile).filePath("preferences.ini"), QSettings::IniFormat);
        const QString captures = qEnvironmentVariable("OPENIT_CAPTURE_DIR");
        if (!captures.isEmpty())
            QVERIFY(QDir().mkpath(captures));

        for (const QString &mode : { QStringLiteral("light"), QStringLiteral("dark") }) {
            window.setAppearance(mode);
            QTimer deadline;
            deadline.setSingleShot(true);
            connect(&deadline, &QTimer::timeout, &window, [] {
                if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                    dialog->reject();
            });
            deadline.start(7000);
            QTimer::singleShot(0, &window, [&] {
                auto *panel = window.findChild<QDialog *>("openitAppearance");
                QVERIFY(panel && panel->isVisible());
                const auto close = qScopeGuard([panel] { panel->reject(); });
                const auto choices = panel->findChildren<QComboBox *>();
                QCOMPARE(choices.size(), 6);
                for (auto *choice : choices) {
                    QVERIFY(choice->property("openitChoice").toBool());
                    QCOMPARE(choice->view()->objectName(), QStringLiteral("openitChoiceList"));
                }
                auto *theme = panel->findChild<QComboBox *>("appearanceMode");
                auto *accent = panel->findChild<QComboBox *>("appearanceAccentPreset");
                QVERIFY(theme && accent);
                QCOMPARE(theme->currentData().toString(), mode);
                for (int i = 0; i < accent->count(); ++i)
                    QVERIFY(!accent->itemIcon(i).isNull());

                QTest::mouseClick(accent, Qt::LeftButton);
                QTRY_VERIFY(accent->view()->isVisible());
                auto *popup = accent->view()->window();
                QCOMPARE(popup->objectName(), QStringLiteral("openitChoicePopup"));
                QCOMPARE(popup->windowType(), Qt::Popup);
                if (!captures.isEmpty()) {
                    QTest::qWait(35);
                    const QRect dialogRect(panel->mapToGlobal(QPoint(0, 0)), panel->size());
                    const QRect popupRect(popup->mapToGlobal(QPoint(0, 0)), popup->size());
                    const QRect bounds = dialogRect.united(popupRect);
                    const qreal scale = panel->devicePixelRatioF();
                    QPixmap image(bounds.size() * scale);
                    image.setDevicePixelRatio(scale);
                    image.fill(panel->palette().color(QPalette::Window));
                    {
                        QPainter painter(&image);
                        painter.drawPixmap(dialogRect.topLeft() - bounds.topLeft(), panel->grab());
                        painter.drawPixmap(popupRect.topLeft() - bounds.topLeft(), popup->grab());
                    }
                    QVERIFY(image.save(QDir(captures).filePath("openit-appearance-dropdown-" + mode + ".png")));
                }
                QTest::keyClick(accent->view(), Qt::Key_Escape);
                QTRY_VERIFY(!accent->view()->isVisible());
                QCOMPARE(accent->currentIndex(), 0);

                panel->setLayoutDirection(Qt::RightToLeft);
                QStyleOptionComboBox style;
                style.initFrom(theme);
                QCOMPARE(style.direction, Qt::RightToLeft);
                const auto arrow = theme->style()->subControlRect(QStyle::CC_ComboBox, &style,
                    QStyle::SC_ComboBoxArrow, theme);
                QVERIFY(arrow.center().x() < theme->rect().center().x());
                theme->setFocus();
                QTest::keyClick(theme, Qt::Key_Space);
                QTRY_VERIFY(theme->view()->isVisible());
                QTest::keyClick(theme->view(), Qt::Key_Home);
                QTest::keyClick(theme->view(), Qt::Key_Return);
                QTRY_COMPARE(theme->currentData().toString(), QStringLiteral("system"));
            });
            QVERIFY(!chooseAppearance(settings, &window));
            QCOMPARE(settings.value("appearance/theme").toString(), mode);
        }
    }

    void workspaceSelectorChrome()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        MainWindow window(temp.filePath("profile"));
        window.resize(1200, 780);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *trigger = window.findChild<QToolButton *>("workspaceSelector");
        QVERIFY(trigger && trigger->isVisible() && trigger->menu());
        const QString captures = qEnvironmentVariable("OPENIT_CAPTURE_DIR");
        if (!captures.isEmpty())
            QVERIFY(QDir().mkpath(captures));
        for (const QString &mode : { QStringLiteral("light"), QStringLiteral("dark") }) {
            window.setAppearance(mode);
            auto *menu = trigger->menu();
            menu->popup(trigger->mapToGlobal(QPoint(0, trigger->height())));
            QTRY_VERIFY(menu->isVisible());
            auto *workspace = menu->findChild<QComboBox *>("workspaceSelect");
            auto *session = menu->findChild<QComboBox *>("sessionSelect");
            QVERIFY(workspace && workspace->isVisible() && session && session->isVisible());
            QCOMPARE(workspace->currentText(), QStringLiteral("Default workspace"));
            QCOMPARE(session->currentText(), QStringLiteral("General"));
            if (!captures.isEmpty()) {
                QTest::qWait(35);
                QVERIFY(menu->grab().save(QDir(captures).filePath("openit-workspace-menu-" + mode + ".png")));
            }
            menu->hide();
        }
    }

    void narrowToolbarAndHorizontalTabs()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString profile = temp.filePath("profile");
        QSettings prefs(QDir(profile).filePath("preferences.ini"), QSettings::IniFormat);
        prefs.setValue("view/verticalTabs", false);
        prefs.sync();
        MainWindow window(profile);
        window.resize(640, 450);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *bar = window.findChild<QTabBar *>("horizontalDocuments");
        auto *toolbar = window.findChild<QFrame *>("documentTools");
        auto *more = window.findChild<QToolButton *>("moreDocumentTools");
        auto *open = window.findChild<QToolButton *>("openButton");
        auto *tabs = window.findChild<QTabWidget *>("documentTabs");
        QVERIFY(bar && toolbar && more && open && tabs);
        QCOMPARE(window.size(), QSize(640, 450));
        QTRY_VERIFY(open->isVisible());
        QTRY_VERIFY(more->isVisible());
        QVERIFY(toolbar->rect().contains(more->geometry()));
        QVERIFY(!more->icon().isNull());

        auto *applicationMenu = window.findChild<QWidget *>("applicationMenuPopup");
        QVERIFY(applicationMenu);
        QTest::keyClick(&window, Qt::Key_F10);
        QTRY_VERIFY(applicationMenu->isVisible());
        QVERIFY(applicationMenu->focusWidget());
        QTest::keyClick(applicationMenu->focusWidget(), Qt::Key_Escape);
        QTRY_VERIFY(!applicationMenu->isVisible());

        for (int i = 0; i < 7; ++i) {
            const QString path = temp.filePath(QStringLiteral("Long document name %1.md").arg(i));
            QVERIFY(writeFile(path, sample.toUtf8()));
            QVERIFY(window.openDocument(path));
        }
        QCOMPARE(bar->count(), 7);
        QCOMPARE(bar->currentIndex(), tabs->currentIndex());
        const QString first = tabs->tabText(0);
        bar->moveTab(0, 3);
        QCOMPARE(bar->tabText(3), first);
        QCOMPARE(tabs->tabText(3), first);
        const int active = bar->currentIndex();
        auto *close = qobject_cast<QToolButton *>(bar->tabButton(active, QTabBar::RightSide));
        QVERIFY(close && !close->icon().isNull());
        QTRY_VERIFY(close->isVisible());
        for (int i = 0; i < bar->count(); ++i)
            if (i != active)
                QVERIFY(bar->tabButton(i, QTabBar::RightSide)->isHidden());
        QCOMPARE(close->accessibleName(), QStringLiteral("Close tab: %1").arg(bar->tabText(active)));
        QTest::mouseClick(close, Qt::LeftButton);
        QCOMPARE(bar->count(), 6);
        QCOMPARE(tabs->count(), 6);

        auto *overflow = more->menu();
        QAction *focus = nullptr;
        for (auto *action : overflow->actions())
            if (action->shortcut() == QKeySequence(Qt::Key_F8))
                focus = action;
        QVERIFY(focus);
        overflow->popup(more->mapToGlobal(QPoint(0, more->height())));
        QTRY_VERIFY(overflow->isVisible());
        overflow->setActiveAction(focus);
        QTest::keyClick(overflow, Qt::Key_Return);
        QTRY_VERIFY(!toolbar->isVisible());
        QTRY_VERIFY(!overflow->isVisible());
        QTest::keyClick(window.activeMarkdown()->preview, Qt::Key_Escape);
        QTRY_VERIFY(toolbar->isVisible());
        window.resize(1460, 750);
        QTRY_VERIFY(!more->isVisible());
        window.resize(640, 450);
        QTRY_VERIFY(more->isVisible());

        const QString captures = qEnvironmentVariable("OPENIT_CAPTURE_DIR");
        if (!captures.isEmpty()) {
            window.setAppearance("dark");
            QTest::qWait(100);
            QVERIFY(window.grab().save(QDir(captures).filePath("openit-narrow-tabs.png")));
        }
    }

    void additionalTextFormats()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        MainWindow window(temp.filePath("profile"));
        const QList<QPair<QString, QByteArray>> inputs = {
            { "Example.kt", "fun main() = println(\"Hello\")\r\n" },
            { "Dockerfile", "FROM scratch\n" },
            { "CMakeLists.txt", "project(Test)\n" },
            { "sample.custom", "plain editable text\n" }
        };
        const QStringList formats = { "KT", "DOCKERFILE", "CMAKE", "CUSTOM" };
        for (int i = 0; i < inputs.size(); ++i) {
            const QString path = temp.filePath(inputs.at(i).first);
            QVERIFY(writeFile(path, inputs.at(i).second));
            QVERIFY(window.openDocument(path));
            auto *pane = window.activeMarkdown();
            QVERIFY(pane);
            QCOMPARE(pane->formatLabel(), formats.at(i));
            pane->editor->moveCursor(QTextCursor::Start);
            pane->editor->insertPlainText(QStringLiteral("# note\n"));
            QVERIFY(window.saveDocument(pane));
            const QByteArray added = inputs.at(i).second.endsWith("\r\n") ? "# note\r\n" : "# note\n";
            QCOMPARE(readFile(path), added + inputs.at(i).second);
        }
    }

    void statusIsland()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath("Status.md");
        QVERIFY(writeFile(path, sample.toUtf8()));
        MainWindow window(temp.filePath("profile"));
        window.resize(760, 550);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *island = window.findChild<QFrame *>("statusIsland");
        auto *file = window.findChild<QLabel *>("statusFile");
        auto *position = window.findChild<QLabel *>("cursorPosition");
        auto *count = window.findChild<QLabel *>("statusCount");
        QVERIFY(island && file && position && count);
        const QPoint bottom = island->mapTo(&window, QPoint(0, island->height()));
        QVERIFY(window.height() - bottom.y() >= 7);
        QCOMPARE(file->text(), QStringLiteral("Ready"));
        QCOMPARE(position->text(), QStringLiteral("Ln 1, Col 1"));
        QCOMPARE(count->text(), QStringLiteral("0 words · 0 characters"));
        for (auto *label : { file, position, count }) {
            QVERIFY(label->isVisible());
            QVERIFY(island->rect().contains(QRect(label->mapTo(island, QPoint()), label->size())));
        }
        QVERIFY(window.openDocument(path));
        QCOMPARE(file->text(), QStringLiteral("Status.md"));
        QVERIFY(count->text().endsWith(QStringLiteral("%1 characters").arg(sample.size())));
        window.statusBar()->showMessage(QStringLiteral("Saved Status.md"));
        QCOMPARE(file->text(), QStringLiteral("Saved Status.md"));
        window.statusBar()->clearMessage();
        QCOMPARE(file->text(), QStringLiteral("Status.md"));
        QVERIFY(window.closeAllDocuments());
        QCOMPARE(file->text(), QStringLiteral("Ready"));
    }

#ifdef Q_OS_WIN
    void windowResizeAndRestore()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString profile = temp.filePath("profile");
        MainWindow window(profile);
        window.resize(900, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *maximize = window.findChild<QToolButton *>("openitMaximizeWindow");
        QVERIFY(maximize);
        const HWND handle = reinterpret_cast<HWND>(window.winId());
        const auto style = GetWindowLongPtr(handle, GWL_STYLE);
        QVERIFY(style & WS_THICKFRAME);
        QVERIFY((style & WS_CAPTION) != WS_CAPTION);

        RECT frame {};
        QVERIFY(GetWindowRect(handle, &frame));
        const LPARAM edge = MAKELPARAM(frame.left + 2, (frame.top + frame.bottom) / 2);
        QCOMPARE(SendMessage(handle, WM_NCHITTEST, 0, edge), LRESULT(HTLEFT));
        RECT client {};
        POINT origin {};
        QVERIFY(GetClientRect(handle, &client));
        QVERIFY(ClientToScreen(handle, &origin));
        const LPARAM corner = MAKELPARAM(origin.x + client.right - 2, origin.y + client.bottom - 2);
        QCOMPARE(SendMessage(handle, WM_NCHITTEST, 0, corner), LRESULT(HTBOTTOMRIGHT));

        const QRect normal = window.geometry();
        QTest::mouseClick(maximize, Qt::LeftButton);
        QTRY_VERIFY(window.isMaximized());
        QTRY_VERIFY(IsZoomed(handle));
        QTRY_COMPARE(maximize->accessibleName(), QStringLiteral("Restore window"));
        QTest::mouseClick(maximize, Qt::LeftButton);
        QTRY_VERIFY(!window.isMaximized());
        QTRY_COMPARE(window.geometry(), normal);

        QTest::mouseClick(maximize, Qt::LeftButton);
        QTRY_VERIFY(IsZoomed(handle));
        QVERIFY(window.close());
        MainWindow reopened(profile);
        reopened.show();
        QVERIFY(QTest::qWaitForWindowExposed(&reopened));
        QTRY_VERIFY(reopened.isMaximized());
        auto *restore = reopened.findChild<QToolButton *>("openitMaximizeWindow");
        QVERIFY(restore);
        QTest::mouseClick(restore, Qt::LeftButton);
        QTRY_VERIFY(!reopened.isMaximized());
        QTRY_COMPARE(reopened.geometry().size(), normal.size());
    }
#endif

    void openThroughPicker()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath("نمونهٔ انتخاب فایل.md");
        QVERIFY(writeFile(path, sample.toUtf8()));
        MainWindow window(temp.filePath("profile"));
        window.setAppearance("dark");
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QColor pickerColor;
        QVERIFY(selectFileThroughPicker(path, [&window] { QTest::keyClick(&window, Qt::Key_O, Qt::ControlModifier); },
                                        &pickerColor));
        QCOMPARE(pickerColor, openitTheme("dark").dialog);
        QVERIFY(window.activeMarkdown());
        QCOMPARE(window.activeMarkdown()->source(), sample);
    }

    void editPersianAndReopen()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath("یادداشت فارسی.md");
        QVERIFY(writeFile(path, sample.toUtf8()));
        MainWindow window(temp.filePath("profile"));
        QVERIFY(window.openDocument(path));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *pane = window.activeMarkdown();
        QVERIFY(pane);
        auto *editor = pane->editor;
        editor->setFocus();
        editor->moveCursor(QTextCursor::End);
        const int initialPosition = editor->textCursor().position();
        const auto mixed = QStringLiteral("می‌نویسم Openit 123");
        QInputMethodEvent input;
        input.setCommitString(mixed);
        QApplication::sendEvent(editor, &input);
        QCOMPARE(pane->source(), sample + mixed);
        QCOMPARE(editor->textCursor().position(), initialPosition + mixed.size());
        QTest::keyClick(editor, Qt::Key_Home);
        QTest::keyClick(editor, Qt::Key_End, Qt::ShiftModifier);
        QVERIFY(!editor->textCursor().selectedText().isEmpty());
        QTest::keyClick(editor, Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(pane->source(), sample);
        QTest::keyClick(editor, Qt::Key_Y, Qt::ControlModifier);
        QTRY_COMPARE(pane->source(), sample + mixed);
        QVERIFY(window.saveDocument(pane));
        QCOMPARE(readFile(path), (sample + mixed).toUtf8());
        QVERIFY(window.closeAllDocuments());
        QVERIFY(window.openDocument(path));
        QCOMPARE(window.activeMarkdown()->source(), sample + mixed);
        QTest::keyClick(editor = window.activeMarkdown()->editor, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
        auto *query = window.findChild<QLineEdit *>("findInput");
        QVERIFY(query);
        QTRY_VERIFY(query->isVisible());
        query->setText(QStringLiteral("پیش‌نمایش"));
        QCOMPARE(editor->textCursor().selectedText(), QStringLiteral("پیش‌نمایش"));
    }

    void taskAndTabs()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath("Tasks.md");
        QString crlf = sample;
        crlf.replace("\n", "\r\n");
        QVERIFY(writeFile(path, crlf.toUtf8()));
        MainWindow window(temp.filePath("profile"));
        QVERIFY(window.openDocument(path));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *pane = window.activeMarkdown();
        window.findChild<QAction *>("editPreview")->trigger();
        auto *preview = pane->preview;
        const auto block = preview->document()->find(QStringLiteral("بررسی پیش‌نمایش")).block();
        QVERIFY(block.isValid());
        QCOMPARE(markdownTasks(pane->source()).size(), 2);
        const QRectF marker = previewTaskMarkerRect(*preview, block);
        QVERIFY(!marker.isEmpty());
        QTest::mouseClick(preview->viewport(), Qt::LeftButton, Qt::NoModifier, marker.center().toPoint());
        QString updated = sample;
        updated.replace("- [ ] بررسی", "- [x] بررسی");
        QTRY_COMPARE(pane->source(), updated);
        QVERIFY(window.saveDocument(pane));
        QCOMPARE(readFile(path), updated.replace("\n", "\r\n").toUtf8());
        auto *tabs = window.findChild<QTabWidget *>("documentTabs");
        QVERIFY(tabs);
        for (int i = 1; i < 5; ++i) {
            const QString copy = temp.filePath(QString("Copy %1.md").arg(i));
            QVERIFY(writeFile(copy, sample.toUtf8()));
            QVERIFY(window.openDocument(copy));
        }
        QCOMPARE(tabs->count(), 5);
        QVERIFY(window.openDocument(path));
        QCOMPARE(tabs->count(), 5);
        QCOMPARE(window.activeMarkdown(), pane);
        QVERIFY(window.closeAllDocuments());
        QCOMPARE(tabs->count(), 0);
    }

    void depthAndCapture()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath("یادداشت مطالعه.md");
        const QString another = temp.filePath("Reference.md");
        QVERIFY(writeFile(path, sample.toUtf8()));
        QVERIFY(writeFile(another, sample.toUtf8()));
        const QString profile = temp.filePath("profile");
        MainWindow window(profile);
        QVERIFY(window.openDocument(another));
        QVERIFY(window.openDocument(path));
        window.resize(1200, 780);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *pane = window.activeMarkdown();
        const auto rendered = pane->preview->document()->find(QStringLiteral("یک پاراگراف فارسی")).block();
        QVERIFY(rendered.isValid());
        QCOMPARE(rendered.blockFormat().layoutDirection(), Qt::RightToLeft);
        auto *document = pane->preview->document();
        const auto firstCell = document->find(QStringLiteral("بخش")).block();
        const auto secondCell = document->find(QStringLiteral("وضعیت")).block();
        QVERIFY(firstCell.isValid() && secondCell.isValid());
        auto *table = QTextCursor(firstCell).currentTable();
        QVERIFY(table);
        QCOMPARE(QTextCursor(secondCell).currentTable(), table);
        QCOMPARE(table->cellAt(firstCell.position()).row(), table->cellAt(secondCell.position()).row());
        const auto *layout = document->documentLayout();
        QVERIFY(qAbs(layout->blockBoundingRect(firstCell).top() - layout->blockBoundingRect(secondCell).top()) <= 1.0);
        QCOMPARE(window.size(), QSize(1200, 780));
        auto *dark = window.findChild<QAction *>("appearance-dark");
        auto *light = window.findChild<QAction *>("appearance-light");
        QVERIFY(dark && light);
        pane->editor->setFocus();
        const QString captures = qEnvironmentVariable("OPENIT_CAPTURE_DIR");
        for (auto *mode : { light, dark }) {
            mode->trigger();
            QCOMPARE(mode->isChecked(), true);
            QCOMPARE(window.size(), QSize(1200, 780));
            QTest::qWait(160);
            if (!captures.isEmpty()) {
                QVERIFY(QDir().mkpath(captures));
                const QString name = mode == light ? "openit-light.png" : "openit-dark.png";
                QVERIFY(window.grab().save(QDir(captures).filePath(name)));
            }
        }
        QSettings prefs(QDir(profile).filePath("preferences.ini"), QSettings::IniFormat);
        prefs.setValue("appearance/theme", "dark");
        prefs.setValue("appearance/accent", "#c5e691");
        prefs.setValue("appearance/density", "compact");
        prefs.setValue("appearance/tabWidth", 2);
        prefs.setValue("reading/lineSpacing", 120);
        prefs.setValue("view/textSize", 17);
        prefs.sync();
        MainWindow reopened(profile);
        QVERIFY(reopened.findChild<QAction *>("appearance-dark")->isChecked());
        QCOMPARE(QApplication::palette().color(QPalette::Link), QColor("#c5e691"));
        QVERIFY(reopened.findChild<QFrame *>("documentTools")->property("compact").toBool());
        QVERIFY(reopened.openDocument(path));
        auto *reopenedPane = reopened.activeMarkdown();
        const QFontMetricsF metrics(reopenedPane->editor->font(), reopenedPane->editor);
        QCOMPARE(reopenedPane->editor->tabStopDistance(), 2 * metrics.horizontalAdvance(u' '));
        const auto paragraph = reopenedPane->preview->document()->find(QStringLiteral("یک پاراگراف فارسی")).block();
        QVERIFY(paragraph.isValid());
        QCOMPARE(paragraph.blockFormat().lineHeight(), 120.0);
    }

    void followsSystem()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        MainWindow window(temp.filePath("profile"));
        window.setAppearance("system");
        auto *hints = QGuiApplication::styleHints();
        hints->setColorScheme(Qt::ColorScheme::Light);
        const bool lightOverride = hints->colorScheme() == Qt::ColorScheme::Light;
        const auto light = QApplication::palette().color(QPalette::Window);
        hints->setColorScheme(Qt::ColorScheme::Dark);
        const bool darkOverride = hints->colorScheme() == Qt::ColorScheme::Dark;
        const auto dark = QApplication::palette().color(QPalette::Window);
        hints->unsetColorScheme();
        if (!lightOverride || !darkOverride)
            QSKIP("The platform does not implement a programmatic system color scheme transition");
        QCOMPARE(light, QColor("#f0f3ed"));
        QCOMPARE(dark, QColor("#0b1710"));
    }

    void pdfAndDiagramTabs()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath("یک فایل.pdf");
        const auto fixtureText = QStringLiteral("Openit PDF verification");
        {
            QPdfWriter writer(path);
            writer.setResolution(72);
            QPainter painter(&writer);
            QVERIFY(painter.isActive());
            // Qt can write application fonts as contours, leaving no searchable PDF text.
            painter.setFont(QFontDatabase::systemFont(QFontDatabase::GeneralFont));
            painter.drawText(100, 100, fixtureText);
        }
        MainWindow window(temp.filePath("profile"));
        QVERIFY(window.openDocument(path));
        QVERIFY(!window.activeMarkdown());
        auto *tabs = window.findChild<QTabWidget *>("documentTabs");
        QVERIFY(tabs && tabs->count() == 1);
        auto *pdf = tabs->currentWidget()->findChild<QPdfDocument *>();
        QVERIFY(pdf);
        QCOMPARE(pdf->pageCount(), 1);
        QCOMPARE(pdf->getAllText(0).text().trimmed(), fixtureText);
        auto *viewer = dynamic_cast<PdfViewer *>(tabs->currentWidget());
        QVERIFY(viewer);
        auto *pdfPages = viewer->findChild<QPdfView *>();
        QVERIFY(pdfPages);
        window.resize(1000, 720);
        window.show();
        const auto wheel = [pdfPages](int angle, int pixels, Qt::KeyboardModifiers modifiers) {
            auto *viewport = pdfPages->viewport();
            const QPoint point = viewport->rect().center();
            QWheelEvent event(point, viewport->mapToGlobal(point), QPoint(0, pixels), QPoint(0, angle),
                              Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
            QApplication::sendEvent(viewport, &event);
        };
        QCOMPARE(pdfPages->zoomMode(), QPdfView::ZoomMode::FitToWidth);
        wheel(60, 0, Qt::ControlModifier);
        QCOMPARE(pdfPages->zoomMode(), QPdfView::ZoomMode::FitToWidth);
        wheel(60, 0, Qt::ControlModifier);
        QCOMPARE(pdfPages->zoomMode(), QPdfView::ZoomMode::Custom);

        pdfPages->setZoomFactor(2.0);
        wheel(0, 20, Qt::ControlModifier);
        QCOMPARE(pdfPages->zoomFactor(), 2.0);
        wheel(0, 20, Qt::ControlModifier);
        QCOMPARE(pdfPages->zoomFactor(), 2.5);
        wheel(-120, 0, Qt::ControlModifier);
        QCOMPARE(pdfPages->zoomFactor(), 2.0);
        auto *scroll = pdfPages->verticalScrollBar();
        QTRY_VERIFY(scroll->maximum() > 0);
        scroll->setValue(0);
        wheel(-120, 0, Qt::NoModifier);
        QVERIFY(scroll->value() > 0);
        QCOMPARE(pdfPages->zoomFactor(), 2.0);

        bool truncated = false;
        const auto article = viewer->articleTextForAssistant(1000, &truncated);
        QVERIFY(article.startsWith("[PDF page 1]\n"));
        QVERIFY(article.contains(fixtureText));
        QVERIFY(!truncated);
        QVERIFY(viewer->articleTextForAssistant(24, &truncated).size() <= 24);
        QVERIFY(truncated);
        window.findChild<QAction *>("chatGptAction")->trigger();
        auto *attach = window.findChild<QCheckBox *>("chatGptAttachPdf");
        QVERIFY(attach && !attach->isHidden() && !attach->isChecked());
        attach->setChecked(true);
        const QString diagram = temp.filePath("Diagram.md");
        const auto source = QStringLiteral("# Diagram\n\n```mermaid\nflowchart TD\nA[Start] --> B[End]\n```\n");
        QVERIFY(writeFile(diagram, source.toUtf8()));
        QVERIFY(window.openDocument(diagram));
        QVERIFY(attach->isHidden() && !attach->isChecked());
        auto *pane = window.activeMarkdown();
        QVERIFY(pane);
        QCOMPARE(pane->source(), source);
        QVERIFY(pane->preview->document()->toHtml().contains("openit-diagram:/"));
        QCOMPARE(tabs->count(), 2);
        QVERIFY(window.closeAllDocuments());
    }

    void sourceFormats()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        MainWindow window(temp.filePath("profile"));
        const QString json = temp.filePath("config.json");
        const auto text = QByteArray("{\n  \"outer\": { \"enabled\": true }\n}\n");
        QVERIFY(writeFile(json, text));
        QVERIFY(window.openDocument(json));
        auto *pane = window.activeMarkdown();
        QCOMPARE(pane->formatLabel(), "JSON");
        QCOMPARE(pane->source().toUtf8(), text);
        auto *list = pane->findChild<QTreeWidget *>();
        QVERIFY(list);
        QTRY_VERIFY(!list->findItems("outer", Qt::MatchExactly | Qt::MatchRecursive).isEmpty());
        QTRY_VERIFY(!list->findItems("enabled", Qt::MatchExactly | Qt::MatchRecursive).isEmpty());

        const QString ini = temp.filePath("تنظیمات.ini");
        QVERIFY(writeFile(ini, "[first]\nvalue=one\n\n[second]\nvalue=two\n"));
        QVERIFY(window.openDocument(ini));
        pane = window.activeMarkdown();
        QCOMPARE(pane->formatLabel(), "INI");
        list = pane->findChild<QTreeWidget *>();
        QVERIFY(list);
        QTRY_VERIFY(!list->findItems("second", Qt::MatchExactly | Qt::MatchRecursive).isEmpty());

        const QString svg = temp.filePath("demo.svg");
        QVERIFY(writeFile(svg, "<svg xmlns='http://www.w3.org/2000/svg' width='30' height='20'>"
                               "<rect width='30' height='20' fill='green'/></svg>"));
        QVERIFY(window.openDocument(svg));
        pane = window.activeMarkdown();
        auto *gallery = dynamic_cast<SvgPreview *>(pane->findChild<QWidget *>("svgPreview"));
        QVERIFY(gallery && gallery->isValid());

        const QString html = temp.filePath("demo.html");
        QVERIFY(writeFile(html, "<!doctype html><h1>Preview</h1><p>Local HTML</p>"));
        QVERIFY(window.openDocument(html));
        pane = window.activeMarkdown();
        QVERIFY(pane->preview->document()->toPlainText().contains("Local HTML"));
    }

    void previewMarksKeepSource()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath("Marks.md");
        QVERIFY(writeFile(path, sample.toUtf8()));
        MainWindow window(temp.filePath("profile"));
        QVERIFY(window.openDocument(path));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *pane = window.activeMarkdown();
        const auto term = QStringLiteral("یادداشت مطالعه");
        auto match = pane->preview->document()->find(term);
        QVERIFY(!match.isNull());
        pane->preview->setTextCursor(match);
        pane->readingMarks->applyToSelection(ReadingMarks::Style::Highlight);
        QCOMPARE(pane->preview->extraSelections().size(), 1);
        QCOMPARE(pane->source(), sample);
        const QString prefix = QStringLiteral("# Added context\n\n");
        pane->editor->moveCursor(QTextCursor::Start);
        pane->editor->insertPlainText(prefix);
        QTRY_VERIFY(pane->preview->document()->toPlainText().startsWith("Added context"));
        QTRY_VERIFY(pane->preview->extraSelections().size() == 1
            && pane->preview->extraSelections().constFirst().cursor.selectedText() == term);
        pane->preview->setFocus();
        QTest::keyClick(pane->preview, Qt::Key_Z, Qt::ControlModifier);
        QTRY_VERIFY(pane->preview->extraSelections().isEmpty());
        QCOMPARE(pane->source(), prefix + sample);
        QCOMPARE(readFile(path), sample.toUtf8());
    }

    void largeDocument()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath("بزرگ.md");
        const QString large = QStringLiteral("## Heading\n\nصفحهٔ بعدی و متن English.\n\n").repeated(3500);
        QVERIFY(writeFile(path, large.toUtf8()));
        MainWindow window(temp.filePath("profile"));
        QVERIFY(window.openDocument(path));
        QCOMPARE(window.activeMarkdown()->source(), large);
        QCOMPARE(window.activeMarkdown()->preview->document()->blockCount(), 7000);
    }

    void recoverAfterTermination()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString profile = temp.filePath("drafts");
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), { "--draft-child", profile });
        QVERIFY(child.waitForStarted());
        const QString recovery = QDir(profile).filePath("recovery-v1.json");
        QTRY_VERIFY_WITH_TIMEOUT(readFile(recovery).contains(QStringLiteral("پیش‌نویس").toUtf8()), 7000);
        child.kill();
        QVERIFY(child.waitForFinished());
        MainWindow reopened(profile);
        reopened.restoreSession();
        QVERIFY(reopened.activeMarkdown());
        QCOMPARE(reopened.activeMarkdown()->source(), QStringLiteral("پیش‌نویس Openit"));
        QVERIFY(reopened.activeMarkdown()->editor->document()->isModified());
    }

    void restoresWorkspaceTabsAndTextDraftsAfterClose()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto profile = temp.filePath("profile");
        QSettings prefs(QDir(profile).filePath("preferences.ini"), QSettings::IniFormat);
        prefs.setValue("workspaceCatalog", QByteArrayLiteral(R"({"version":1,"activeWorkspace":"default","workspaces":[
            {"id":"default","name":"Default","activeSession":"default","sessions":[{"id":"default","name":"General"}]},
            {"id":"a30dc173-c4f3-46ff-aa85-9fe84a127075","name":"Research","activeSession":"default",
             "sessions":[{"id":"default","name":"General"}]}]})"));
        prefs.sync();
        const auto openWorkspace = [](MainWindow &window, int index) {
            auto *selector = window.findChild<QToolButton *>("workspaceSelector");
            if (!selector || !QMetaObject::invokeMethod(selector->menu(), "aboutToShow", Qt::DirectConnection))
                return false;
            auto *choice = selector->menu()->findChild<QComboBox *>("workspaceSelect");
            return choice && index < choice->count()
                && QMetaObject::invokeMethod(choice, "activated", Qt::DirectConnection, Q_ARG(int, index));
        };
        const auto saved = temp.filePath("original.md");
        QVERIFY(writeFile(saved, "Original"));
        const auto title = QStringLiteral("1234567890123456789👩‍💻");
        const auto text = QStringLiteral("\n  ") + title + QStringLiteral(" more text");
        {
            MainWindow window(profile);
            window.newDocument();
            auto *tabs = window.findChild<QTabWidget *>("documentTabs");
            QCOMPARE(tabs->tabText(0), QStringLiteral("New document"));
            window.activeMarkdown()->editor->insertPlainText(text);
            QCOMPARE(tabs->tabText(0), title + QStringLiteral(" •"));
            QVERIFY(openWorkspace(window, 1));
            QVERIFY(window.openDocument(saved));
            window.activeMarkdown()->editor->insertPlainText(QStringLiteral("Draft "));
            window.newDocument();
            tabs->setCurrentIndex(0);
            QTimer::singleShot(0, &window, [] {
                if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                    dialog->reject();
            });
            QVERIFY(window.close());
        }
        QCOMPARE(readFile(saved), QByteArray("Original"));
        MainWindow reopened(profile);
        reopened.restoreSession();
        auto *tabs = reopened.findChild<QTabWidget *>("documentTabs");
        QCOMPARE(tabs->count(), 2);
        QCOMPARE(tabs->currentIndex(), 0);
        QCOMPARE(reopened.activeMarkdown()->source(), QStringLiteral("Draft Original"));
        QCOMPARE(tabs->tabText(0), QStringLiteral("original.md •"));
        QCOMPARE(tabs->tabText(1), QStringLiteral("New document"));
        QVERIFY(openWorkspace(reopened, 0));
        QCOMPARE(tabs->count(), 1);
        QCOMPARE(tabs->tabText(0), title + QStringLiteral(" •"));
        QCOMPARE(reopened.activeMarkdown()->source(), text);
    }

    void restoresEditedOfficeTabsWithoutOriginalFiles()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto profile = temp.filePath("profile");
        const auto word = temp.filePath("notes.docx");
        const auto excel = temp.filePath("budget.xlsx");
        QString error;
        QVERIFY2(writeOfficeDocument(word, QStringLiteral("Original text"), &error), qPrintable(error));
        OfficeSheet sheet{QStringLiteral("Budget"), {}, 1, 1};
        sheet.cells.insert(officeCellKey(0, 0), {QStringLiteral("Original cell"), {}});
        QVERIFY2(writeOfficeWorkbook(excel, {sheet}, &error), qPrintable(error));
        {
            MainWindow window(profile);
            QVERIFY(window.openDocument(word));
            auto *text = window.findChild<QPlainTextEdit *>("officeWordText");
            QVERIFY(text);
            text->selectAll();
            text->insertPlainText(QStringLiteral("Edited text"));
            QVERIFY(window.openDocument(excel));
            auto *table = window.findChild<QTableView *>("officeSheet");
            QVERIFY(table);
            QVERIFY(table->model()->setData(table->model()->index(0, 0), QStringLiteral("Edited cell")));
            QTimer::singleShot(0, &window, [] {
                if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                    dialog->reject();
            });
            QVERIFY(window.close());
        }
        QVERIFY(QFile::rename(word, temp.filePath("original.docx")));
        QVERIFY(QFile::rename(excel, temp.filePath("original.xlsx")));
        MainWindow reopened(profile);
        reopened.restoreSession();
        auto *tabs = reopened.findChild<QTabWidget *>("documentTabs");
        QCOMPARE(tabs->count(), 2);
        QCOMPARE(tabs->currentIndex(), 1);
        auto *text = tabs->widget(0)->findChild<QPlainTextEdit *>("officeWordText");
        auto *table = tabs->widget(1)->findChild<QTableView *>("officeSheet");
        QVERIFY(text && table);
        QVERIFY(text->document()->isModified());
        QCOMPARE(text->toPlainText(), QStringLiteral("Edited text"));
        QCOMPARE(table->model()->index(0, 0).data().toString(), QStringLiteral("Edited cell"));
    }

    void verticalWordmarkAndCompactWindowControls()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        MainWindow window(temp.filePath("profile"));
        window.resize(1100, 680);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *title = window.findChild<QWidget *>("openitTitleBar");
        auto *wordmark = window.findChild<QLabel *>("openitTitleWordmark");
        auto *tabLayout = window.findChild<QToolButton *>("openitTabLayout");
        auto *caption = window.findChild<QWidget *>("openitCaptionControls");
        QVERIFY(title && wordmark && tabLayout && caption);
        QCOMPARE(wordmark->text(), QStringLiteral("OPENiT"));
        QVERIFY(wordmark->isVisible());
        QVERIFY(wordmark->testAttribute(Qt::WA_TransparentForMouseEvents));
        QCOMPARE(caption->geometry().top(), 0);
        QCOMPARE(caption->geometry().right(), title->rect().right());
        QVERIFY(caption->height() < title->height());
        tabLayout->click();
        QVERIFY(!wordmark->isVisible());
        tabLayout->click();
        QVERIFY(wordmark->isVisible());
    }

    void assistantSidebarResizesAndRestoresWidth()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString profile = temp.filePath("profile");
        MainWindow window(profile);
        window.resize(1280, 780);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *action = window.findChild<QAction *>("chatGptAction");
        auto *sidebar = window.findChild<ChatGptSidebar *>("chatGptSidebar");
        auto *columns = window.findChild<QSplitter *>("assistantColumns");
        auto *documentIsland = window.findChild<QFrame *>("workspaceIsland");
        QVERIFY(action && sidebar && columns && documentIsland);
        action->trigger();
        QTRY_VERIFY(sidebar->isVisible() && documentIsland->isVisible() && columns->handle(1)->isVisible());
        const int original = sidebar->width();
        dragSplitter(columns, -100);
        QTRY_VERIFY(sidebar->width() > original);
        const int resized = sidebar->width();
        window.resize(760, 620);
        QTRY_VERIFY(!documentIsland->isVisible() && !columns->handle(1)->isVisible());
        QTRY_COMPARE(sidebar->width(), columns->width());
        window.resize(1280, 780);
        QTRY_VERIFY(documentIsland->isVisible() && columns->handle(1)->isVisible());
        QTRY_COMPARE(sidebar->width(), resized);
        QVERIFY(window.close());

        MainWindow reopened(profile);
        // Qt's offscreen platform can clamp restored window geometry to a small virtual display.
        reopened.resize(1280, 780);
        reopened.show();
        QVERIFY(QTest::qWaitForWindowExposed(&reopened));
        auto *reopenedAction = reopened.findChild<QAction *>("chatGptAction");
        auto *reopenedSidebar = reopened.findChild<ChatGptSidebar *>("chatGptSidebar");
        QVERIFY(reopenedAction && reopenedSidebar);
        reopenedAction->trigger();
        QTRY_COMPARE(reopenedSidebar->width(), resized);
    }

private:
    QUrl chatGptSignInUrl;
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setStyle(QStyleFactory::create("Fusion"));
    QApplication::setApplicationName("OpenitNativeWidgetTest");
    const auto args = app.arguments();
    if (args.size() == 3 && args[1] == "--draft-child") {
        MainWindow window(args[2]);
        window.newDocument();
        window.activeMarkdown()->editor->insertPlainText(QStringLiteral("پیش‌نویس Openit"));
        window.show();
        return app.exec();
    }
    WidgetsTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "widgets_test.moc"
