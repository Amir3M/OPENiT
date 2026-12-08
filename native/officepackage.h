#pragma once

#include <QHash>
#include <QList>
#include <QString>

enum class OfficeCellType { Text, Number, Boolean, Error };

struct OfficeCell {
    QString text;
    QString formula;
    bool calculated = false;
    OfficeCellType type = OfficeCellType::Text;
    bool complexFormula = false;
};

struct OfficeSheet {
    QString name;
    QHash<quint64, OfficeCell> cells;
    int rows = 0;
    int columns = 0;
};

struct OfficeTextContent {
    QString text;
    QList<OfficeSheet> sheets;
};

inline quint64 officeCellKey(int row, int column)
{
    return (quint64(row) << 32) | quint32(column);
}

inline constexpr int officeMaxRows = 1048576;
inline constexpr int officeMaxColumns = 16384;
inline constexpr int officeMaxCells = 250000;

bool readOfficeText(const QString &filePath, bool spreadsheet, OfficeTextContent *content,
                    QString *error);
