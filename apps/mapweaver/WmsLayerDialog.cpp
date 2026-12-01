#include "WmsLayerDialog.h"
#include "WorkbenchChrome.h"
#include "wms/WmsRasterFormat.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStandardItemModel>
#include <QVBoxLayout>
#include <QSpinBox>
#include <limits>
#include <algorithm>

namespace mapweaver
{
namespace app
{
namespace
{
void SetChoiceEnabled(QComboBox& choices, const int index, const bool enabled, const QString& reason)
{
    const auto model = qobject_cast<QStandardItemModel*>(choices.model());
    if (model && model->item(index))
    {
        model->item(index)->setEnabled(enabled);
        model->item(index)->setToolTip(reason);
    }
}
void AddChoiceRow(QFormLayout& form, const QString& title, QComboBox& choices)
{
    if (choices.count() == 1)
    {
        const auto value = new QLabel(choices.currentText(), choices.parentWidget());
        value->setTextFormat(Qt::PlainText);
        value->setWordWrap(true);
        form.addRow(title, value);
        choices.hide();
    }
    else
    {
        form.addRow(title, &choices);
    }
}
const std::string* ExplicitValue(const WmsLayerSelection& selection, const WmsDimension& dimension)
{
    const auto name = QString::fromStdString(dimension.name);
    const auto found = std::find_if(selection.dimensions.begin(), selection.dimensions.end(), [&](const auto& item)
    {
        return name.compare(QString::fromStdString(item.first), Qt::CaseInsensitive) == 0;
    });
    return found == selection.dimensions.end() ? nullptr : &found->second;
}
}
bool WmsLayerDialog::NeedsDimensionChoice(const WmsLayerSelection& selection)
{
    if (!selection.source || selection.layerId == 0 || selection.layerId > selection.source->GetLayers().size())
    {
        return false;
    }
    const auto& dimensions = selection.source->GetLayers()[static_cast<std::size_t>(selection.layerId - 1)].dimensions;
    return std::any_of(dimensions.begin(), dimensions.end(), [&](const WmsDimension& dimension)
    {
        const auto value = ExplicitValue(selection, dimension);
        return value ? !dimension.AcceptsSingleValue(*value) : !dimension.hasDefault || !dimension.AcceptsSingleValue(dimension.defaultValue, false);
    });
}
WmsLayerDialog::WmsLayerDialog(const WmsLayerSelection& input, QWidget* parent)
    : QDialog(parent), initial(input)
{
    setWindowTitle(QStringLiteral("添加 WMS 图层"));
    setObjectName(QStringLiteral("wmsLayerDialog"));
    resize(620, 290);
    const auto& layer = initial.source->GetLayers()[static_cast<std::size_t>(initial.layerId - 1)];
    const auto page = CreateWorkbenchDialogPage(this, UiIcon::Raster, QStringLiteral("图层参数"));
    const auto layout = page.body;
    const auto title = new QLabel(this);
    title->setTextFormat(Qt::PlainText);
    title->setWordWrap(true);
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    title->setText(QString::fromStdString(layer.title.empty() ? layer.name : layer.title));
    layout->addWidget(title);
    const auto form = new QFormLayout();
    ConfigureWorkbenchForm(form);
    geoServerDpi = new QSpinBox(this);
    geoServerDpi->setObjectName(QStringLiteral("layerGeoServerDpi"));
    geoServerDpi->setRange(0, std::numeric_limits<int>::max());
    geoServerDpi->setSpecialValueText(QStringLiteral("不添加厂商 DPI"));
    geoServerDpi->setValue(initial.geoServerDpi < 0 ? initial.source->GetConnectionSpec().defaultGeoServerDpi : initial.geoServerDpi);
    styles = new QComboBox(this);
    styles->setObjectName(QStringLiteral("layerStyle"));
    styles->addItem(QStringLiteral("服务默认"), QString());
    for (const auto& style : layer.styles)
    {
        styles->addItem(QString::fromStdString(style.title.empty() ? style.name : style.title), QString::fromStdString(style.name));
        SetChoiceEnabled(*styles, styles->count() - 1, style.metadataStatus.IsSuccess(), QString::fromStdString(style.metadataStatus.GetDiagnostic()));
    }
    styles->setCurrentIndex(initial.styleKind == WmsStyleKind::ServiceDefault ? 0 : styles->findData(QString::fromStdString(initial.styleName)));
    formats = new QComboBox(this);
    formats->setObjectName(QStringLiteral("layerFormat"));
    for (const auto& format : initial.source->GetFormats())
    {
        formats->addItem(QString::fromStdString(format), QString::fromStdString(format));
        const bool supported = mapweaver::detail::IsSupportedWmsRasterFormat(format);
        SetChoiceEnabled(*formats, formats->count() - 1, supported, supported ? QString() : QStringLiteral("当前图像后端尚未实现该编码"));
    }
    formats->setCurrentIndex(formats->findData(QString::fromStdString(initial.format)));
    crs = new QComboBox(this);
    crs->setObjectName(QStringLiteral("layerRequestCrs"));
    for (const auto& identifier : layer.GetCrsIdentifiers())
    {
        const auto& candidates = initial.source->GetCrsCandidates();
        const auto found = std::find_if(candidates.begin(), candidates.end(), [&](const WmsCrsCandidate& candidate)
        {
            return candidate.identifier == identifier;
        });
        const bool usable = found != candidates.end() && found->status.IsSuccess() && found->crs && found->crs->GetDefaultDisplayMapping().IsSuccess();
        auto label = QString::fromStdString(identifier);
        if (usable && found->crs->GetDefinition().text.compare(0, 5, "ESRI:") == 0 && found->crs->GetDefinition().text != identifier)
        {
            label += QStringLiteral("（兼容 %1）").arg(QString::fromStdString(found->crs->GetDefinition().text));
        }
        crs->addItem(label, QString::fromStdString(identifier));
        SetChoiceEnabled(*crs, crs->count() - 1, usable, usable ? QString() : QStringLiteral("当前无法解释该坐标系"));
    }
    crs->setCurrentIndex(crs->findData(QString::fromStdString(initial.crsIdentifier)));
    AddChoiceRow(*form, QStringLiteral("样式"), *styles);
    AddChoiceRow(*form, QStringLiteral("图像格式"), *formats);
    AddChoiceRow(*form, QStringLiteral("请求坐标系"), *crs);
    for (const auto& dimension : layer.dimensions)
    {
        const auto combo = new QComboBox(this);
        combo->setEditable(true);
        combo->setInsertPolicy(QComboBox::NoInsert);
        combo->setObjectName(QStringLiteral("wmsDimension_%1").arg(QString::fromStdString(dimension.name)));
        combo->setAccessibleName(QString::fromStdString(dimension.name));
        const bool usableDefault = dimension.hasDefault && dimension.AcceptsSingleValue(dimension.defaultValue, false);
        combo->setProperty("usableDefault", usableDefault);
        combo->lineEdit()->setMaxLength(65536);
        combo->lineEdit()->setPlaceholderText(usableDefault ? QStringLiteral("使用服务默认：%1").arg(QString::fromStdString(dimension.defaultValue)) : QStringLiteral("请选择或输入一个值（必填）"));
        // 选项只提供有界的枚举快捷方式，不展开区间。完整值域始终由同一核心校验。
        std::size_t offset = 0;
        for (std::size_t index = 0; index < 128 && offset < dimension.domain.size() && offset < 8192; index++)
        {
            const auto end = dimension.domain.find(',', offset);
            const auto length = (end == std::string::npos ? dimension.domain.size() : end) - offset;
            if (length != 0 && length <= 512)
            {
                const auto item = QString::fromStdString(dimension.domain.substr(offset, length)).trimmed();
                if (!item.isEmpty() && !item.contains(QChar('/')))
                {
                    combo->addItem(item);
                }
            }
            if (end == std::string::npos)
            {
                break;
            }
            offset = end + 1;
        }
        combo->setCurrentIndex(-1);
        const auto explicitValue = ExplicitValue(initial, dimension);
        combo->setEditText(explicitValue ? QString::fromStdString(*explicitValue) : QString());
        form->addRow(QStringLiteral("%1（%2）").arg(QString::fromStdString(dimension.name), QString::fromStdString(dimension.units)), combo);
        const auto domain = QString::fromStdString(dimension.domain.substr(0, 512)) + (dimension.domain.size() > 512 ? QStringLiteral("…") : QString());
        if (!domain.isEmpty())
        {
            const auto hint = new QLabel(QStringLiteral("服务声明：%1").arg(domain), this);
            hint->setTextFormat(Qt::PlainText);
            hint->setWordWrap(true);
            form->addRow(QString(), hint);
        }
        dimensionValues.push_back(combo);
    }
    form->addRow(QStringLiteral("GeoServer 制图 DPI"), geoServerDpi);
    layout->addLayout(form);
    const auto note = new QLabel(QStringLiteral("这些参数用于请求图层，不改变画布坐标系。"), this);
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addStretch();
    const auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("添加"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    page.footer->addWidget(buttons);
    const auto ok = buttons->button(QDialogButtonBox::Ok);
    const auto update = [this, ok]()
    {
        ok->setEnabled(std::all_of(dimensionValues.begin(), dimensionValues.end(), [](const QComboBox* value)
        {
            return value->property("usableDefault").toBool() || !value->currentText().trimmed().isEmpty();
        }));
    };
    for (const auto combo : dimensionValues)
    {
        connect(combo, &QComboBox::currentTextChanged, this, update);
    }
    update();
    connect(buttons, &QDialogButtonBox::accepted, this, [this, note]()
    {
        const auto& dimensions = initial.source->GetLayers()[static_cast<std::size_t>(initial.layerId - 1)].dimensions;
        for (std::size_t index = 0; index < dimensionValues.size(); index++)
        {
            const auto combo = dimensionValues[index];
            const auto value = combo->currentText().trimmed().toStdString();
            if (value.empty() ? !combo->property("usableDefault").toBool() : !dimensions[index].AcceptsSingleValue(value))
            {
                note->setTextFormat(Qt::PlainText);
                note->setText(QStringLiteral("“%1”需要服务声明范围内的一个值，不能输入列表或区间。").arg(QString::fromStdString(dimensions[index].name)));
                combo->setFocus();
                return;
            }
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}
WmsLayerSelection WmsLayerDialog::GetSelection() const
{
    auto selection = initial;
    selection.geoServerDpi = geoServerDpi->value();
    selection.styleKind = styles->currentIndex() == 0 ? WmsStyleKind::ServiceDefault : WmsStyleKind::Named;
    selection.styleName = styles->currentData().toString().toStdString();
    selection.format = formats->currentData().toString().toStdString();
    selection.crsIdentifier = crs->currentData().toString().toStdString();
    selection.dimensions.clear();
    const auto& dimensions = initial.source->GetLayers()[static_cast<std::size_t>(initial.layerId - 1)].dimensions;
    for (std::size_t index = 0; index < dimensionValues.size(); index++)
    {
        const auto value = dimensionValues[index]->currentText().trimmed().toStdString();
        if (!value.empty())
        {
            selection.dimensions.emplace_back(dimensions[index].name, value);
        }
    }
    return selection;
}
}
}
