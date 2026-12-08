#include "assistantattachments.h"

#include <QFile>
#include <QFontDatabase>
#include <QImage>
#include <QPainter>
#include <QPdfWriter>
#include <QTemporaryDir>
#include <QtTest>

class AssistantAttachmentsTest : public QObject {
    Q_OBJECT

private slots:
    void extractsPdfAndTextLocally();
    void formatsNativeProviders();
};

void AssistantAttachmentsTest::extractsPdfAndTextLocally()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const auto path = temp.filePath(QStringLiteral("مقاله.pdf"));
    {
        QPdfWriter writer(path);
        writer.setResolution(72);
        QPainter painter(&writer);
        QVERIFY(painter.isActive());
        painter.setFont(QFontDatabase::systemFont(QFontDatabase::GeneralFont));
        painter.drawText(100, 100, QStringLiteral("Sample PDF passage"));
    }
    const auto excerpt = loadAssistantAttachment(path, "copilot", {}, assistantInlineBudget,
                                                 assistantExtractedCharacters);
    QVERIFY2(excerpt.error.isEmpty(), qPrintable(excerpt.error));
    QCOMPARE(excerpt.part.value("type").toString(), QStringLiteral("input_text"));
    const auto text = assistantAttachmentText({excerpt.part});
    QVERIFY(text.contains(QStringLiteral("مقاله.pdf\n[PDF page 1]\nSample PDF passage")));
    QVERIFY(!text.contains(temp.path()));

    const auto nativePdf = loadAssistantAttachment(path, "gemini", {true, true}, assistantInlineBudget,
                                                   assistantExtractedCharacters);
    QVERIFY2(nativePdf.error.isEmpty(), qPrintable(nativePdf.error));
    QCOMPARE(nativePdf.part.value("type").toString(), QStringLiteral("input_file"));
    QVERIFY(nativePdf.part.value("file_data").toString().startsWith("data:application/pdf;base64,"));
    QVERIFY(!loadAssistantAttachment(path, "gemini", {true, true}, 10, assistantExtractedCharacters).error.isEmpty());

    const auto notes = temp.filePath("notes.txt");
    QFile file(notes);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write(QByteArray(500, 'a')) == 500);
    file.close();
    const auto bounded = loadAssistantAttachment(notes, "ollama", {true, false}, assistantInlineBudget, 130);
    QVERIFY2(bounded.error.isEmpty(), qPrintable(bounded.error));
    const auto content = bounded.part.value("text").toString();
    QVERIFY(content.size() <= 130 && content.endsWith("[Attachment excerpt]"));
}

void AssistantAttachmentsTest::formatsNativeProviders()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const auto imagePath = temp.filePath("example.png");
    QImage image(24, 24, QImage::Format_RGB32);
    image.fill(Qt::green);
    QVERIFY(image.save(imagePath));
    const auto imageFile = loadAssistantAttachment(imagePath, "ollama", {true, false}, assistantInlineBudget,
                                                   assistantExtractedCharacters);
    QVERIFY2(imageFile.error.isEmpty(), qPrintable(imageFile.error));
    const auto imageUrl = imageFile.part.value("image_url").toString();
    const auto base64 = imageUrl.section(u',', 1);
    QVERIFY(!base64.isEmpty());
    const auto denied = loadAssistantAttachment(imagePath, "deepseek", {}, assistantInlineBudget, assistantExtractedCharacters);
    QVERIFY(!denied.error.isEmpty() && denied.part.isEmpty());
    QVERIFY(assistantAttachmentSupport("copilot", {}).images && !assistantAttachmentSupport("copilot", {}).pdf);
    QVERIFY(assistantAttachmentSupport("deepseek", "deepseek-flash").images);
    QVERIFY(!assistantAttachmentSupport("deepseek", "deepseek-v4-pro").images);
    QVERIFY(assistantAttachmentSupport("qwen", "qwen3.8-flash").pdf);

    const QJsonObject note{{"type", "input_text"}, {"text", "Local notes"}};
    const QJsonObject pdf{{"type", "input_file"}, {"filename", "article.pdf"},
                          {"file_data", "data:application/pdf;base64,JVBERg=="}};
    const auto images = assistantCopilotImages({imageFile.part, note, pdf});
    QCOMPARE(images.size(), 1);
    const auto blob = images.first().toObject();
    QCOMPARE(blob.keys(), QStringList({"data", "mimeType", "type"}));
    QCOMPARE(blob.value("type").toString(), QStringLiteral("blob"));
    QCOMPARE(blob.value("data").toString(), base64);
    QCOMPARE(blob.value("mimeType").toString(), QStringLiteral("image/png"));
    const auto send = [](const QString &provider, const QJsonArray &attachments) {
        return assistantProviderMessages(provider, {QJsonObject{{"role", "user"}, {"content", "Read this"},
                                                                  {"attachments", attachments}}}).first().toObject();
    };
    const auto ollama = send("ollama", {imageFile.part, note});
    QCOMPARE(ollama.value("images").toArray(), QJsonArray{base64});
    QCOMPARE(ollama.value("content").toString(), QStringLiteral("Read this\n\nLocal notes"));

    const auto gemini = send("gemini", {imageFile.part, pdf, note}).value("parts").toArray();
    QCOMPARE(gemini.size(), 4);
    QCOMPARE(gemini.at(1).toObject().value("inlineData").toObject().value("data").toString(), base64);
    QCOMPARE(gemini.at(2).toObject().value("inlineData").toObject().value("mimeType").toString(),
             QStringLiteral("application/pdf"));

    const auto claude = send("claude", {imageFile.part, pdf}).value("content").toArray();
    QCOMPARE(claude.at(1).toObject().value("type").toString(), QStringLiteral("image"));
    QCOMPARE(claude.at(2).toObject().value("type").toString(), QStringLiteral("document"));
    QCOMPARE(claude.at(2).toObject().value("source").toObject().value("data").toString(), QStringLiteral("JVBERg=="));

    const auto qwen = send("qwen", {imageFile.part, pdf}).value("content").toArray();
    QCOMPARE(qwen.at(1).toObject().value("image_url").toObject().value("url").toString(), imageUrl);
    QCOMPARE(qwen.at(2).toObject().value("file").toObject().value("filename").toString(), QStringLiteral("article.pdf"));
    const auto deepseek = send("deepseek", {imageFile.part}).value("content").toArray();
    QCOMPARE(deepseek.at(1).toObject().value("image_url").toObject().value("url").toString(), imageUrl);
}

QTEST_MAIN(AssistantAttachmentsTest)
#include "assistantattachments_test.moc"
