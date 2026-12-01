#include "WmtsLayerDialog.h"
#include "WorkbenchChrome.h"
#include "image/RasterFormat.h"
#include "wms/FeatureInfo.h"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>

namespace mapweaver
{
namespace app
{
bool ChooseWmtsLayer(WmtsLayerSelection& selection, QWidget* parent, const bool forceDialog)
{
    const auto& layers = selection.source->GetLayers();
    const auto layer = std::find_if(layers.begin(), layers.end(), [&](const WmtsLayerInfo& item) { return item.identifier == selection.layer; });
    if (layer == layers.end())
    {
        return false;
    }
    const auto effective = [&](const WmtsDimensionInfo& dimension)
    {
        const auto found = std::find_if(selection.dimensions.begin(), selection.dimensions.end(), [&](const std::pair<std::string, std::string>& value) { return value.first == dimension.identifier; });
        return found == selection.dimensions.end() ? dimension.defaultValue : found->second;
    };
    const bool hasParameters = !selection.style.empty() && !selection.matrixSet.empty() && !selection.format.empty() && std::all_of(layer->dimensions.begin(), layer->dimensions.end(), [&](const WmtsDimensionInfo& dimension)
    {
        return !effective(dimension).empty();
    });
    if (!forceDialog && hasParameters)
    {
        if (layer->hasTileKvp && selection.binding != WmtsTileBinding::Rest && !selection.tileTemplateId)
        {
            return true;
        }
        const auto eligible = selection.source->GetEligibleResourceTemplates(selection, WmtsResourceKind::Tile, selection.format);
        if (selection.binding != WmtsTileBinding::Kvp && (selection.tileTemplateId ? std::find(eligible.begin(), eligible.end(), selection.tileTemplateId) != eligible.end() : eligible.size() == 1))
        {
            return true;
        }
    }
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("添加 WMTS 图层"));
    dialog.resize(555, 465);
    const auto page = CreateWorkbenchDialogPage(&dialog, UiIcon::Tiles, QString::fromStdString(layer->title.empty() ? layer->identifier : layer->title));
    const auto form = new QFormLayout();
    ConfigureWorkbenchForm(form);
    page.body->addLayout(form);
    const auto makeCombo = [&](const QString& name, const QString& label)
    {
        const auto combo = new QComboBox(&dialog);
        combo->setObjectName(name);
        combo->setAccessibleName(label);
        form->addRow(label, combo);
        return combo;
    };
    const auto style = makeCombo(QStringLiteral("wmtsStyle"), QStringLiteral("样式"));
    for (const auto& entry : layer->styles)
    {
        style->addItem(QString::fromStdString(entry.title.empty() ? entry.identifier : entry.title), QString::fromStdString(entry.identifier));
    }
    style->setCurrentIndex(style->findData(QString::fromStdString(selection.style)));
    const auto format = makeCombo(QStringLiteral("wmtsFormat"), QStringLiteral("图像格式"));
    for (const auto& entry : layer->formats)
    {
        if (detail::IsRenderedImageType(entry))
        {
            format->addItem(QString::fromStdString(entry));
        }
    }
    format->setCurrentIndex(format->findText(QString::fromStdString(selection.format)));
    const auto matrix = makeCombo(QStringLiteral("wmtsMatrixSet"), QStringLiteral("矩阵集 / 坐标系"));
    for (const auto& link : layer->links)
    {
        const auto& sets = selection.source->GetMatrixSets();
        const auto set = std::find_if(sets.begin(), sets.end(), [&](const WmtsMatrixSetInfo& candidate) { return candidate.identifier == link.matrixSet; });
        if (set != sets.end() && set->status.IsSuccess() && set->crs && link.status.IsSuccess())
        {
            matrix->addItem(QString::fromStdString(set->identifier + " · " + set->supportedCrs), QString::fromStdString(set->identifier));
        }
    }
    matrix->setCurrentIndex(matrix->findData(QString::fromStdString(selection.matrixSet)));
    std::vector<QComboBox*> values;
    for (const auto& dimension : layer->dimensions)
    {
        const auto combo = makeCombo(QStringLiteral("wmtsDimension"), QString::fromStdString(dimension.identifier));
        combo->setEditable(true);
        for (const auto& value : dimension.values)
        {
            combo->addItem(QString::fromStdString(value));
        }
        combo->setCurrentIndex(-1);
        combo->setEditText(QString::fromStdString(effective(dimension)));
        values.push_back(combo);
    }
    const auto tile = makeCombo(QStringLiteral("wmtsTileTemplate"), QStringLiteral("瓦片请求"));
    std::vector<std::pair<std::string, QComboBox*>> information;
    for (const auto& offered : layer->infoFormats)
    {
        if (detail::SelectInfoFormat({offered}, offered).empty() || std::any_of(information.begin(), information.end(), [&](const auto& entry) { return entry.first == offered; }))
        {
            continue;
        }
        const auto combo = makeCombo(QStringLiteral("wmtsInfoTemplate") + QString::number(information.size()), QStringLiteral("点查 · ") + QString::fromStdString(offered));
        information.emplace_back(offered, combo);
    }
    page.body->addStretch();
    const auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    const auto ok = buttons->button(QDialogButtonBox::Ok);
    ok->setText(QStringLiteral("添加到地图"));
    page.footer->addWidget(buttons);
    const auto readParameters = [&]
    {
        auto candidate = selection;
        candidate.style = style->currentData().toString().toStdString();
        candidate.format = format->currentText().toStdString();
        candidate.matrixSet = matrix->currentData().toString().toStdString();
        candidate.dimensions.clear();
        for (std::size_t index = 0; index < values.size(); index++)
        {
            const auto& dimension = layer->dimensions[index];
            const auto value = values[index]->currentText().trimmed().toStdString();
            const bool originallyExplicit = std::any_of(selection.dimensions.begin(), selection.dimensions.end(), [&](const auto& entry) { return entry.first == dimension.identifier; });
            if (originallyExplicit || !dimension.hasDefault || value != dimension.defaultValue)
            {
                candidate.dimensions.emplace_back(dimension.identifier, value);
            }
        }
        return candidate;
    };
    const auto validate = [&]
    {
        ok->setEnabled(style->currentIndex() >= 0 && matrix->currentIndex() >= 0 && format->currentIndex() >= 0 && tile->currentIndex() >= 0 && tile->currentData().isValid() &&
                       std::all_of(values.begin(), values.end(), [](const QComboBox* value) { return !value->currentText().trimmed().isEmpty(); }));
    };
    const auto fill = [&](QComboBox* combo, const WmtsLayerSelection& candidate, const WmtsResourceKind kind, const std::string& mime, const std::uint64_t initial, const bool first)
    {
        const QSignalBlocker blocked(combo);
        const bool image = kind == WmtsResourceKind::Tile;
        const bool kvp = image ? layer->hasTileKvp : layer->hasFeatureInfoKvp;
        const auto old = first ? QVariant::fromValue<qulonglong>(initial) : combo->currentData();
        const auto ids = candidate.source->GetEligibleResourceTemplates(candidate, kind, mime);
        combo->clear();
        if (kvp)
        {
            combo->addItem(image ? QStringLiteral("KVP · 使用服务声明的瓦片地址") : QStringLiteral("KVP · 使用服务声明的点查地址"), QVariant::fromValue<qulonglong>(0));
        }
        else if (image && ids.size() != 1)
        {
            combo->addItem(ids.empty() ? QStringLiteral("没有适用的瓦片模板") : QStringLiteral("请选择一个 REST 瓦片模板"));
        }
        else if (!image)
        {
            const auto label = ids.empty() ? QStringLiteral("不可用：没有适用的点查模板") : ids.size() == 1 ? QStringLiteral("自动 · 唯一可用的 REST 点查模板") : QStringLiteral("暂不使用：有多个点查模板");
            combo->addItem(label, QVariant::fromValue<qulonglong>(0));
        }
        for (const auto id : ids)
        {
            const auto found = std::find_if(layer->resourceTemplates.begin(), layer->resourceTemplates.end(), [&](const WmtsResourceTemplateInfo& entry) { return entry.id == id && entry.kind == kind; });
            if (found == layer->resourceTemplates.end())
            {
                continue;
            }
            auto label = QStringLiteral("REST · ") + QString::fromStdString(found->displayLabel);
            QStringList dimensions;
            for (const auto& dimension : found->dimensionPlaceholders)
            {
                dimensions.push_back(QString::fromStdString(dimension));
            }
            if (!dimensions.empty())
            {
                label += QStringLiteral(" · 维度：") + dimensions.join(QStringLiteral("、"));
            }
            combo->addItem(label, QVariant::fromValue<qulonglong>(id));
        }
        const auto previous = old.isValid() ? combo->findData(old) : -1;
        combo->setCurrentIndex(previous >= 0 ? previous : 0);
    };
    const auto rebuild = [&](const bool first)
    {
        const auto candidate = readParameters();
        fill(tile, candidate, WmtsResourceKind::Tile, candidate.format, selection.tileTemplateId, first);
        for (const auto& entry : information)
        {
            const auto saved = std::find_if(selection.featureInfoTemplateIds.begin(), selection.featureInfoTemplateIds.end(), [&](const auto& item) { return item.first == entry.first; });
            fill(entry.second, candidate, WmtsResourceKind::FeatureInfo, entry.first, saved == selection.featureInfoTemplateIds.end() ? 0 : saved->second, first);
        }
        validate();
    };
    for (const auto combo : {style, format, matrix})
    {
        QObject::connect(combo, &QComboBox::currentIndexChanged, &dialog, [&] { rebuild(false); });
    }
    for (const auto combo : values)
    {
        QObject::connect(combo, &QComboBox::currentTextChanged, &dialog, [&] { rebuild(false); });
    }
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(tile, &QComboBox::currentIndexChanged, &dialog, validate);
    rebuild(true);
    if (dialog.exec() != QDialog::Accepted)
    {
        return false;
    }
    auto accepted = readParameters();
    // 两类选择独立：选择 REST 瓦片不强制可选点查脱离 KVP，反之亦然。
    accepted.binding = WmtsTileBinding::Automatic;
    accepted.tileTemplateId = tile->currentData().toULongLong();
    accepted.featureInfoTemplateIds.clear();
    for (const auto& entry : information)
    {
        const auto id = entry.second->currentData().toULongLong();
        if (id)
        {
            accepted.featureInfoTemplateIds.emplace_back(entry.first, id);
        }
    }
    selection = std::move(accepted);
    return true;
}
}
}
