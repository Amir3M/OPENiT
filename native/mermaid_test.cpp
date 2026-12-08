#include "mermaid.h"

#include <QSvgRenderer>
#include <QtTest>

using namespace Qt::StringLiterals;

class MermaidTest : public QObject {
    Q_OBJECT

private slots:
    void flowchart();
    void flowchartCaptionsIncreaseCanvas();
    void persianSequence();
    void sequenceParticipantLabelsWrap();
    void pieLegendWraps();
    void demoDiagramTypes_data();
    void demoDiagramTypes();
    void unsupportedSource();
};

void MermaidTest::flowchart()
{
    const auto source = u"flowchart TD\n"
        u"subgraph file[\"Open file\"]\n"
        u"A([سلام]) -->|Markdown| B{Valid?}\n"
        u"B -.->|no| C[Try again]\n"
        u"C ==> A\n"
        u"end\n"
        u"B -->|yes| D[[Preview]]"_s;
    QPalette light;
    light.setColor(QPalette::Base, "#FDFDF9");
    light.setColor(QPalette::Text, "#103D33");
    light.setColor(QPalette::Link, "#20834A");
    QPalette dark;
    dark.setColor(QPalette::Base, "#0C1611");
    dark.setColor(QPalette::Text, "#EDFADE");
    dark.setColor(QPalette::Link, "#AAF36F");
    QString error;
    const auto first = renderMermaid(source, light, &error);
    QVERIFY2(!first.isNull(), qPrintable(error));
    const auto second = renderMermaid(source, dark, &error);
    QVERIFY2(!second.isNull(), qPrintable(error));
    QCOMPARE(first.size(), second.size());
    QCOMPARE(first.pixelColor(0, 0), light.color(QPalette::Base));
    QCOMPARE(second.pixelColor(0, 0), dark.color(QPalette::Base));
    QVERIFY(first != second);
    const QByteArray vector = renderMermaidSvg(source, dark, &error);
    QVERIFY2(!vector.isEmpty(), qPrintable(error));
    QSvgRenderer svg(vector);
    QVERIFY(svg.isValid());
    QCOMPARE(svg.defaultSize(), second.size());
    QVERIFY(!vector.contains("<image"));

    const auto lr = renderMermaid(u"graph LR; A[Read] --> B[Edit] --> C[Save]"_s, light, &error);
    QVERIFY2(!lr.isNull(), qPrintable(error));
    QVERIFY(lr.width() > lr.height());
}

void MermaidTest::flowchartCaptionsIncreaseCanvas()
{
    const auto source = u"flowchart LR\nA[Start]"_s;
    const auto node = renderMermaid(source, QPalette());
    const auto loop = renderMermaid(source +
        u"\nA -->|بازگشت به مرحلهٔ اول پس از اتمام کار و اجرای دوبارهٔ فرایند| A"_s, QPalette());
    QVERIFY(!node.isNull());
    QVERIFY(!loop.isNull());
    QVERIFY(loop.width() >= node.width() + 100);
}

void MermaidTest::persianSequence()
{
    const auto source = u"sequenceDiagram\n"
        u"autonumber\n"
        u"participant U as کاربر\n"
        u"participant B as بات تلگرام\n"
        u"participant S as سرور\n"
        u"U->>B: ثبت هزینه\n"
        u"B->>S: ذخیره اطلاعات\n"
        u"S-->>B: ثبت موفق\n"
        u"B-->>U: نمایش نتیجه"_s;
    QString error;
    const auto image = renderMermaid(source, QPalette(), &error);
    QVERIFY2(!image.isNull(), qPrintable(error));
    QVERIFY(image.width() > 350);
    QVERIFY(image.height() > 200);
}

void MermaidTest::sequenceParticipantLabelsWrap()
{
    const auto start = u"sequenceDiagram\nautonumber\nparticipant A as "_s;
    const auto end = u"\nparticipant B as Client\nA->>A: ثبت هزینه\nA-->>B: Done"_s;
    const auto source = start + u"کاربر مالی پشتیبانی و کنترل اطلاعات<br>Support and quality assurance department"_s + end;
    const auto compact = renderMermaid(start + u"کاربر"_s + end, QPalette());
    const auto wrapped = renderMermaid(source, QPalette());
    QVERIFY(!compact.isNull());
    QVERIFY(!wrapped.isNull());
    QCOMPARE(wrapped.width(), compact.width());
    QVERIFY(wrapped.height() >= compact.height() + 35);
    const QSvgRenderer svg(renderMermaidSvg(source, QPalette()));
    QVERIFY(svg.isValid());
    QCOMPARE(svg.defaultSize(), wrapped.size());
}

void MermaidTest::pieLegendWraps()
{
    const QString label = u"In progress گزارش مرحلهٔ بررسی و پیگیری داده‌ها "_s.repeated(12);
    const auto chart = renderMermaid(u"pie title Reading progress\n\""_s + label + u"\" : 8\n\"Completed\" : 3"_s,
                                     QPalette());
    QVERIFY(!chart.isNull());
    QVERIFY(chart.width() <= 550);
    QVERIFY(chart.height() > 300);
}

void MermaidTest::demoDiagramTypes_data()
{
    QTest::addColumn<QString>("source");
    QTest::newRow("entity relationships") << u"erDiagram\n"
        u"USER ||--o{ EXPENSE : records\nGROUP ||--o{ EXPENSE : contains\n"
        u"USER }o--o{ GROUP : joins\nEXPENSE ||--|{ SHARE : splits\nUSER ||--o{ SHARE : owes"_s;
    QTest::newRow("pie") << u"pie title Reading progress\n"
        u"\"Completed\" : 6\n\"In progress\" : 3\n\"Remaining\" : 2"_s;
    QTest::newRow("mindmap") << u"mindmap\n  root((README Viewer))\n    Reading\n      Tabs\n      Search\n"
        u"    Diagrams\n      Flowchart\n      Sequence\n    Export\n      HTML\n      SVG"_s;
    QTest::newRow("architecture") << u"architecture-beta\n"
        u"  service api(server)[API]\n  service db(database)[Database]\n  api:R -- L:db"_s;
}

void MermaidTest::demoDiagramTypes()
{
    QFETCH(QString, source);
    QString error;
    QVERIFY2(!renderMermaid(source, QPalette(), &error).isNull(), qPrintable(error));
}

void MermaidTest::unsupportedSource()
{
    const QStringList sources{
        u"%%{init: {'securityLevel':'loose'}}%%\nflowchart TD\nA-->B"_s,
        u"flowchart TD\nA[\"$$\\frac{a}{b}$$\"]"_s,
        u"flowchart TD\nA[\"unterminated label]"_s,
        u"gantt\n  title Quarterly plan"_s,
    };
    for (const auto &source : sources) {
        QString error;
        QVERIFY(renderMermaid(source, QPalette(), &error).isNull());
        QVERIFY(!error.isEmpty());
    }
}

QTEST_MAIN(MermaidTest)

#include "mermaid_test.moc"
