#include "svgpreview.h"

#include <QListWidget>
#include <QToolButton>
#include <QtTest>

class SvgPreviewTest : public QObject {
    Q_OBJECT

private slots:
    void rendersAndZoomsComposition();
    void rendersGalleryAndSvgFragments();
};

void SvgPreviewTest::rendersAndZoomsComposition()
{
    SvgPreview preview;
    preview.resize(560, 400);
    preview.show();
    preview.setSource(QStringLiteral(R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 80 50">
      <rect x="2" y="2" width="70" height="40" fill="#20834A"/>
    </svg>)"));
    QVERIFY(preview.isValid());
    auto *canvas = preview.findChild<QWidget *>("svgCanvas");
    auto *zoomIn = preview.findChild<QToolButton *>("svgZoomIn");
    auto *fit = preview.findChild<QToolButton *>("svgFit");
    QVERIFY(canvas && zoomIn && fit);
    QTRY_VERIFY(canvas->isVisible());
    const int initialWidth = canvas->width();
    zoomIn->click();
    QTRY_VERIFY(canvas->width() > initialWidth);
    fit->click();
    QTRY_COMPARE(canvas->width(), initialWidth);
    preview.setSource(QStringLiteral("<svg><path"));
    QVERIFY(!preview.isValid());
    QVERIFY(!zoomIn->isEnabled());
}

void SvgPreviewTest::rendersGalleryAndSvgFragments()
{
    SvgPreview preview;
    preview.resize(560, 400);
    preview.show();
    preview.setSource(QStringLiteral(R"(<svg xmlns="http://www.w3.org/2000/svg" style="display:none"><defs>
      <symbol id="triangle" viewBox="0 0 24 24"><path d="M2 20 L12 2 L22 20 Z" fill="#103D33"/></symbol>
      <symbol id="circle" viewBox="0 0 24 24"><circle cx="12" cy="12" r="8" fill="#20834A"/></symbol>
    </defs></svg>)"));
    auto *gallery = preview.findChild<QListWidget *>("svgGallery");
    QVERIFY(gallery);
    QVERIFY(preview.isValid());
    QTRY_VERIFY(gallery->isVisible());
    QCOMPARE(gallery->count(), 2);
    QCOMPARE(gallery->item(0)->text(), "triangle");
    QCOMPARE(gallery->item(1)->text(), "circle");
    gallery->setCurrentRow(1);
    const auto thumbnail = gallery->currentItem()->icon().pixmap(44, 44).toImage();
    QVERIFY(thumbnail.pixelColor(22, 22).alpha() > 0);

    preview.setSource(QStringLiteral(R"(<?xml version="1.0"?><symbol id="square" viewBox="0 0 10 10">
      <rect width="8" height="8" fill="#20834A"/>
    </symbol>)"));
    QVERIFY(preview.isValid());
    QCOMPARE(gallery->count(), 1);
    QCOMPARE(gallery->currentItem()->text(), "square");
}

QTEST_MAIN(SvgPreviewTest)
#include "svgpreview_test.moc"
