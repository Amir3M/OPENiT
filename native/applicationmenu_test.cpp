#include "applicationmenu.h"
#include "titlebar.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTabBar>
#include <QTest>
#include <QToolButton>
#include <QVBoxLayout>

class ApplicationMenuTest : public QObject {
    Q_OBJECT

private slots:
    void opensCategoriesAndRunsSharedActions()
    {
        QWidget window;
        auto *layout = new QVBoxLayout(&window);
        auto *titleBar = new OpenitTitleBar(&window);
        layout->addWidget(titleBar);
        layout->addStretch();
        window.resize(590, 420);

        auto *tree = new QMenu(titleBar);
        auto *file = tree->addMenu("&File");
        auto *open = file->addAction("&Open file…");
        open->setShortcut(QKeySequence::Open);
        auto *save = file->addAction("&Save");
        save->setEnabled(false);
        tree->addMenu("&Edit");
        auto *view = tree->addMenu("&View");
        auto *appearance = view->addMenu("Appearance");
        auto *dark = appearance->addAction("&Dark");
        dark->setCheckable(true);
        tree->addMenu("&Help");
        titleBar->setApplicationMenu(tree);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto *brand = window.findChild<QToolButton *>("openitApplicationMenu");
        auto *popup = window.findChild<ApplicationMenu *>("applicationMenuPopup");
        QVERIFY(brand && popup);
        QTest::mouseClick(brand, Qt::LeftButton);
        QTRY_VERIFY(popup->isVisible() && brand->isChecked());
        auto *categories = popup->findChild<QTabBar *>("applicationMenuCategories");
        QVERIFY(categories);
        QCOMPARE(categories->count(), 4);
        QCOMPARE(categories->tabText(0), QString("File"));
        QCOMPARE(categories->currentIndex(), 0);

        const auto row = [popup](const QString &text) -> QAbstractButton * {
            for (auto *button : popup->findChildren<QAbstractButton *>("applicationMenuRow"))
                if (button->text() == text)
                    return button;
            return nullptr;
        };
        auto *openRow = row("Open file…");
        auto *saveRow = row("Save");
        QVERIFY(openRow && saveRow);
        QCOMPARE(openRow->accessibleDescription(), open->shortcut().toString(QKeySequence::NativeText));
        QVERIFY(!saveRow->isEnabled());
        save->setEnabled(true);
        QVERIFY(saveRow->isEnabled());
        QTest::keyClick(categories, Qt::Key_Down);
        QTRY_COMPARE(QApplication::focusWidget(), openRow);
        QTest::keyClick(openRow, Qt::Key_Down);
        QTRY_COMPARE(QApplication::focusWidget(), saveRow);

        QTest::mouseClick(categories, Qt::LeftButton, Qt::NoModifier, categories->tabRect(2).center());
        QCOMPARE(categories->currentIndex(), 2);
        auto *appearanceRow = row("Appearance");
        auto *darkRow = row("Dark");
        QVERIFY(appearanceRow && darkRow);
        QVERIFY(!darkRow->isVisible());
        QTest::keyClick(appearanceRow, Qt::Key_Right);
        QTRY_VERIFY(darkRow->isVisible());
        QSignalSpy ran(dark, &QAction::triggered);
        QTest::keyClick(darkRow, Qt::Key_Return);
        QTRY_VERIFY(!popup->isVisible() && !brand->isChecked());
        QCOMPARE(ran.count(), 1);
        QVERIFY(dark->isChecked());

        // Closing a native popup restores activation asynchronously on Windows.
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QTest::keyClick(&window, Qt::Key_F10);
        QTRY_VERIFY(popup->isVisible());
        QCOMPARE(categories->currentIndex(), 0);
        QTest::keyClick(categories, Qt::Key_Escape);
        QTRY_VERIFY(!popup->isVisible() && !brand->isChecked());
    }

    void scrollsWhenTheWindowIsShort()
    {
        QWidget window;
        auto *layout = new QVBoxLayout(&window);
        auto *titleBar = new OpenitTitleBar(&window);
        layout->addWidget(titleBar);
        layout->addStretch();
        window.resize(440, 290);
        auto *tree = new QMenu(titleBar);
        auto *file = tree->addMenu("&File");
        for (int i = 0; i < 20; ++i)
            file->addAction(QString("Command %1").arg(i + 1));
        titleBar->setApplicationMenu(tree);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto *brand = window.findChild<QToolButton *>("openitApplicationMenu");
        QTest::mouseClick(brand, Qt::LeftButton);
        auto *popup = window.findChild<ApplicationMenu *>("applicationMenuPopup");
        auto *scroll = popup->findChild<QScrollArea *>("applicationMenuScroll");
        auto *categories = popup->findChild<QTabBar *>("applicationMenuCategories");
        QTRY_VERIFY(scroll->verticalScrollBar()->maximum() > 0);
        QTest::keyClick(categories, Qt::Key_End);
        QTRY_VERIFY(QApplication::focusWidget()
                    && QApplication::focusWidget()->accessibleName() == QString("Command 20"));
        QTRY_VERIFY(scroll->verticalScrollBar()->value() > 0);
        titleBar->setReadingFocus(true);
        QTRY_VERIFY(!popup->isVisible());
    }
};

QTEST_MAIN(ApplicationMenuTest)
#include "applicationmenu_test.moc"
