#include "ArcGisLayerDialog.h"
#include "WorkbenchChrome.h"
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QSpinBox>
#include <algorithm>
#include <limits>

namespace mapweaver
{
namespace app
{
namespace
{
bool ReadTimeInstant(const QString& value, std::int64_t& milliseconds)
{
    const auto text = value.trimmed();
    bool integer = false;
    const auto epoch = text.toLongLong(&integer, 10);
    if (integer)
    {
        milliseconds = epoch;
        return true;
    }
    // 不把没有时区的字符串按这台计算机的时区解释；线上传给服务的始终是 UTC 毫秒。
    const auto date = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!date.isValid() || !text.contains(QLatin1Char('T'), Qt::CaseInsensitive) || (date.timeSpec() != Qt::UTC && date.timeSpec() != Qt::OffsetFromUTC))
    {
        return false;
    }
    milliseconds = date.toMSecsSinceEpoch();
    return true;
}
}
bool ChooseArcGisLayer(ArcGisLayerSelection& selection, QWidget* parent)
{
    const auto& catalog = *selection.source;
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("添加 ArcGIS 图层"));
    dialog.resize(510, 320);
    const auto page = CreateWorkbenchDialogPage(&dialog, UiIcon::Raster, QString::fromStdString(catalog.GetTitle()));
    const auto form = new QFormLayout();
    ConfigureWorkbenchForm(form);
    page.body->addLayout(form);
    const auto modes = new QComboBox(&dialog);
    modes->setObjectName(QStringLiteral("arcGisRenderMode"));
    modes->addItem(QStringLiteral("自动（整图优先缓存）"), static_cast<int>(ArcGisRenderMode::Automatic));
    const bool cache = catalog.GetTileInfo().rendered && selection.layerIds.empty();
    if (cache)
    {
        modes->addItem(QStringLiteral("服务缓存瓦片"), static_cast<int>(ArcGisRenderMode::CachedTiles));
    }
    if (catalog.CanExport())
    {
        modes->addItem(QStringLiteral("按视图动态出图"), static_cast<int>(ArcGisRenderMode::DynamicExport));
    }
    modes->setCurrentIndex(modes->findData(static_cast<int>(selection.mode)));
    form->addRow(QStringLiteral("出图方式"), modes);
    const auto formats = new QComboBox(&dialog);
    formats->setObjectName(QStringLiteral("arcGisFormat"));
    form->addRow(QStringLiteral("图像格式"), formats);
    const auto dpi = new QSpinBox(&dialog);
    dpi->setObjectName(QStringLiteral("arcGisLayerDpi"));
    dpi->setRange(1, std::numeric_limits<int>::max());
    const auto effectiveDpi = selection.mapDpi ? selection.mapDpi : catalog.GetConnectionSpec().defaultMapDpi;
    dpi->setValue(static_cast<int>(std::min(effectiveDpi, static_cast<std::uint32_t>(std::numeric_limits<int>::max()))));
    form->addRow(QStringLiteral("MapServer 制图 DPI"), dpi);
    const auto quality = new QSpinBox(&dialog);
    quality->setObjectName(QStringLiteral("arcGisCompressionQuality"));
    quality->setRange(-1, 100);
    quality->setSpecialValueText(QStringLiteral("不指定（服务默认）"));
    quality->setValue(selection.compressionQuality);
    form->addRow(QStringLiteral("JPEG 压缩质量"), quality);
    const auto tiffCompression = new QComboBox(&dialog);
    tiffCompression->setObjectName(QStringLiteral("arcGisTiffCompression"));
    tiffCompression->addItem(QStringLiteral("服务默认"), static_cast<int>(ArcGisTiffCompression::ServiceDefault));
    tiffCompression->addItem(QStringLiteral("不压缩"), static_cast<int>(ArcGisTiffCompression::None));
    tiffCompression->addItem(QStringLiteral("JPEG"), static_cast<int>(ArcGisTiffCompression::Jpeg));
    tiffCompression->addItem(QStringLiteral("LZ77"), static_cast<int>(ArcGisTiffCompression::Lz77));
    tiffCompression->setCurrentIndex(tiffCompression->findData(static_cast<int>(selection.tiffCompression)));
    form->addRow(QStringLiteral("TIFF 压缩方式"), tiffCompression);
    const auto instant = new QLineEdit(&dialog);
    instant->setObjectName(QStringLiteral("arcGisTimeInstant"));
    instant->setMaxLength(96);
    instant->setPlaceholderText(QStringLiteral("留空使用服务默认；如 2020-01-02T00:00:00Z 或 UTC 毫秒"));
    if (selection.hasTimeInstant)
    {
        instant->setText(QString::number(selection.timeUtcMilliseconds));
    }
    form->addRow(QStringLiteral("单一时刻"), instant);
    const auto& time = catalog.GetTimeInfo();
    form->setRowVisible(instant, time.supportsTime);
    if (time.hasExtent)
    {
        instant->setToolTip(QStringLiteral("服务声明范围（UTC 毫秒）：%1 到 %2。范围不是实际命中保证。").arg(time.startUtcMilliseconds).arg(time.endUtcMilliseconds));
    }
    const auto update = [&]
    {
        formats->clear();
        const auto mode = static_cast<ArcGisRenderMode>(modes->currentData().toInt());
        const bool tiled = mode == ArcGisRenderMode::CachedTiles || (mode == ArcGisRenderMode::Automatic && cache);
        form->setRowVisible(dpi, !tiled && catalog.GetKind() == ArcGisResourceKind::MapServer);
        formats->setEnabled(!tiled);
        if (tiled)
        {
            formats->addItem(QString::fromStdString(catalog.GetTileInfo().format));
            return;
        }
        formats->addItem(QStringLiteral("自动选择"), QString());
        for (const auto& format : catalog.GetExportFormats())
        {
            if (catalog.CanUseExportFormat(format))
            {
                formats->addItem(QString::fromStdString(format), QString::fromStdString(format));
            }
        }
    };
    QObject::connect(modes, &QComboBox::currentIndexChanged, &dialog, update);
    update();
    const int initialFormat = formats->findText(QString::fromStdString(selection.format), Qt::MatchFixedString);
    if (initialFormat >= 0 && formats->isEnabled())
    {
        formats->setCurrentIndex(initialFormat);
    }
    const auto explanation = new QLabel(cache ? QStringLiteral("缓存使用服务已渲染的整图；动态出图采用服务实际返回的范围。") : QStringLiteral("此项使用动态出图；不会用融合了其他子层的缓存代替。"), &dialog);
    explanation->setWordWrap(true);
    page.body->addWidget(explanation);
    const auto diagnostic = new QLabel(&dialog);
    diagnostic->setObjectName(QStringLiteral("arcGisTimeDiagnostic"));
    diagnostic->setTextFormat(Qt::PlainText);
    diagnostic->setWordWrap(true);
    page.body->addWidget(diagnostic);
    page.body->addStretch();
    const auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("添加到地图"));
    const auto validate = [&]
    {
        const auto mode = static_cast<ArcGisRenderMode>(modes->currentData().toInt());
        const bool tiled = mode == ArcGisRenderMode::CachedTiles || (mode == ArcGisRenderMode::Automatic && cache);
        const bool specified = !instant->text().trimmed().isEmpty();
        instant->setEnabled(time.supportsTime && (!tiled || specified));
        const auto currentFormat = formats->currentData().toString();
        const auto compression = static_cast<ArcGisTiffCompression>(tiffCompression->currentData().toInt());
        const bool supportsTiff = !tiled && catalog.GetKind() == ArcGisResourceKind::ImageServer && currentFormat.compare(QStringLiteral("tiff"), Qt::CaseInsensitive) == 0;
        form->setRowVisible(tiffCompression, supportsTiff || compression != ArcGisTiffCompression::ServiceDefault);
        const bool supportsQuality = !tiled && catalog.CanUseCompressionQuality(currentFormat.toStdString(), compression);
        form->setRowVisible(quality, supportsQuality || quality->value() >= 0);
        QString error;
        std::int64_t ignored = 0;
        if (specified && (tiled || !time.supportsTime))
        {
            error = QStringLiteral("指定时刻需要支持时间的动态出图。请选择动态方式，或清空时刻使用服务默认。");
        }
        else if (specified && !ReadTimeInstant(instant->text(), ignored))
        {
            error = QStringLiteral("请输入单个 UTC 毫秒整数，或带 Z／明确时区偏移的 ISO 日期时间。");
        }
        else if (compression != ArcGisTiffCompression::ServiceDefault && !supportsTiff)
        {
            error = QStringLiteral("此出图方式不使用 TIFF 压缩方式。请选择动态 TIFF，或将压缩方式改为“服务默认”。");
        }
        else if (quality->value() >= 0 && !supportsQuality)
        {
            error = QStringLiteral("此格式不使用 JPEG 压缩质量。请选择动态 JPEG、JPGPNG 或 TIFF/JPEG，或将质量改为“不指定”。");
        }
        diagnostic->setText(error);
        diagnostic->setVisible(!error.isEmpty());
        buttons->button(QDialogButtonBox::Ok)->setEnabled(error.isEmpty());
    };
    QObject::connect(modes, &QComboBox::currentIndexChanged, &dialog, validate);
    QObject::connect(formats, &QComboBox::currentIndexChanged, &dialog, validate);
    QObject::connect(quality, &QSpinBox::valueChanged, &dialog, validate);
    QObject::connect(tiffCompression, &QComboBox::currentIndexChanged, &dialog, validate);
    QObject::connect(instant, &QLineEdit::textChanged, &dialog, validate);
    validate();
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    page.footer->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
    {
        return false;
    }
    selection.mode = static_cast<ArcGisRenderMode>(modes->currentData().toInt());
    selection.compressionQuality = quality->value();
    selection.tiffCompression = static_cast<ArcGisTiffCompression>(tiffCompression->currentData().toInt());
    if (!dpi->isHidden())
    {
        selection.mapDpi = static_cast<std::uint32_t>(dpi->value());
    }
    selection.format = formats->isEnabled() ? formats->currentData().toString().toStdString() : std::string();
    selection.hasTimeInstant = !instant->text().trimmed().isEmpty();
    selection.timeUtcMilliseconds = 0;
    if (selection.hasTimeInstant && !ReadTimeInstant(instant->text(), selection.timeUtcMilliseconds))
    {
        return false;
    }
    return true;
}
}
}
