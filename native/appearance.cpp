#include "appearance.h"

#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFontDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <cmath>

namespace {
double luminance(const QColor &color)
{
    const auto linear = [](double value) {
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF())
        + 0.0722 * linear(color.blueF());
}

QColor readableAccent(QColor requested, const QColor &background)
{
    const double base = luminance(background);
    for (int step = 0; step < 15; ++step) {
        const double color = luminance(requested);
        if ((qMax(base, color) + 0.05) / (qMin(base, color) + 0.05) >= 4.5)
            return requested;
        requested = base > 0.45 ? requested.darker(123) : requested.lighter(124);
    }
    return base > 0.45 ? QColor("#103d33") : QColor("#aaf36f");
}

AppTheme accentTheme(const QString &preference, const QColor &accent)
{
    AppTheme theme = openitTheme(preference);
    if (accent.isValid()) {
        theme.accent = readableAccent(accent, theme.paper);
        theme.focus = readableAccent(accent, theme.surface);
    }
    return theme;
}

QIcon colorSwatch(const QColor &color)
{
    QPixmap swatch(36, 36);
    swatch.setDevicePixelRatio(2);
    swatch.fill(Qt::transparent);
    QPainter painter(&swatch);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(color.lightnessF() > 0.5 ? QColor(0, 0, 0, 80) : QColor(255, 255, 255, 80));
    painter.setBrush(color);
    painter.drawRoundedRect(QRectF(2, 2, 14, 14), 4, 4);
    QIcon icon(swatch);
    icon.addPixmap(swatch, QIcon::Selected);
    icon.addPixmap(swatch, QIcon::Active);
    return icon;
}
}

void registerOpenitFonts()
{
    static const bool loaded = [] {
        for (const auto *file : {"Inter.ttf", "Vazirmatn.ttf", "FiraMono-Regular.ttf"}) {
            if (QFontDatabase::addApplicationFont(QStringLiteral(":/openit/fonts/") + file) < 0)
                qWarning("Could not register bundled Openit font %s", file);
        }
        QFontDatabase::addApplicationFallbackFontFamily(QChar::Script_Arabic, QStringLiteral("Vazirmatn"));
        return true;
    }();
    Q_UNUSED(loaded);
}

QFont openitReadingFont(const QString &latin, const QString &persian)
{
    QFont font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    font.setFamilies({latin.isEmpty() ? QStringLiteral("Inter") : latin,
                      persian.isEmpty() ? QStringLiteral("Vazirmatn") : persian});
    return font;
}

QFont openitFixedFont()
{
    QFont font = openitReadingFont(QStringLiteral("Fira Mono"));
    font.setStyleHint(QFont::Monospace);
    return font;
}

AppTheme savedOpenitTheme(const QString &preference, const QSettings &settings)
{
    return accentTheme(preference, QColor(settings.value("appearance/accent").toString()));
}

bool chooseAppearance(QSettings &settings, QWidget *parent)
{
    QDialog panel(parent);
    panel.setObjectName("openitAppearance");
    panel.setWindowTitle(QObject::tr("Appearance"));
    panel.setMinimumWidth(420);
    auto *layout = new QVBoxLayout(&panel);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(12);
    const auto text = [](const char *label) { return QObject::tr(label); };
    auto *tabs = new QTabWidget(&panel);
    tabs->setObjectName("appearanceSections");
    tabs->setDocumentMode(true);
    layout->addWidget(tabs);
    const auto section = [tabs](const QString &title) {
        auto *page = new QWidget(tabs);
        auto *form = new QFormLayout(page);
        form->setContentsMargins(14, 14, 14, 14);
        form->setHorizontalSpacing(14);
        form->setVerticalSpacing(10);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        tabs->addTab(page, title);
        return form;
    };
    auto *colors = section(text("Theme"));
    auto *reading = section(text("Reading"));
    auto *fonts = section(text("Fonts"));
    auto *mode = createOpenitChoice(colors->parentWidget());
    mode->setObjectName("appearanceMode");
    mode->addItem(text("System"), "system");
    mode->addItem(text("Light"), "light");
    mode->addItem(text("Dark"), "dark");
    mode->setCurrentIndex(qMax(0, mode->findData(settings.value("appearance/theme", "system"))));
    colors->addRow(text("Theme"), mode);

    const QColor savedAccent(settings.value("appearance/accent").toString());
    QColor customAccent = savedAccent.isValid() ? savedAccent : QColor("#20834a");
    auto *accentOptions = createOpenitChoice(colors->parentWidget());
    accentOptions->setObjectName("appearanceAccentPreset");
    accentOptions->setAccessibleName(text("Accent"));
    accentOptions->addItem(colorSwatch(QColor("#20834a")), text("Openit green"), QString());
    const QList<QPair<QString, QString>> presets {
        {text("Teal"), "#168278"}, {text("Ocean blue"), "#286bbb"}, {text("Iris purple"), "#8058b4"},
        {text("Rose"), "#af4e70"}, {text("Amber"), "#9d6615"}, {text("Graphite"), "#536678"}
    };
    for (const auto &[name, value] : presets)
        accentOptions->addItem(colorSwatch(QColor(value)), name, value);
    const int customIndex = accentOptions->count();
    accentOptions->addItem(colorSwatch(customAccent), text("Custom color…"), "custom");
    const int savedPreset = savedAccent.isValid() ? accentOptions->findData(savedAccent.name()) : 0;
    accentOptions->setCurrentIndex(savedPreset >= 0 ? savedPreset : customIndex);
    auto *customButton = new QPushButton(text("Choose…"), colors->parentWidget());
    customButton->setAccessibleName(text("Choose accent color"));
    auto *accentRow = new QHBoxLayout;
    accentRow->addWidget(accentOptions, 1);
    accentRow->addWidget(customButton);
    colors->addRow(text("Accent"), accentRow);
    const auto selectedAccent = [&] {
        return accentOptions->currentIndex() == customIndex ? customAccent
                                                           : QColor(accentOptions->currentData().toString());
    };

    auto *density = createOpenitChoice(colors->parentWidget());
    density->setObjectName("appearanceDensity");
    density->addItem(text("Comfortable"), "comfortable");
    density->addItem(text("Compact"), "compact");
    density->setCurrentIndex(qMax(0, density->findData(settings.value("appearance/density", "comfortable"))));
    colors->addRow(text("Density"), density);

    auto *sample = new QFrame(colors->parentWidget());
    sample->setObjectName("appearanceSample");
    auto *sampleLayout = new QVBoxLayout(sample);
    sampleLayout->setContentsMargins(12, 10, 12, 10);
    auto *sampleTitle = new QLabel(text("Document preview"), sample);
    sampleTitle->setObjectName("appearanceSampleTitle");
    auto *sampleText = new QLabel(text("Preview text and links"), sample);
    sampleText->setObjectName("appearanceSampleText");
    sampleText->setWordWrap(true);
    sampleLayout->addWidget(sampleTitle);
    sampleLayout->addWidget(sampleText);
    colors->addRow(sample);
    const auto refreshPreview = [&] {
        const AppTheme preview = accentTheme(mode->currentData().toString(), selectedAccent());
        sample->setStyleSheet(QStringLiteral(R"(
            QFrame#appearanceSample { background: %1; border: 1px solid %2; border-radius: 9px; }
            QLabel#appearanceSampleTitle { color: %3; font-weight: 700; }
            QLabel#appearanceSampleText { color: %4; }
        )").arg(preview.paper.name(), preview.border.name(), preview.text.name(), preview.accent.name()));
    };
    QObject::connect(mode, &QComboBox::currentIndexChanged, &panel, refreshPreview);
    QObject::connect(accentOptions, &QComboBox::currentIndexChanged, &panel, refreshPreview);
    QObject::connect(customButton, &QPushButton::clicked, &panel, [&] {
        const QColor active = selectedAccent();
        const QColor chosen = QColorDialog::getColor(active.isValid() ? active : customAccent, &panel,
            text("Accent color"), QColorDialog::DontUseNativeDialog);
        if (chosen.isValid()) {
            customAccent = chosen;
            accentOptions->setItemIcon(customIndex, colorSwatch(customAccent));
            accentOptions->setCurrentIndex(customIndex);
            refreshPreview();
        }
    });
    refreshPreview();

    auto *size = new QSpinBox(reading->parentWidget());
    size->setRange(10, 32);
    size->setValue(settings.value("view/textSize", 16).toInt());
    reading->addRow(text("Text size"), size);

    auto *width = createOpenitChoice(reading->parentWidget());
    width->setObjectName("appearanceReadingWidth");
    width->addItem(text("Full width"), 0);
    width->addItem(text("Comfortable"), 760);
    width->addItem(text("Wide"), 1000);
    width->setCurrentIndex(qMax(0, width->findData(settings.value("reading/width", 0))));
    reading->addRow(text("Reading width"), width);

    auto *lineSpacing = createOpenitChoice(reading->parentWidget());
    lineSpacing->setObjectName("appearanceLineSpacing");
    lineSpacing->addItem(text("Default"), 100);
    lineSpacing->addItem(text("Relaxed"), 120);
    lineSpacing->addItem(text("Spacious"), 145);
    lineSpacing->setCurrentIndex(qMax(0, lineSpacing->findData(settings.value("reading/lineSpacing", 100))));
    reading->addRow(text("Reading line spacing"), lineSpacing);

    auto *tabWidth = createOpenitChoice(fonts->parentWidget());
    tabWidth->setObjectName("appearanceTabWidth");
    tabWidth->addItem(text("Default"), 0);
    for (int spaces : {2, 4, 8})
        tabWidth->addItem(text("%1 spaces").arg(spaces), spaces);
    tabWidth->setCurrentIndex(qMax(0, tabWidth->findData(settings.value("appearance/tabWidth", 0))));
    fonts->addRow(text("Source tab width"), tabWidth);

    const QStringList keys = { "appearance/readingFont", "appearance/persianFont",
                               "appearance/interfaceFont", "appearance/sourceFont" };
    const QStringList labels = { text("Reading font"), text("Persian font"),
                                 text("Interface font"), text("Source font") };
    QList<QPushButton *> fontButtons;
    for (int i = 0; i < keys.size(); ++i) {
        const QString family = settings.value(keys.at(i)).toString();
        const QString defaultFamily = QStringList{"Inter", "Vazirmatn", "Inter", "Fira Mono"}.at(i);
        auto *button = new QPushButton(family.isEmpty() ? defaultFamily : family, fonts->parentWidget());
        button->setProperty("defaultFamily", defaultFamily);
        button->setAccessibleName(labels.at(i));
        button->setAccessibleDescription(button->text());
        button->setProperty("fontFamily", family);
        QObject::connect(button, &QPushButton::clicked, &panel, [button, &panel, text] {
            const QString selected = button->property("fontFamily").toString();
            const QFont defaultFont(button->property("defaultFamily").toString());
            bool accepted = false;
            const QFont choice = QFontDialog::getFont(&accepted,
                selected.isEmpty() ? defaultFont : QFont(selected), &panel,
                text("Choose a font"), QFontDialog::DontUseNativeDialog);
            if (accepted) {
                button->setText(choice.family());
                button->setAccessibleDescription(button->text());
                button->setProperty("fontFamily", choice.family());
            }
        });
        fontButtons.append(button);
        fonts->addRow(labels.at(i), button);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel
                                        | QDialogButtonBox::RestoreDefaults, &panel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &panel, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &panel, &QDialog::reject);
    QObject::connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &panel, [&] {
        mode->setCurrentIndex(0);
        accentOptions->setCurrentIndex(0);
        density->setCurrentIndex(0);
        size->setValue(16);
        width->setCurrentIndex(0);
        lineSpacing->setCurrentIndex(0);
        tabWidth->setCurrentIndex(0);
        for (auto *button : fontButtons) {
            button->setText(button->property("defaultFamily").toString());
            button->setAccessibleDescription(button->text());
            button->setProperty("fontFamily", QString());
        }
    });
    layout->addWidget(buttons);
    panel.setStyleSheet(QStringLiteral(R"(
        QTabWidget#appearanceSections::pane { border: 1px solid palette(mid); border-radius: 9px; }
        QTabWidget#appearanceSections QTabBar { background: transparent; }
        QTabWidget#appearanceSections QTabBar::tab {
            background: transparent; border: 1px solid transparent; border-radius: 6px;
            padding: 6px 16px; min-width: 54px; margin: 0 3px 4px 0;
        }
        QTabWidget#appearanceSections QTabBar::tab:selected {
            color: palette(link); background: palette(alternate-base); border-color: palette(mid);
        }
        QTabWidget#appearanceSections QTabBar::tab:hover { background: palette(highlight); }
    )"));
    if (panel.exec() != QDialog::Accepted)
        return false;
    const QColor accent = selectedAccent();
    settings.setValue("appearance/theme", mode->currentData());
    settings.setValue("appearance/accent", accent.isValid() ? accent.name() : QString());
    settings.setValue("appearance/density", density->currentData());
    settings.setValue("view/textSize", size->value());
    settings.setValue("reading/width", width->currentData());
    settings.setValue("reading/lineSpacing", lineSpacing->currentData());
    settings.setValue("appearance/tabWidth", tabWidth->currentData());
    for (int i = 0; i < keys.size(); ++i)
        settings.setValue(keys.at(i), fontButtons.at(i)->property("fontFamily"));
    settings.sync();
    return true;
}
