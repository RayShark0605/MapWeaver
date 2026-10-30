#include "CrsCatalogModel.h"
#include <QFont>
#include <QRegularExpression>
namespace mapweaver
{
namespace app
{
CrsCatalogModel::CrsCatalogModel(QObject* parent)
    : QAbstractTableModel(parent)
{
}
void CrsCatalogModel::Rebuild(std::shared_ptr<const CrsCatalogSnapshot> inputCatalog, CustomCrsLibrary* library)
{
    beginResetModel();
    catalog = std::move(inputCatalog);
    choices.clear();
    if (catalog)
    {
        choices.reserve(catalog->GetEntries().size() + (library ? library->GetRecords().size() : 0));
        for (const auto& entry : catalog->GetEntries())
        {
            choices.push_back({entry, {}, {}});
        }
    }
    if (library)
    {
        for (const auto& record : library->GetRecords())
        {
            CrsChoice choice;
            choice.entry.name = record.name.toUtf8().toStdString();
            choice.entry.authority = "USER";
            choice.entry.code = record.id.toString(QUuid::WithoutBraces).toStdString();
            choice.entry.identifier = "USER:" + choice.entry.code;
            choice.entry.typeName = "自定义（选择后校验）";
            choice.custom = record;
            choice.actual = library->FindResolved(record);
            choices.push_back(std::move(choice));
        }
    }
    endResetModel();
}
int CrsCatalogModel::FindActual(const std::shared_ptr<const CrsSnapshot>& crs) const
{
    if (!crs)
    {
        return -1;
    }
    for (int row = 0; row < static_cast<int>(choices.size()); row++)
    {
        if (choices[row].actual == crs)
        {
            return row;
        }
    }
    return -1;
}
int CrsCatalogModel::AddActual(std::shared_ptr<const CrsSnapshot> crs, const QString& label)
{
    if (!crs)
    {
        return -1;
    }
    const int existing = FindActual(crs);
    if (existing >= 0)
    {
        return existing;
    }
    const auto& definition = crs->GetDefinition();
    if (definition.dialect == CrsDialect::Authority)
    {
        for (int row = 0; row < static_cast<int>(choices.size()); row++)
        {
            if (!choices[row].custom && !choices[row].actual && QString::fromStdString(choices[row].entry.identifier).compare(QString::fromStdString(definition.text), Qt::CaseInsensitive) == 0)
            {
                choices[row].actual = std::move(crs);
                return row;
            }
        }
    }
    CrsChoice choice;
    choice.entry.name = label.toUtf8().toStdString();
    choice.entry.authority = "CURRENT";
    choice.entry.identifier = definition.dialect == CrsDialect::Authority ? definition.text : "CURRENT";
    choice.entry.code = definition.dialect == CrsDialect::Authority ? definition.text : "—";
    choice.entry.typeName = "已有实际快照";
    choice.actual = std::move(crs);
    const int row = static_cast<int>(choices.size());
    beginInsertRows({}, row, row);
    choices.push_back(std::move(choice));
    endInsertRows();
    return row;
}
int CrsCatalogModel::FindChoice(const CrsChoice& choice) const
{
    if (!choice.custom && choice.actual)
    {
        return FindActual(choice.actual);
    }
    for (int row = 0; row < static_cast<int>(choices.size()); row++)
    {
        const auto& candidate = choices[row];
        if (choice.custom)
        {
            if (candidate.custom && candidate.custom->id == choice.custom->id && candidate.custom->revision == choice.custom->revision && candidate.custom->definition.dialect == choice.custom->definition.dialect && candidate.custom->definition.text == choice.custom->definition.text)
            {
                return row;
            }
        }
        else if (!candidate.custom && !choice.entry.identifier.empty() && candidate.entry.identifier == choice.entry.identifier && candidate.entry.authority == choice.entry.authority && candidate.entry.code == choice.entry.code)
        {
            return row;
        }
    }
    return -1;
}
const CrsChoice* CrsCatalogModel::GetChoice(const QModelIndex& index) const
{
    return index.isValid() && index.model() == this && index.row() >= 0 && index.row() < static_cast<int>(choices.size()) ? &choices[index.row()] : nullptr;
}
int CrsCatalogModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(choices.size());
}
int CrsCatalogModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : 4;
}
QVariant CrsCatalogModel::data(const QModelIndex& index, const int role) const
{
    const auto choice = GetChoice(index);
    if (!choice)
    {
        return {};
    }
    if (role == Qt::FontRole && choice->entry.deprecated)
    {
        QFont font;
        font.setItalic(true);
        return font;
    }
    if (role != Qt::DisplayRole)
    {
        return {};
    }
    switch (index.column())
    {
    case 0:
        return QString::fromStdString(choice->entry.name) + (choice->entry.deprecated ? QStringLiteral("（已弃用）") : QString());
    case 1:
        return QString::fromStdString(choice->entry.authority);
    case 2:
        return choice->custom ? choice->custom->id.toString(QUuid::WithoutBraces).left(8) : QString::fromStdString(choice->entry.code);
    case 3:
        return QString::fromStdString(choice->entry.typeName);
    }
    return {};
}
QVariant CrsCatalogModel::headerData(const int section, const Qt::Orientation orientation, const int role) const
{
    if (role != Qt::DisplayRole || orientation != Qt::Horizontal)
    {
        return {};
    }
    const QStringList labels{QStringLiteral("坐标系名称"), QStringLiteral("来源"), QStringLiteral("代码"), QStringLiteral("类型")};
    return section >= 0 && section < labels.size() ? QVariant(labels[section]) : QVariant();
}
CrsCatalogFilterModel::CrsCatalogFilterModel(CrsCatalogModel* source, QObject* parent)
    : QSortFilterProxyModel(parent)
{
    setSourceModel(source);
    setSortCaseSensitivity(Qt::CaseInsensitive);
    connect(source, &QAbstractItemModel::modelAboutToBeReset, this, [this]
            {
                retainedRow = -1;
            });
}
void CrsCatalogFilterModel::SetFilters(const QString& query, const QString& inputAuthority, const int inputKind, const bool inputDeprecated)
{
    tokens = query.trimmed().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    authority = inputAuthority;
    kind = inputKind;
    includeDeprecated = inputDeprecated;
    retainedRow = -1;
    invalidateFilter();
}
void CrsCatalogFilterModel::SetRetainedRow(const int sourceRow)
{
    beginFilterChange();
    retainedRow = sourceRow >= 0 && sourceRow < sourceModel()->rowCount() ? sourceRow : -1;
    endFilterChange(Direction::Rows);
}
bool CrsCatalogFilterModel::filterAcceptsRow(const int row, const QModelIndex& parent) const
{
    const auto model = static_cast<const CrsCatalogModel*>(sourceModel());
    const auto choice = model->GetChoice(model->index(row, 0, parent));
    if (!choice)
    {
        return false;
    }
    if (row == retainedRow)
    {
        return true;
    }
    if ((!includeDeprecated && choice->entry.deprecated) || (!authority.isEmpty() && authority.toStdString() != choice->entry.authority) || (kind >= 0 && static_cast<int>(choice->entry.kind) != kind))
    {
        return false;
    }
    const auto& entry = choice->entry;
    const auto searchable = QString::fromStdString(entry.name + " " + entry.authority + " " + entry.code + " " + entry.identifier + " " + entry.typeName);
    for (const auto& token : tokens)
    {
        if (!searchable.contains(token, Qt::CaseInsensitive))
        {
            return false;
        }
    }
    return true;
}
}
}
