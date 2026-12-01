#include "IdentifyPanel.h"
#include "MapController.h"
#include "WorkbenchChrome.h"
#include <QAbstractItemModel>
#include <algorithm>
#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>

namespace mapweaver
{
namespace app
{
namespace
{
QString Text(const std::string& data)
{
    return QString::fromUtf8(data.data(), static_cast<qsizetype>(data.size()));
}
QString Reason(const Status& status)
{
    if (!status.GetDiagnostic().empty())
    {
        return Text(status.GetDiagnostic());
    }
    switch (status.GetCode())
    {
    case StatusCode::Canceled:
        return QStringLiteral("点选已取消");
    case StatusCode::DeadlineExceeded:
        return QStringLiteral("点选超时");
    case StatusCode::ResourceExhausted:
        return QStringLiteral("点选超过资源限额");
    case StatusCode::Closed:
        return QStringLiteral("地图会话已关闭");
    case StatusCode::QueueFull:
        return QStringLiteral("查询队列已满，请稍后重试");
    default:
        return QStringLiteral("点选未完成（状态 %1）").arg(static_cast<int>(status.GetCode()));
    }
}
QString LayerName(const IdentifyLayerResult& layer)
{
    return QStringLiteral("%1 · #%2").arg(Text(layer.source->GetDisplayName())).arg(layer.source->GetInstanceId());
}
QString RecordName(const IdentifyRecord& record, int row)
{
    return record.id.empty() ? QStringLiteral("要素 %1").arg(row + 1) : Text(record.id);
}
QString Summary(const IdentifyLayerResult& layer)
{
    if (!layer.status.IsSuccess())
    {
        return QStringLiteral("失败：") + Reason(layer.status);
    }
    if (layer.content == IdentifyContent::Text)
    {
        return QStringLiteral("未解释文本 · ") + Text(layer.infoFormat);
    }
    if (layer.content == IdentifyContent::Empty)
    {
        return QStringLiteral("此位置无要素");
    }
    return QStringLiteral("%1 条记录").arg(layer.records.size());
}
}
// 直接索引核心快照；大响应不为每个属性预建 QWidget 或复制一棵文本树。
class IdentifyTree final : public QAbstractItemModel
{
  public:
    explicit IdentifyTree(QObject* parent)
        : QAbstractItemModel(parent)
    {
    }
    void Reset(std::shared_ptr<const IdentifySnapshot> value, int layer, int record)
    {
        beginResetModel();
        snapshot = std::move(value);
        onlyLayer = layer;
        onlyRecord = record;
        endResetModel();
    }
    int columnCount(const QModelIndex& = {}) const override
    {
        return 2;
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        {
            return {};
        }
        return section == 0 ? QStringLiteral("图层 / 要素 / 属性") : QStringLiteral("值");
    }
    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override
    {
        if (row < 0 || column < 0 || column >= 2 || row >= rowCount(parent))
        {
            return {};
        }
        const auto id = !parent.isValid() ? quintptr(0) : (parent.internalId() << 32) | (static_cast<quintptr>(parent.row()) + 1);
        return createIndex(row, column, id);
    }
    QModelIndex parent(const QModelIndex& child) const override
    {
        if (!child.isValid() || !child.internalId())
        {
            return {};
        }
        return createIndex(static_cast<int>((child.internalId() & 0xffffffffULL) - 1), 0, child.internalId() >> 32);
    }
    int rowCount(const QModelIndex& parent = {}) const override
    {
        if (!snapshot || parent.column() > 0)
        {
            return 0;
        }
        if (!parent.isValid())
        {
            return onlyLayer >= 0 ? 1 : static_cast<int>(snapshot->layers.size());
        }
        if (parent.internalId() >> 32)
        {
            return 0;
        }
        if (parent.internalId() == 0)
        {
            const auto& layer = Layer(parent.row());
            return layer.content == IdentifyContent::Features ? (onlyRecord >= 0 ? 1 : static_cast<int>(layer.records.size())) : 1;
        }
        const auto& layer = Layer(static_cast<int>(parent.internalId() - 1));
        return layer.content == IdentifyContent::Features ? static_cast<int>(Record(layer, parent.row()).fields.size()) : 0;
    }
    QVariant data(const QModelIndex& node, int role = Qt::DisplayRole) const override
    {
        if (!snapshot || !node.isValid() || (role != Qt::DisplayRole && role != Qt::AccessibleTextRole))
        {
            return {};
        }
        const auto id = node.internalId();
        const auto& layer = Layer(id == 0 ? node.row() : static_cast<int>((id >> 32 ? id >> 32 : id) - 1));
        if (id == 0)
        {
            return node.column() == 0 ? LayerName(layer) : Summary(layer);
        }
        if (!(id >> 32))
        {
            if (layer.content != IdentifyContent::Features)
            {
                return node.column() == 0 ? Summary(layer) : Text(layer.text);
            }
            const auto& record = Record(layer, node.row());
            return node.column() == 0 ? RecordName(record, onlyRecord >= 0 ? onlyRecord : node.row()) : record.propertiesNull ? QStringLiteral("属性集合为 null")
                                                                                                                              : QStringLiteral("%1 个属性").arg(record.fields.size());
        }
        const auto& field = Record(layer, static_cast<int>((id & 0xffffffffULL) - 1)).fields[static_cast<std::size_t>(node.row())];
        if (node.column() == 0)
        {
            return Text(field.name);
        }
        return field.kind == IdentifyValueKind::Null ? QStringLiteral("null（空值）") : field.kind == IdentifyValueKind::Text && field.value.empty() ? QStringLiteral("\"\"（空字符串）")
                                                                                                                                                     : Text(field.value);
    }

  private:
    const IdentifyLayerResult& Layer(int row) const
    {
        return snapshot->layers[static_cast<std::size_t>(onlyLayer >= 0 ? onlyLayer : row)];
    }
    const IdentifyRecord& Record(const IdentifyLayerResult& layer, int row) const
    {
        return layer.records[static_cast<std::size_t>(onlyRecord >= 0 ? onlyRecord : row)];
    }
    std::shared_ptr<const IdentifySnapshot> snapshot;
    int onlyLayer = -1;
    int onlyRecord = -1;
};

IdentifyPanel::IdentifyPanel(std::shared_ptr<MapSession> session, MapController* controller, std::function<std::uint64_t()> selected, QWidget* parent)
    : QDockWidget(QStringLiteral("识别结果"), parent), session(std::move(session)), controller(controller), selected(std::move(selected))
{
    setObjectName(QStringLiteral("identifyDock"));
    setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    InstallPanelHeader(this, nullptr);
    const auto body = new QWidget(this);
    const auto layout = new QVBoxLayout(body);
    modes = new QComboBox(body);
    modes->setObjectName(QStringLiteral("identifyMode"));
    modes->setAccessibleName(QStringLiteral("识别模式"));
    modes->addItems({QStringLiteral("当前图层"), QStringLiteral("自上而下，首个命中即停"), QStringLiteral("自上而下，全部"), QStringLiteral("从命中结果中选择")});
    message = new QLabel(QStringLiteral("用识别工具点击地图。"), body);
    message->setObjectName(QStringLiteral("identifyMessage"));
    message->setTextFormat(Qt::PlainText);
    message->setWordWrap(true);
    message->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    tree = new QTreeView(body);
    tree->setObjectName(QStringLiteral("identifyTree"));
    tree->setAccessibleName(QStringLiteral("识别属性"));
    model = new IdentifyTree(tree);
    tree->setModel(model);
    tree->setUniformRowHeights(true);
    // 三层树仍给属性名留出可读宽度；长命名空间/值可在下方完整选择复制。
    tree->setIndentation(std::max(10, tree->fontMetrics().height() * 2 / 3));
    tree->header()->resizeSection(0, tree->fontMetrics().horizontalAdvance(QStringLiteral("图层 / 要素 / 属性")) + 3 * tree->indentation() + 20);
    tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    detail = new QPlainTextEdit(body);
    detail->setObjectName(QStringLiteral("identifyValue"));
    detail->setReadOnly(true);
    detail->setPlaceholderText(QStringLiteral("选择记录或属性可查看、复制完整值"));
    layout->addWidget(modes);
    layout->addWidget(message);
    layout->addWidget(tree, 3);
    layout->addWidget(detail, 1);
    setWidget(body);
    timer = new QTimer(this);
    timer->setInterval(30);
    connect(timer, &QTimer::timeout, this, &IdentifyPanel::Poll);
    connect(tree->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& index)
            {
                detail->setPlainText(index.isValid() ? index.siblingAtColumn(0).data().toString() + QLatin1Char('\n') + index.siblingAtColumn(1).data().toString() : QString());
            });
    connect(modes, &QComboBox::currentIndexChanged, this, [this]
            {
                ResetQuery();
                message->setText(QStringLiteral("模式已切换，请点击地图。"));
            });
}
void IdentifyPanel::SetMode(IdentifyMode mode)
{
    modes->setCurrentIndex(static_cast<int>(mode));
}
void IdentifyPanel::Stop()
{
    timer->stop();
    if (task)
    {
        task->Cancel();
    }
    task.reset();
    if (choices)
    {
        choices->close();
    }
}
void IdentifyPanel::ResetQuery()
{
    Stop();
    originalFrame.reset();
    result.reset();
    model->Reset({}, -1, -1);
    detail->clear();
    stale = false;
}
void IdentifyPanel::Query(const int column, const int row, const bool choose, const QPoint& global)
{
    ResetQuery();
    const auto frame = controller->GetFrame();
    auto inform = [this](const QString& text)
    {
        message->setText(text);
        emit Notice(text);
    };
    if (!frame || !controller->IsFrameCurrent() || column < 0 || row < 0)
    {
        inform(QStringLiteral("请点击当前地图内的位置；留白或旧图预览不能用于识别。"));
        return;
    }
    IdentifySpec spec;
    spec.frame = frame;
    spec.column = static_cast<std::uint32_t>(column);
    spec.row = static_cast<std::uint32_t>(row);
    spec.mode = choose ? IdentifyMode::LayerSelection : static_cast<IdentifyMode>(modes->currentIndex());
    selectedAtClick = selected();
    spec.instanceId = selectedAtClick;
    if (!spec.instanceId && spec.mode == IdentifyMode::CurrentLayer && frame->GetMetadata().numVisibleLayers == 1)
    {
        for (const auto& layer : frame->GetMetadata().layers)
        {
            if (layer.isVisible)
            {
                spec.instanceId = layer.source->GetInstanceId();
                break;
            }
        }
    }
    const auto started = session->Identify(spec);
    if (!started.IsSuccess())
    {
        inform(Reason(started.GetStatus()));
        return;
    }
    task = *started.GetValue();
    pendingMode = spec.mode;
    originalFrame = frame;
    clickPosition = global;
    inform(QStringLiteral("正在识别…"));
    timer->start();
}
void IdentifyPanel::CheckContext()
{
    if ((!task && !result) || stale)
    {
        return;
    }
    if (controller->IsFrameCurrent() && controller->GetFrame() == originalFrame.lock() && (pendingMode != IdentifyMode::CurrentLayer || selected() == selectedAtClick))
    {
        return;
    }
    Stop();
    stale = true;
    message->setText(result ? QStringLiteral("上次点击的结果（视图或图层已变化），请重新点击以查询当前位置。") : QStringLiteral("视图或图层已变化，原查询不再显示。"));
}
void IdentifyPanel::Poll()
{
    CheckContext();
    if (!task)
    {
        return;
    }
    const auto outcome = task->GetOutcome();
    if (!outcome.IsSuccess())
    {
        return;
    }
    timer->stop();
    task.reset();
    const auto value = outcome.GetValue()->GetIdentify();
    if (!value.IsSuccess())
    {
        const auto text = Reason(value.GetStatus());
        message->setText(text);
        emit Notice(text);
        return;
    }
    result = *value.GetValue();
    const bool allEmpty = std::all_of(result->layers.begin(), result->layers.end(), [](const IdentifyLayerResult& layer)
                                      {
                                          return layer.content == IdentifyContent::Empty;
                                      });
    if (allEmpty)
    {
        result.reset();
        message->setText(QStringLiteral("此位置未找到要素。"));
        emit Notice(message->text());
        return;
    }
    if (pendingMode == IdentifyMode::LayerSelection)
    {
        Choose();
    }
    else
    {
        Display();
    }
}
void IdentifyPanel::Display(const int layerIndex, const int recordIndex)
{
    if (!result)
    {
        return;
    }
    model->Reset(result, layerIndex, recordIndex);
    QString summary = QStringLiteral("点击像素 (%1, %2) · %3 个图层").arg(result->column).arg(result->row).arg(result->layers.size());
    const auto& layer = result->layers[static_cast<std::size_t>(layerIndex < 0 ? 0 : layerIndex)];
    if ((layerIndex >= 0 || result->layers.size() == 1) && layer.hasRequest)
    {
        summary += QStringLiteral(" · 源片 (%1, %2)").arg(layer.sourceColumn).arg(layer.sourceRow);
    }
    message->setText(summary);
    emit Notice(QStringLiteral("识别已返回，详见识别结果。"));
    show();
    raise();
    if (model->rowCount() > 0)
    {
        const auto first = model->index(0, 0);
        tree->expand(first);
        const auto child = model->index(0, 0, first);
        tree->expand(child);
        tree->setCurrentIndex(child.isValid() ? child : first);
    }
}
void IdentifyPanel::Choose()
{
    // 菜单只消费这一轮已经返回的记录；关闭/换视图不启动第二次网络请求。
    const auto menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("identifyCandidates"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    choices = menu;
    int hits = 0, firstLayer = -1;
    for (std::size_t index = 0; index < result->layers.size(); index++)
    {
        const auto& layer = result->layers[index];
        if (layer.content != IdentifyContent::Features && layer.content != IdentifyContent::Text)
        {
            continue;
        }
        const auto position = static_cast<int>(index);
        if (firstLayer < 0)
        {
            firstLayer = position;
        }
        hits += layer.content == IdentifyContent::Text ? 1 : static_cast<int>(layer.records.size());
        if (layer.records.size() < 2)
        {
            connect(menu->addAction(LayerName(layer)), &QAction::triggered, this, [this, position]
                    {
                        Display(position);
                    });
        }
        else
        {
            const auto sub = menu->addMenu(LayerName(layer));
            connect(sub->addAction(QStringLiteral("此层全部记录")), &QAction::triggered, this, [this, position]
                    {
                        Display(position);
                    });
            // 极多记录仍可在树里逐条选择；不为一次点选在 GUI 线程预建无限菜单项。
            const auto limit = std::min<std::size_t>(layer.records.size(), 32);
            for (std::size_t record = 0; record < limit; record++)
            {
                const auto row = static_cast<int>(record);
                connect(sub->addAction(RecordName(layer.records[record], row)), &QAction::triggered, this, [this, position, row]
                        {
                            Display(position, row);
                        });
            }
            if (limit < layer.records.size())
            {
                sub->addAction(QStringLiteral("其余记录请在“此层全部记录”中查看"))->setEnabled(false);
            }
        }
    }
    if (hits <= 1)
    {
        menu->deleteLater();
        Display(result->layers.size() == 1 ? firstLayer : -1);
        return;
    }
    menu->addSeparator();
    connect(menu->addAction(QStringLiteral("查看全部结果与诊断")), &QAction::triggered, this, [this]
            {
                Display();
            });
    message->setText(QStringLiteral("请选择本次点击要查看的结果。"));
    menu->popup(clickPosition);
}
}
}
