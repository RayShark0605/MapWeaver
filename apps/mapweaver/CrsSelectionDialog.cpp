#include "CrsSelectionDialog.h"
#include "WorkbenchChrome.h"
#include <QScrollArea>
#include "CrsAreaPreview.h"
#include "CrsTableView.h"
#include "CustomCrsDialog.h"
#include "MapController.h"
#include <mapweaver/CrsMetadataSnapshot.h>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QSplitter>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>
namespace mapweaver
{
namespace app
{
CrsSelectionDialog::CrsSelectionDialog(MapController* inputController, std::shared_ptr<MapSession> inputSession, CustomCrsLibrary* inputLibrary, QWidget* parent)
    : QDialog(parent), controller(inputController), session(std::move(inputSession)), library(inputLibrary)
{
    setWindowTitle(QStringLiteral("画布坐标系"));
    resize(1160, 740);
    setMinimumSize(360, 260);
    const auto page = CreateWorkbenchDialogPage(this, UiIcon::Crs, QStringLiteral("选择画布坐标系"), true);
    const auto layout = page.body;
    const auto filters = new QHBoxLayout();
    authority = new QComboBox(this);
    authority->setObjectName(QStringLiteral("crsAuthorityFilter"));
    authority->addItem(QStringLiteral("全部来源"), QString());
    type = new QComboBox(this);
    type->setObjectName(QStringLiteral("crsTypeFilter"));
    type->addItem(QStringLiteral("全部类型"), -1);
    type->addItem(QStringLiteral("地理坐标系（二维）"), static_cast<int>(CrsCatalogKind::Geographic2D));
    type->addItem(QStringLiteral("投影坐标系"), static_cast<int>(CrsCatalogKind::Projected));
    type->addItem(QStringLiteral("工程坐标系"), static_cast<int>(CrsCatalogKind::Engineering));
    type->addItem(QStringLiteral("其他／自定义"), static_cast<int>(CrsCatalogKind::Other));
    search = new QLineEdit(this);
    search->setObjectName(QStringLiteral("crsSearch"));
    search->setClearButtonEnabled(true);
    search->setAccessibleName(QStringLiteral("搜索坐标系"));
    search->addAction(GetUiIcon(UiIcon::Search), QLineEdit::LeadingPosition);
    authority->setAccessibleName(QStringLiteral("坐标系来源"));
    type->setAccessibleName(QStringLiteral("坐标系类型"));
    search->setPlaceholderText(QStringLiteral("搜索名称、来源、代码；空格可组合，例如 EPSG 3857"));
    deprecated = new QCheckBox(QStringLiteral("显示已弃用"), this);
    deprecated->setObjectName(QStringLiteral("crsShowDeprecated"));
    filters->addWidget(search, 1);
    filters->addWidget(authority);
    filters->addWidget(type);
    filters->addWidget(deprecated);
    layout->addLayout(filters);
    const auto shortcuts = new QHBoxLayout();
    const auto current = new QPushButton(QStringLiteral("定位当前画布"), this);
    current->setObjectName(QStringLiteral("crsCurrent"));
    layerShortcut = new QComboBox(this);
    layerShortcut->setObjectName(QStringLiteral("crsLayerShortcut"));
    layerShortcut->addItem(QStringLiteral("定位已加载图层的CRS…"));
    const auto custom = new QPushButton(QStringLiteral("管理自定义坐标系…"), this);
    custom->setObjectName(QStringLiteral("manageCustomCrs"));
    shortcuts->addWidget(current);
    shortcuts->addWidget(layerShortcut);
    shortcuts->addStretch();
    shortcuts->addWidget(custom);
    layout->addLayout(shortcuts);
    const auto splitter = new QSplitter(this);
    table = new CrsTableView(splitter);
    table->setObjectName(QStringLiteral("crsTable"));
    model = new CrsCatalogModel(this);
    proxy = new CrsCatalogFilterModel(model, this);
    table->setModel(proxy);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(25);
    table->setWordWrap(false);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->setColumnWidth(1, 65);
    table->setColumnWidth(2, 90);
    table->setColumnWidth(3, 130);
    table->setSortingEnabled(true);
    table->sortByColumn(2, Qt::AscendingOrder);
    const auto right = new QSplitter(Qt::Vertical, splitter);
    const auto information = new QWidget(right);
    const auto informationLayout = new QVBoxLayout(information);
    informationLayout->setContentsMargins(0, 0, 0, 0);
    const auto metadataScroll = new QScrollArea(information);
    metadataScroll->setWidgetResizable(true);
    metadataScroll->setFrameShape(QFrame::NoFrame);
    metadataScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    metadataScroll->setAccessibleName(QStringLiteral("坐标系信息"));
    details = new QLabel(metadataScroll);
    details->setObjectName(QStringLiteral("crsDetails"));
    details->setTextFormat(Qt::PlainText);
    details->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    details->setWordWrap(true);
    details->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    metadataScroll->setWidget(details);
    informationLayout->addWidget(metadataScroll, 1);
    informationLayout->addWidget(new QLabel(QStringLiteral("完整 WKT"), information));
    wkt = new QPlainTextEdit(information);
    wkt->setObjectName(QStringLiteral("crsWkt"));
    wkt->setReadOnly(true);
    wkt->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    wkt->setLineWrapMode(QPlainTextEdit::NoWrap);
    informationLayout->addWidget(wkt, 1);
    const auto areaPanel = new QWidget(right);
    const auto areaLayout = new QVBoxLayout(areaPanel);
    areaLayout->setContentsMargins(0, 0, 0, 0);
    areaLayout->addWidget(new QLabel(QStringLiteral("适用范围"), areaPanel));
    preview = new CrsAreaPreview(areaPanel);
    areaLayout->addWidget(preview, 1);
    areaDescription = new QPlainTextEdit(areaPanel);
    areaDescription->setObjectName(QStringLiteral("crsAreaDescription"));
    areaDescription->setAccessibleName(QStringLiteral("适用范围说明"));
    areaDescription->setReadOnly(true);
    areaDescription->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    areaDescription->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    areaDescription->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    areaDescription->setTabChangesFocus(true);
    areaDescription->setFrameShape(QFrame::NoFrame);
    areaDescription->setMinimumHeight(52);
    areaDescription->setMaximumHeight(80);
    areaLayout->addWidget(areaDescription);
    right->setSizes({260, 370});
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    splitter->setSizes({650, 480});
    layout->addWidget(splitter, 1);
    currentLabel = new QLabel(this);
    currentLabel->setTextFormat(Qt::PlainText);
    currentLabel->setWordWrap(true);
    currentLabel->setObjectName(QStringLiteral("crsAppliedLabel"));
    layout->addWidget(currentLabel);
    status = new QLabel(this);
    status->setObjectName(QStringLiteral("crsSelectionStatus"));
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Apply | QDialogButtonBox::Cancel, this);
    buttons->setObjectName(QStringLiteral("crsButtons"));
    buttons->button(QDialogButtonBox::Apply)->setText(QStringLiteral("应用到画布"));
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    page.footer->addWidget(buttons);
    setTabOrder(search, authority);
    setTabOrder(authority, type);
    search->setFocus();
    timer = new QTimer(this);
    timer->setInterval(20);
    connect(timer, &QTimer::timeout, this, &CrsSelectionDialog::Poll);
    connect(search, &QLineEdit::textChanged, this, &CrsSelectionDialog::UpdateFilters);
    connect(authority, &QComboBox::currentIndexChanged, this, &CrsSelectionDialog::UpdateFilters);
    connect(type, &QComboBox::currentIndexChanged, this, &CrsSelectionDialog::UpdateFilters);
    connect(deprecated, &QCheckBox::toggled, this, &CrsSelectionDialog::UpdateFilters);
    connect(table->selectionModel(), &QItemSelectionModel::currentChanged, this, &CrsSelectionDialog::SelectionChanged);
    connect(current, &QPushButton::clicked, this, &CrsSelectionDialog::SelectCurrent);
    connect(layerShortcut, &QComboBox::activated, this, [this](const int index)
            {
                if (index > 0 && index <= layerCrs.size())
                {
                    SelectRow(model->FindActual(layerCrs[index - 1]));
                }
            });
    connect(custom, &QPushButton::clicked, this, [this]
            {
                if (!library)
                {
                    return;
                }
                CancelApply();
                CustomCrsDialog manager(library, this);
                manager.exec();
                RebuildRows();
            });
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, [this]
            {
                ApplySelection(false);
            });
    connect(buttons, &QDialogButtonBox::accepted, this, [this]
            {
                ApplySelection(true);
            });
    connect(buttons, &QDialogButtonBox::rejected, this, &CrsSelectionDialog::reject);
    if (controller)
    {
        connect(controller, &MapController::CanvasCrsChangeFinished, this, [this](const std::uint64_t revision, const Status& completion)
                {
                    if (!pendingApply || revision != pendingApply)
                    {
                        return;
                    }
                    pendingApply = 0;
                    UpdateCurrentLabel();
                    if (completion.IsSuccess())
                    {
                        SetStatusText(QStringLiteral("已应用到画布。"));
                        UpdateButtons();
                        if (closeAfterApply)
                        {
                            accept();
                        }
                    }
                    else
                    {
                        SetStatusText(QStringLiteral("未应用：") + QString::fromStdString(completion.GetDiagnostic()));
                        UpdateButtons();
                    }
                });
    }
    RebuildRows();
    if (session)
    {
        CrsCatalogQuery query;
        query.includeDeprecated = true;
        const auto started = session->ListCrs(query);
        if (started.IsSuccess())
        {
            catalogTask = *started.GetValue();
            timer->start();
        }
        else
        {
            SetStatusText(QString::fromStdString(started.GetStatus().GetDiagnostic()));
        }
    }
    UpdateButtons();
}
CrsSelectionDialog::~CrsSelectionDialog()
{
    CancelApply();
    CancelDetails();
    if (catalogTask)
    {
        catalogTask->Cancel();
    }
}
void CrsSelectionDialog::reject()
{
    CancelApply();
    CancelDetails();
    if (catalogTask)
    {
        catalogTask->Cancel();
        catalogTask.reset();
    }
    timer->stop();
    QDialog::reject();
}
void CrsSelectionDialog::CancelApply()
{
    const auto revision = pendingApply;
    pendingApply = 0;
    if (revision && controller)
    {
        controller->CancelCanvasCrsChange(revision);
    }
}
void CrsSelectionDialog::CancelDetails()
{
    if (detailsTask)
    {
        detailsTask->Cancel();
        detailsTask.reset();
    }
}
void CrsSelectionDialog::RebuildRows()
{
    const auto previous = selected;
    bool restored = false;
    QModelIndex nextIndex;
    {
        const QScopedValueRollback<bool> guard(rebuildingRows, true);
        model->Rebuild(catalog, library);
        const auto crs = controller ? controller->GetCanvasCrs() : nullptr;
        if (crs)
        {
            model->AddActual(crs, QStringLiteral("当前画布自定义坐标系"));
        }
        const QSignalBlocker blockLayer(layerShortcut);
        layerShortcut->clear();
        layerShortcut->addItem(QStringLiteral("定位已加载图层的CRS…"));
        layerCrs.clear();
        const auto scene = controller ? controller->GetScene() : nullptr;
        if (scene)
        {
            for (const auto& layer : scene->layers)
            {
                const auto sourceCrs = layer.source->GetCrs();
                const auto label = QStringLiteral("图层 #%1 · %2").arg(layer.source->GetInstanceId()).arg(QString::fromStdString(sourceCrs->GetDefinition().dialect == CrsDialect::Authority ? sourceCrs->GetDefinition().text : "自定义CRS"));
                model->AddActual(sourceCrs, label);
                layerCrs.push_back(sourceCrs);
                layerShortcut->addItem(label);
            }
        }
        if (previous && !previous->custom && previous->actual && model->FindActual(previous->actual) < 0)
        {
            model->AddActual(previous->actual, QString::fromStdString(previous->entry.name));
        }
        const QSignalBlocker blockAuthority(authority);
        const auto previousAuthority = authority->currentData().toString();
        authority->clear();
        authority->addItem(QStringLiteral("全部来源"), QString());
        QSet<QString> sources;
        for (int row = 0; row < model->rowCount(); row++)
        {
            sources.insert(QString::fromStdString(model->GetChoice(model->index(row, 0))->entry.authority));
        }
        if (!previousAuthority.isEmpty())
        {
            sources.insert(previousAuthority);
        }
        auto sorted = sources.values();
        sorted.sort();
        for (const auto& source : sorted)
        {
            authority->addItem(source == QStringLiteral("USER") ? QStringLiteral("自定义") : source, source);
        }
        authority->setCurrentIndex(std::max(0, authority->findData(previousAuthority)));
        UpdateFilters();
        UpdateCurrentLabel();
        if (previous)
        {
            const int row = model->FindChoice(*previous);
            nextIndex = row >= 0 ? proxy->mapFromSource(model->index(row, 0)) : QModelIndex();
            if (row >= 0 && !nextIndex.isValid())
            {
                // 身份仍在，只是临时名称/类型迁入了标准目录；保留可见选择，不伪装用户改选。
                proxy->SetRetainedRow(row);
                nextIndex = proxy->mapFromSource(model->index(row, 0));
            }
            if (nextIndex.isValid())
            {
                selected = *model->GetChoice(model->index(row, 0));
                restored = true;
            }
        }
        else
        {
            const auto currentIndex = crs ? proxy->mapFromSource(model->index(model->FindActual(crs), 0)) : QModelIndex();
            if (currentIndex.isValid() && search->text().trimmed().isEmpty() && authority->currentData().toString().isEmpty() && type->currentData().toInt() < 0)
            {
                nextIndex = currentIndex;
            }
            else if (proxy->rowCount())
            {
                nextIndex = proxy->index(0, 0);
            }
        }
        table->setCurrentIndex(nextIndex);
    }
    if (restored)
    {
        table->scrollTo(nextIndex, QAbstractItemView::EnsureVisible);
        UpdateButtons();
    }
    else
    {
        SelectionChanged();
        if (previous && !nextIndex.isValid())
        {
            SetStatusText(QStringLiteral("所选坐标系已更新或删除，请重新选择。"));
        }
    }
}
void CrsSelectionDialog::SelectRow(const int row)
{
    if (row < 0)
    {
        return;
    }
    auto index = proxy->mapFromSource(model->index(row, 0));
    if (!index.isValid())
    {
        search->clear();
        authority->setCurrentIndex(0);
        type->setCurrentIndex(0);
        deprecated->setChecked(true);
        index = proxy->mapFromSource(model->index(row, 0));
    }
    if (index == table->currentIndex())
    {
        SelectionChanged();
    }
    else
    {
        table->setCurrentIndex(index);
    }
    table->scrollTo(index, QAbstractItemView::PositionAtCenter);
}
void CrsSelectionDialog::SelectCurrent()
{
    if (controller && controller->GetCanvasCrs())
    {
        const int row = model->AddActual(controller->GetCanvasCrs(), QStringLiteral("当前画布坐标系"));
        search->clear();
        authority->setCurrentIndex(0);
        type->setCurrentIndex(0);
        SelectRow(row);
    }
}
void CrsSelectionDialog::UpdateFilters()
{
    proxy->SetFilters(search->text(), authority->currentData().toString(), type->currentData().toInt(), deprecated->isChecked());
    if (!proxy->rowCount() && !rebuildingRows)
    {
        SelectionChanged();
        SetStatusText(QStringLiteral("没有匹配的坐标系；可清除搜索或调整来源／类型筛选。"));
    }
}
void CrsSelectionDialog::SelectionChanged()
{
    if (rebuildingRows)
    {
        return;
    }
    CancelApply();
    CancelDetails();
    selected.reset();
    selectedCrs.reset();
    details->clear();
    wkt->clear();
    preview->SetArea({}, {});
    areaDescription->clear();
    const auto choice = model->GetChoice(proxy->mapToSource(table->currentIndex()));
    if (!choice || !session)
    {
        UpdateButtons();
        return;
    }
    selected = *choice;
    const auto definition = choice->actual ? choice->actual->GetDefinition() : choice->custom ? choice->custom->definition
                                                                                              : CrsDefinition{CrsDialect::Authority, choice->entry.identifier};
    details->setText(QString::fromStdString(choice->entry.name));
    SetStatusText(QStringLiteral("正在读取坐标系…"));
    const auto started = session->InspectCrs(definition);
    if (started.IsSuccess())
    {
        detailsTask = *started.GetValue();
        timer->start();
    }
    else
    {
        SetStatusText(QString::fromStdString(started.GetStatus().GetDiagnostic()));
    }
    UpdateButtons();
}
void CrsSelectionDialog::Poll()
{
    if (catalogTask)
    {
        const auto outcome = catalogTask->GetOutcome();
        if (outcome.IsSuccess())
        {
            catalogTask.reset();
            const auto result = outcome.GetValue()->GetCrsCatalog();
            if (result.IsSuccess())
            {
                catalog = *result.GetValue();
                RebuildRows();
            }
            else
            {
                SetStatusText(QString::fromStdString(result.GetStatus().GetDiagnostic()));
            }
        }
    }
    if (detailsTask)
    {
        const auto outcome = detailsTask->GetOutcome();
        if (!outcome.IsSuccess())
        {
            return;
        }
        detailsTask.reset();
        const auto result = outcome.GetValue()->GetCrsMetadata();
        if (!result.IsSuccess())
        {
            SetStatusText(QString::fromStdString(result.GetStatus().GetDiagnostic()));
            UpdateButtons();
            return;
        }
        const auto metadata = *result.GetValue();
        wkt->setPlainText(QString::fromStdString(metadata->GetCanonicalWkt()));
        QString text = QStringLiteral("名称：%1\n类型：%2\n标识：%3\n天体：%4\n基准：%5\n椭球：%6\n投影：%7")
                           .arg(QString::fromStdString(metadata->GetName()), QString::fromStdString(metadata->GetTypeName()), QString::fromStdString(metadata->GetAuthorityIdentifier()), QString::fromStdString(metadata->GetCelestialBodyName()), QString::fromStdString(metadata->GetDatumName()), QString::fromStdString(metadata->GetEllipsoidName()), QString::fromStdString(metadata->GetProjectionMethodName()));
        for (const auto& axis : metadata->GetAxes())
        {
            text += QStringLiteral("\n原轴：%1 · %2 · %3（SI系数 %4）").arg(QString::fromStdString(axis.name), QString::fromStdString(axis.direction), QString::fromStdString(axis.unitName)).arg(axis.unitToSi, 0, 'g', 12);
        }
        details->setText(text);
        preview->SetArea(metadata->GetAreaOfUse(), QString::fromStdString(metadata->GetCelestialBodyName()));
        areaDescription->setPlainText(preview->GetDescription());
        const auto interpreted = metadata->GetResolvedCrs();
        Status usable = interpreted.GetStatus();
        if (interpreted.IsSuccess())
        {
            // 模型行可能早于首次解释建立；完成时重新读取同条目/修订的实际缓存，
            // 不能把新生成的等文本工程参考替换已经保存于当前Runtime的原快照。
            const auto cached = selected && selected->custom && library ? library->FindResolved(*selected->custom) : nullptr;
            const auto actual = cached ? cached : selected && selected->actual ? selected->actual
                                                                               : *interpreted.GetValue();
            const auto mapping = actual->GetDefaultDisplayMapping();
            usable = mapping.GetStatus();
            if (mapping.IsSuccess())
            {
                selectedCrs = actual;
                if (selected && selected->custom && library)
                {
                    library->RememberResolved(*selected->custom, actual);
                }
            }
        }
        SetStatusText(selectedCrs ? QString() : QStringLiteral("无法应用：") + QString::fromStdString(usable.GetDiagnostic()));
        UpdateButtons();
    }
    if (!catalogTask && !detailsTask)
    {
        timer->stop();
    }
}
void CrsSelectionDialog::ApplySelection(const bool closeAfterSuccess)
{
    if (!controller || !selectedCrs || detailsTask || pendingApply)
    {
        return;
    }
    closeAfterApply = closeAfterSuccess;
    const auto started = controller->RequestCanvasCrs(selectedCrs);
    if (!started.IsSuccess())
    {
        SetStatusText(QString::fromStdString(started.GetStatus().GetDiagnostic()));
        return;
    }
    pendingApply = *started.GetValue();
    SetStatusText(QStringLiteral("正在应用坐标系…"));
    UpdateButtons();
}
void CrsSelectionDialog::SetStatusText(const QString& text)
{
    status->setText(text);
    status->setVisible(!text.isEmpty());
}
void CrsSelectionDialog::UpdateButtons()
{
    const bool enabled = controller && selectedCrs && !detailsTask && !pendingApply;
    buttons->button(QDialogButtonBox::Apply)->setEnabled(enabled);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(enabled);
}
void CrsSelectionDialog::UpdateCurrentLabel()
{
    const auto crs = controller ? controller->GetCanvasCrs() : nullptr;
    QString label = QStringLiteral("未设置");
    if (crs)
    {
        label = crs->GetDefinition().dialect == CrsDialect::Authority ? QString::fromStdString(crs->GetDefinition().text) : QStringLiteral("自定义坐标系");
        if (library)
        {
            for (const auto& record : library->GetRecords())
            {
                if (library->FindResolved(record) == crs)
                {
                    label = record.name;
                    break;
                }
            }
        }
    }
    currentLabel->setText(QStringLiteral("当前画布：") + label + QString());
}
}
}
