#include "WmsLayerDialog.h"
#include "image/PngFormat.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QStandardItemModel>
#include <QVBoxLayout>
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
}
WmsLayerDialog::WmsLayerDialog(const WmsLayerSelection& input, QWidget* parent)
    : QDialog(parent), initial(input)
{
    setWindowTitle(QStringLiteral("添加 WMS 图层"));
    setObjectName(QStringLiteral("wmsLayerDialog"));
    resize(620, 290);
    const auto layout = new QVBoxLayout(this);
    const auto& layer = initial.source->GetLayers()[static_cast<std::size_t>(initial.layerId - 1)];
    const auto title = new QLabel(QString::fromStdString(layer.title.empty() ? layer.name : layer.title), this);
    title->setTextFormat(Qt::PlainText);
    auto titleFont = title->font();
    titleFont.setBold(true);
    title->setFont(titleFont);
    layout->addWidget(title);
    const auto form = new QFormLayout();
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
        const bool supported = mapweaver::detail::IsPngMediaType(format);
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
    layout->addLayout(form);
    const auto note = new QLabel(QStringLiteral("默认参数已自动选好，可直接添加。请求坐标系与地图坐标系可以不同，地图显示会自动重投影。"), this);
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addStretch();
    const auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("添加"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}
WmsLayerSelection WmsLayerDialog::GetSelection() const
{
    auto selection = initial;
    selection.styleKind = styles->currentIndex() == 0 ? WmsStyleKind::ServiceDefault : WmsStyleKind::Named;
    selection.styleName = styles->currentData().toString().toStdString();
    selection.format = formats->currentData().toString().toStdString();
    selection.crsIdentifier = crs->currentData().toString().toStdString();
    return selection;
}
}
}
