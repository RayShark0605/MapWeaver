#include "MapViewDialog.h"
#include "WorkbenchChrome.h"
#include "MapController.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

namespace mapweaver
{
namespace app
{
MapViewDialog::MapViewDialog(MapController* inputController, std::shared_ptr<MapSession> inputSession, std::shared_ptr<const CrsSnapshot> initialCrs, const std::array<double, 4>* initialExtent, QWidget* parent)
    : QDialog(parent), controller(inputController), session(std::move(inputSession)), crs(std::move(initialCrs))
{
    setWindowTitle(QStringLiteral("高级显示范围"));
    resize(620, 540);
    const auto page = CreateWorkbenchDialogPage(this, UiIcon::FullExtent, QStringLiteral("精确设置显示范围"));
    const auto layout = page.body;
    const auto explanation = new QLabel(QStringLiteral("先校验坐标系，再按其轴与单位输入边界。仅切换坐标系时，请用“画布坐标系”。"), this);
    explanation->setTextFormat(Qt::PlainText);
    explanation->setWordWrap(true);
    layout->addWidget(explanation);
    const auto form = new QFormLayout();
    ConfigureWorkbenchForm(form);
    dialect = new QComboBox(this);
    dialect->setObjectName(QStringLiteral("targetCrsDialect"));
    dialect->addItem(QStringLiteral("权威标识（例如 EPSG:32650）"), static_cast<int>(CrsDialect::Authority));
    dialect->addItem(QStringLiteral("WKT2 / WKT1 / Esri WKT"), static_cast<int>(CrsDialect::Wkt));
    dialect->addItem(QStringLiteral("PROJJSON"), static_cast<int>(CrsDialect::ProjJson));
    dialect->addItem(QStringLiteral("旧式PROJ CRS定义"), static_cast<int>(CrsDialect::Proj));
    form->addRow(QStringLiteral("定义形式"), dialect);
    layout->addLayout(form);
    definition = new QPlainTextEdit(this);
    definition->setObjectName(QStringLiteral("targetCrsDefinition"));
    definition->setAccessibleName(QStringLiteral("坐标系定义"));
    definition->setTabChangesFocus(true);
    definition->setPlaceholderText(QStringLiteral("输入准确标识或完整二维CRS定义；UTF-8最多64KiB。"));
    definition->setMaximumHeight(150);
    layout->addWidget(definition);
    resolve = new QPushButton(QStringLiteral("校验坐标系"), this);
    resolve->setObjectName(QStringLiteral("resolveTargetCrs"));
    layout->addWidget(resolve);
    axes = new QLabel(this);
    axes->setObjectName(QStringLiteral("crsAxes"));
    axes->setTextFormat(Qt::PlainText);
    axes->setWordWrap(true);
    layout->addWidget(axes);
    const auto extentForm = new QFormLayout();
    ConfigureWorkbenchForm(extentForm);
    const QStringList names{QStringLiteral("viewMinX"), QStringLiteral("viewMinY"), QStringLiteral("viewMaxX"), QStringLiteral("viewMaxY")};
    const QStringList labels{QStringLiteral("显示X最小值"), QStringLiteral("显示Y最小值"), QStringLiteral("显示X最大值"), QStringLiteral("显示Y最大值")};
    for (std::size_t index = 0; index < extentEditors.size(); index++)
    {
        extentEditors[index] = new QLineEdit(this);
        extentEditors[index]->setObjectName(names[static_cast<qsizetype>(index)]);
        extentEditors[index]->setPlaceholderText(QStringLiteral("有限十进制数；采用上方所示原单位"));
        extentForm->addRow(labels[static_cast<qsizetype>(index)], extentEditors[index]);
        if (initialExtent)
        {
            extentEditors[index]->setText(QString::number((*initialExtent)[index], 'g', 17));
        }
        connect(extentEditors[index], &QLineEdit::textChanged, this, &MapViewDialog::UpdateAcceptance);
    }
    layout->addLayout(extentForm);
    diagnostic = new QLabel(this);
    diagnostic->setObjectName(QStringLiteral("crsValidationStatus"));
    diagnostic->setTextFormat(Qt::PlainText);
    diagnostic->setWordWrap(true);
    layout->addWidget(diagnostic);
    buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->setObjectName(QStringLiteral("viewButtons"));
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("应用范围"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    page.footer->addWidget(buttons);
    timer = new QTimer(this);
    timer->setInterval(20);
    connect(timer, &QTimer::timeout, this, &MapViewDialog::PollResolve);
    connect(definition, &QPlainTextEdit::textChanged, this, &MapViewDialog::DefinitionChanged);
    connect(dialect, &QComboBox::currentIndexChanged, this, &MapViewDialog::DefinitionChanged);
    connect(resolve, &QPushButton::clicked, this, &MapViewDialog::StartResolve);
    connect(buttons, &QDialogButtonBox::accepted, this, &MapViewDialog::AcceptInput);
    connect(buttons, &QDialogButtonBox::rejected, this, &MapViewDialog::reject);
    if (crs)
    {
        const QSignalBlocker blockDefinition(definition);
        const QSignalBlocker blockDialect(dialect);
        definition->setPlainText(QString::fromStdString(crs->GetDefinition().text));
        dialect->setCurrentIndex(dialect->findData(static_cast<int>(crs->GetDefinition().dialect)));
    }
    ShowAxes();
    UpdateAcceptance();
}
MapViewDialog::~MapViewDialog()
{
    CancelResolve();
}
void MapViewDialog::CancelResolve()
{
    timer->stop();
    if (resolution)
    {
        resolution->Cancel();
        resolution.reset();
    }
    resolve->setEnabled(true);
}
void MapViewDialog::DefinitionChanged()
{
    const bool hadInterpretation = crs != nullptr || resolution != nullptr;
    CancelResolve();
    crs.reset();
    selected = Result<ViewSpec>::Failure(Status::Error(StatusCode::NotReady, OperationStage::Validation, "CRS定义已经改变，需要重新校验"));
    if (hadInterpretation)
    {
        for (const auto editor : extentEditors)
        {
            editor->clear(); // 不把旧坐标参考的数值暗带入新参考。
        }
    }
    diagnostic->setText(QStringLiteral("定义尚未校验；原地图未被修改。"));
    ShowAxes();
    UpdateAcceptance();
}
void MapViewDialog::StartResolve()
{
    CancelResolve();
    selected = Result<ViewSpec>::Failure(Status::Error(StatusCode::NotReady, OperationStage::Validation, "尚未取得当前CRS解释"));
    const auto text = definition->toPlainText();
    const auto bytes = text.toUtf8();
    const auto selectedDialect = static_cast<CrsDialect>(dialect->currentData().toInt());
    if (crs && crs->GetDefinition().dialect == selectedDialect && crs->GetDefinition().text == bytes.toStdString())
    {
        // 只保留编辑器原本明确持有的同一快照；不是凭同名/同文本关联两个未知参考。
        diagnostic->setText(QStringLiteral("定义未改变，保留已由核心解释的同一CRS快照及其参考归属。"));
        ShowAxes();
        UpdateAcceptance();
        return;
    }
    crs.reset();
    if (bytes.isEmpty() || bytes.size() > 65536 || QString::fromUtf8(bytes) != text || !session)
    {
        diagnostic->setText(QStringLiteral("校验失败：需要非空、合法UTF-8且不超过64KiB的CRS定义。"));
        ShowAxes();
        UpdateAcceptance();
        return;
    }
    const CrsDefinition input{selectedDialect, bytes.toStdString()};
    const auto started = session->ResolveCrs(input);
    if (!started.IsSuccess())
    {
        diagnostic->setText(QStringLiteral("校验失败：") + QString::fromStdString(started.GetStatus().GetDiagnostic()));
        ShowAxes();
        UpdateAcceptance();
        return;
    }
    resolution = *started.GetValue();
    resolve->setEnabled(false);
    diagnostic->setText(QStringLiteral("核心正在解释CRS；尚未提交地图场景。"));
    ShowAxes();
    UpdateAcceptance();
    timer->start();
}
void MapViewDialog::PollResolve()
{
    if (!resolution)
    {
        return;
    }
    const auto outcome = resolution->GetOutcome();
    if (!outcome.IsSuccess())
    {
        return;
    }
    const auto resolved = outcome.GetValue()->GetCrs();
    resolution.reset();
    timer->stop();
    resolve->setEnabled(true);
    if (resolved.IsSuccess())
    {
        crs = *resolved.GetValue();
        diagnostic->setText(QStringLiteral("CRS已由核心解释；范围和所有来源的直通条件仍须场景准入。"));
    }
    else
    {
        diagnostic->setText(QStringLiteral("校验失败：") + QString::fromStdString(resolved.GetStatus().GetDiagnostic()));
    }
    ShowAxes();
    UpdateAcceptance();
}
void MapViewDialog::ShowAxes()
{
    if (!crs)
    {
        axes->setText(QStringLiteral("尚无当前CRS的轴/单位解释。"));
        return;
    }
    QStringList lines;
    const auto& originalAxes = crs->GetAxes();
    for (std::size_t index = 0; index < originalAxes.size(); index++)
    {
        const auto& axis = originalAxes[index];
        lines.append(QStringLiteral("原轴%1：%2；方向%3；单位%4").arg(index + 1).arg(QString::fromStdString(axis.name), QString::fromStdString(axis.direction), QString::fromStdString(axis.unitName)));
    }
    const auto mapping = crs->GetDefaultDisplayMapping();
    if (mapping.IsSuccess())
    {
        const auto& value = *mapping.GetValue();
        lines.append(QStringLiteral("显示X = 原轴%1 × %2；显示Y = 原轴%3 × %4。数值范围不表示地面等距。").arg(value.xAxisIndex + 1).arg(value.xSign).arg(value.yAxisIndex + 1).arg(value.ySign));
    }
    else
    {
        lines.append(QStringLiteral("解析成功，但不能证明缺省显示映射：") + QString::fromStdString(mapping.GetStatus().GetDiagnostic()));
    }
    axes->setText(lines.join(QLatin1Char('\n')));
}
bool MapViewDialog::ReadExtent(std::array<double, 4>& extent) const
{
    for (std::size_t index = 0; index < extent.size(); index++)
    {
        bool valid = false;
        extent[index] = QLocale::c().toDouble(extentEditors[index]->text(), &valid);
        if (!valid || !std::isfinite(extent[index]))
        {
            return false;
        }
    }
    return extent[0] < extent[2] && extent[1] < extent[3];
}
void MapViewDialog::UpdateAcceptance()
{
    if (!buttons)
    {
        return;
    }
    std::array<double, 4> extent{};
    buttons->button(QDialogButtonBox::Ok)->setEnabled(controller && crs && !resolution && crs->GetDefaultDisplayMapping().IsSuccess() && ReadExtent(extent));
}
void MapViewDialog::AcceptInput()
{
    std::array<double, 4> extent{};
    if (!controller || !crs || resolution || !ReadExtent(extent))
    {
        diagnostic->setText(QStringLiteral("尚无可靠CRS或合法有限范围。"));
        return;
    }
    const auto view = controller->MakeView(crs, extent);
    if (!view.IsSuccess())
    {
        diagnostic->setText(QStringLiteral("范围不可用：") + QString::fromStdString(view.GetStatus().GetDiagnostic()));
        return;
    }
    selected = view;
    QDialog::accept();
}
Result<ViewSpec> MapViewDialog::GetView() const
{
    return selected;
}
void MapViewDialog::reject()
{
    CancelResolve();
    QDialog::reject();
}
} // namespace app
} // namespace mapweaver
