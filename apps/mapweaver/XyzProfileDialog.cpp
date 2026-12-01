#include "XyzProfileDialog.h"
#include "WorkbenchChrome.h"
#include "xyz/XyzSource.h"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <limits>

namespace mapweaver
{
namespace app
{
namespace
{
QString Decimal(const double value)
{
    return QString::number(value, 'g', 17);
}
bool Number(const QString& value, double& out)
{
    bool valid = false;
    out = value.trimmed().toDouble(&valid);
    return valid && std::isfinite(out);
}
bool Count(const QString& value, std::uint32_t& out)
{
    bool valid = false;
    const auto parsed = value.trimmed().toULongLong(&valid);
    if (!valid || parsed > std::numeric_limits<std::uint32_t>::max())
    {
        return false;
    }
    out = static_cast<std::uint32_t>(parsed);
    return true;
}
QString Cell(const QTableWidget* table, const int row, const int column)
{
    const auto item = table->item(row, column);
    return item ? item->text() : QString();
}
void AddRow(QTableWidget* table, const QStringList& cells)
{
    const auto row = table->rowCount();
    table->insertRow(row);
    for (int column = 0; column < table->columnCount(); column++)
    {
        table->setItem(row, column, new QTableWidgetItem(cells.value(column)));
    }
}
QTableWidget* Table(QVBoxLayout* layout, QWidget* parent, const QString& name, const QStringList& headers, const int limit)
{
    const auto table = new QTableWidget(0, headers.size(), parent);
    table->setObjectName(name);
    table->setHorizontalHeaderLabels(headers);
    table->verticalHeader()->hide();
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setMinimumHeight(110);
    layout->addWidget(table);
    const auto tools = new QHBoxLayout();
    const auto add = new QPushButton(QStringLiteral("添加一行"), parent);
    add->setObjectName(name + "Add");
    const auto remove = new QPushButton(QStringLiteral("删除所选行"), parent);
    tools->addWidget(add);
    tools->addWidget(remove);
    tools->addStretch();
    layout->addLayout(tools);
    QObject::connect(add, &QPushButton::clicked, table, [table, limit]
                     {
                         if (table->rowCount() >= limit)
                         {
                             return;
                         }
                         AddRow(table, {});
                         table->setCurrentCell(table->rowCount() - 1, 0);
                         table->editItem(table->currentItem());
                     });
    QObject::connect(remove, &QPushButton::clicked, table, [table]
                     {
                         if (table->currentRow() >= 0)
                         {
                             table->removeRow(table->currentRow());
                         }
                     });
    return table;
}
}
bool EditXyzProfile(ConnectionRecord& draft, QWidget* parent)
{
    const auto initial = draft.xyzProfile.value_or(XyzConnectionProfile{});
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("XYZ 网格、模板与署名"));
    dialog.setObjectName(QStringLiteral("xyzProfileDialog"));
    dialog.resize(770, 560);
    const auto page = CreateWorkbenchDialogPage(&dialog, UiIcon::Tiles, QStringLiteral("XYZ 瓦片来源"));
    const auto tabs = new QTabWidget(&dialog);
    tabs->setObjectName(QStringLiteral("xyzProfileTabs"));
    page.body->addWidget(tabs);
    const auto gridPage = new QWidget(tabs);
    const auto templatePage = new QWidget(tabs);
    tabs->addTab(gridPage, QStringLiteral("网格和级别"));
    tabs->addTab(templatePage, QStringLiteral("模板和署名"));
    const auto gridLayout = new QVBoxLayout(gridPage);
    const auto form = new QFormLayout();
    ConfigureWorkbenchForm(form);
    gridLayout->addLayout(form);
    const auto line = [](QFormLayout* area, QWidget* host, const QString& object, const QString& label, const QString& text)
    {
        const auto edit = new QLineEdit(text, host);
        edit->setObjectName(object);
        edit->setMaxLength(65536);
        area->addRow(label, edit);
        return edit;
    };
    const auto kind = new QComboBox(gridPage);
    kind->setObjectName("xyzGridKind");
    kind->addItems({QStringLiteral("全球 Web Mercator 预设"), QStringLiteral("显式区域网格")});
    kind->setCurrentIndex(initial.grid.kind == XyzGridKind::Regional ? 1 : 0);
    form->addRow(QStringLiteral("网格"), kind);
    const auto dialect = new QComboBox(gridPage);
    dialect->setObjectName("xyzCrsDialect");
    dialect->addItems({QStringLiteral("权威标识"), QStringLiteral("WKT"), QStringLiteral("PROJJSON"), QStringLiteral("PROJ")});
    dialect->setCurrentIndex(static_cast<int>(initial.crs.dialect));
    form->addRow(QStringLiteral("CRS 定义类型"), dialect);
    const auto crs = new QPlainTextEdit(QString::fromStdString(initial.crs.text), gridPage);
    crs->setObjectName("xyzCrsText");
    crs->setMaximumHeight(64);
    crs->setTabChangesFocus(true);
    form->addRow(QStringLiteral("来源 CRS"), crs);
    const auto left = line(form, gridPage, "xyzOriginX", QStringLiteral("左上原点 X"), Decimal(initial.grid.origin[0]));
    const auto top = line(form, gridPage, "xyzOriginY", QStringLiteral("左上原点 Y"), Decimal(initial.grid.origin[1]));
    const auto width = line(form, gridPage, "xyzTileWidth", QStringLiteral("逻辑瓦片宽度"), QString::number(initial.grid.tileWidth));
    const auto height = line(form, gridPage, "xyzTileHeight", QStringLiteral("逻辑瓦片高度"), QString::number(initial.grid.tileHeight));
    const auto ratio = line(form, gridPage, "xyzPixelRatio", QStringLiteral("服务像素比"), Decimal(initial.servicePixelRatio));
    QStringList coordinates;
    if (initial.grid.hasDisplayBounds)
    {
        for (const auto coordinate : initial.grid.displayBounds)
        {
            coordinates.push_back(Decimal(coordinate));
        }
    }
    const auto extent = line(form, gridPage, "xyzDisplayBounds", QStringLiteral("图层定位范围（可选）"), coordinates.join(", "));
    extent->setPlaceholderText("minX, minY, maxX, maxY");
    const auto regional = new QWidget(gridPage);
    const auto levelLayout = new QVBoxLayout(regional);
    levelLayout->setContentsMargins(0, 0, 0, 0);
    const auto explain = new QLabel(QStringLiteral("分辨率按一个逻辑像元计算。后四列为可选的有效行列（从左上开始，含两端）。"), regional);
    explain->setWordWrap(true);
    levelLayout->addWidget(explain);
    const auto levels = Table(levelLayout, regional, "xyzLevels", {"z", QStringLiteral("分辨率"), QStringLiteral("矩阵列数"), QStringLiteral("矩阵行数"), QStringLiteral("最小列"), QStringLiteral("最小行"), QStringLiteral("最大列"), QStringLiteral("最大行")}, 256);
    for (const auto& level : initial.grid.levels)
    {
        QStringList cells{QString::number(level.zoom), Decimal(level.resolution), QString::number(level.matrixWidth), QString::number(level.matrixHeight)};
        if (level.hasLimits)
        {
            for (const auto number : level.limits)
            {
                cells.push_back(QString::number(number));
            }
        }
        AddRow(levels, cells);
    }
    gridLayout->addWidget(regional);
    gridLayout->addStretch();
    const auto updateKind = [&]
    {
        const bool custom = kind->currentIndex() == 1;
        form->setRowVisible(dialect, custom);
        form->setRowVisible(crs, custom);
        form->setRowVisible(left, custom);
        form->setRowVisible(top, custom);
        form->setRowVisible(height, custom);
        regional->setVisible(custom);
    };
    updateKind();
    QObject::connect(kind, &QComboBox::currentIndexChanged, &dialog, updateKind);
    const auto templateLayout = new QVBoxLayout(templatePage);
    const auto inputs = new QFormLayout();
    ConfigureWorkbenchForm(inputs);
    templateLayout->addLayout(inputs);
    const auto address = line(inputs, templatePage, "xyzAdvancedUrl", QStringLiteral("瓦片 URL 模板"), draft.url);
    const auto formats = new QComboBox(templatePage);
    formats->setObjectName("xyzImageFormat");
    formats->addItem(QStringLiteral("自动（按响应类型）"), QString());
    formats->addItem(QStringLiteral("PNG"), QStringLiteral("image/png"));
    formats->addItem(QStringLiteral("APNG（静态默认图）"), QStringLiteral("image/apng"));
    formats->addItem(QStringLiteral("JPEG"), QStringLiteral("image/jpeg"));
    formats->addItem(QStringLiteral("WebP"), QStringLiteral("image/webp"));
    formats->addItem(QStringLiteral("GIF（静态画布）"), QStringLiteral("image/gif"));
    formats->addItem(QStringLiteral("BMP"), QStringLiteral("image/bmp"));
    formats->addItem(QStringLiteral("TIFF / GeoTIFF"), QStringLiteral("image/tiff"));
    formats->addItem(QStringLiteral("GeoTIFF（image/geotiff）"), QStringLiteral("image/geotiff"));
    formats->setCurrentIndex(formats->findData(QString::fromStdString(initial.format)));
    inputs->addRow(QStringLiteral("图像格式"), formats);
    QStringList initialDomains;
    for (const auto& name : initial.subdomains)
    {
        initialDomains.push_back(QString::fromStdString(name));
    }
    const auto domains = line(inputs, templatePage, "xyzSubdomains", QStringLiteral("子域（逗号分隔）"), initialDomains.join(", "));
    domains->setPlaceholderText(QStringLiteral("仅当模板含 {s} 时填写，如 a,b,c"));
    const auto attribution = line(inputs, templatePage, "xyzAttribution", QStringLiteral("画布署名"), QString::fromStdString(initial.attribution));
    const auto terms = line(inputs, templatePage, "xyzTermsUrl", QStringLiteral("来源 / 条款链接"), QString::fromStdString(initial.attributionUrl));
    templateLayout->addWidget(new QLabel(QStringLiteral("模板常量（非秘密）。例如在 {season} 的值中填写季节。"), templatePage));
    const auto constants = Table(templateLayout, templatePage, "xyzConstants", {QStringLiteral("占位符名称"), QStringLiteral("原始值")}, 128);
    for (const auto& item : initial.constants)
    {
        AddRow(constants, {QString::fromStdString(item.first), QString::fromStdString(item.second)});
    }
    templateLayout->addStretch();
    const auto error = new QLabel(&dialog);
    error->setTextFormat(Qt::PlainText);
    error->setWordWrap(true);
    page.body->addWidget(error);
    const auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("应用到连接草稿"));
    page.footer->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]
                     {
                         XyzConnectionProfile profile;
                         auto& grid = profile.grid;
                         grid.kind = kind->currentIndex() == 1 ? XyzGridKind::Regional : XyzGridKind::WebMercator;
                         const bool custom = grid.kind == XyzGridKind::Regional;
                         if (!Count(width->text(), grid.tileWidth) || (custom && !Count(height->text(), grid.tileHeight)) || !Number(ratio->text(), profile.servicePixelRatio))
                         {
                             error->setText(QStringLiteral("请检查逻辑瓦片宽高及服务像素比。"));
                             return;
                         }
                         if (!custom)
                         {
                             grid.tileHeight = grid.tileWidth;
                         }
                         if (custom)
                         {
                             profile.crs = {static_cast<CrsDialect>(dialect->currentIndex()), crs->toPlainText().trimmed().toStdString()};
                             if (!Number(left->text(), grid.origin[0]) || !Number(top->text(), grid.origin[1]))
                             {
                                 error->setText(QStringLiteral("请填写有限的左上原点 X 和 Y。"));
                                 return;
                             }
                             for (int row = 0; row < levels->rowCount(); row++)
                             {
                                 XyzGridLevel level;
                                 bool valid = Count(Cell(levels, row, 0), level.zoom) && Number(Cell(levels, row, 1), level.resolution) && Count(Cell(levels, row, 2), level.matrixWidth) && Count(Cell(levels, row, 3), level.matrixHeight);
                                 for (int index = 0; index < 4; index++)
                                 {
                                     level.hasLimits = level.hasLimits || !Cell(levels, row, index + 4).trimmed().isEmpty();
                                 }
                                 if (level.hasLimits)
                                 {
                                     for (int index = 0; index < 4; index++)
                                     {
                                         valid = Count(Cell(levels, row, index + 4), level.limits[index]) && valid;
                                     }
                                 }
                                 if (!valid)
                                 {
                                     error->setText(QStringLiteral("第 %1 个层级的大小或行列限制不完整。").arg(row + 1));
                                     return;
                                 }
                                 grid.levels.push_back(level);
                             }
                         }
                         if (!extent->text().trimmed().isEmpty())
                         {
                             const auto parts = extent->text().split(',');
                             grid.hasDisplayBounds = true;
                             bool valid = parts.size() == 4;
                             for (int index = 0; valid && index < 4; index++)
                             {
                                 valid = Number(parts[index], grid.displayBounds[index]);
                             }
                             if (!valid)
                             {
                                 error->setText(QStringLiteral("图层定位范围需要四个逗号分隔的数字。"));
                                 return;
                             }
                         }
                         profile.format = formats->currentData().toString().toStdString();
                         for (const auto& domain : domains->text().split(',', Qt::SkipEmptyParts))
                         {
                             profile.subdomains.push_back(domain.trimmed().toStdString());
                         }
                         for (int row = 0; row < constants->rowCount(); row++)
                         {
                             profile.constants.emplace_back(Cell(constants, row, 0).trimmed().toStdString(), Cell(constants, row, 1).toStdString());
                         }
                         profile.attribution = attribution->text().trimmed().toStdString();
                         profile.attributionUrl = terms->text().trimmed().toStdString();
                         auto candidate = draft;
                         candidate.url = address->text().trimmed();
                         candidate.xyzProfile = std::move(profile);
                         const auto status = mapweaver::detail::ValidateXyzConfiguration(candidate.ToXyzSource({}), candidate.GetXyzCrsDefinition(), BudgetLimits());
                         if (!status.IsSuccess())
                         {
                             error->setText(QString::fromStdString(status.GetDiagnostic()));
                             return;
                         }
                         draft = std::move(candidate);
                         dialog.accept();
                     });
    return dialog.exec() == QDialog::Accepted;
}
}
}
