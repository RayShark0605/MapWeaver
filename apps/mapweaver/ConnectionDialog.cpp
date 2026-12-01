#include "ConnectionDialog.h"
#include "SignedImageTargets.h"
#include "ConnectionAuthEditor.h"
#include "ArcGisIdentityDialog.h"
#include "XyzProfileDialog.h"
#include <QSpinBox>
#include <QHBoxLayout>
#include "WorkbenchChrome.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextOption>
#include <QVBoxLayout>
#include <limits>

namespace mapweaver
{
namespace app
{
namespace
{
QString GroupName(const ConnectionProtocol protocol)
{
    return GetConnectionRoot(protocol) == 0 ? QStringLiteral("WMS/WMTS") : GetConnectionProtocolName(protocol);
}
}
ConnectionDialog::ConnectionDialog(const ConnectionRecord& input, QWidget* parent)
    : ConnectionDialog(input, input.id.isNull() ? ConnectionDialogMode::GlobalCreate : ConnectionDialogMode::Edit, parent)
{
}
ConnectionDialog::ConnectionDialog(const ConnectionRecord& input, const ConnectionDialogMode mode, QWidget* parent)
    : QDialog(parent), connection(input)
{
    setWindowTitle(mode == ConnectionDialogMode::Edit ? QStringLiteral("编辑连接") : QStringLiteral("新建连接"));
    resize(650, 330);
    if (connection.id.isNull())
    {
        connection.id = QUuid::createUuid();
    }
    const auto page = CreateWorkbenchDialogPage(this, UiIcon::Connection, mode == ConnectionDialogMode::Edit ? QStringLiteral("修改服务连接") : QStringLiteral("连接到地图服务"));
    const auto layout = page.body;
    const auto form = new QFormLayout();
    ConfigureWorkbenchForm(form);
    name = new QLineEdit(connection.name, this);
    name->setMaxLength(65536);
    name->setObjectName(QStringLiteral("connectionName"));
    url = new QPlainTextEdit(this);
    url->setObjectName(QStringLiteral("connectionUrl"));
    url->setPlainText(connection.url);
    url->setPlaceholderText(QStringLiteral("输入一个完整的服务地址；长链接会自动折行显示"));
    url->setTabChangesFocus(true);
    url->setWordWrapMode(QTextOption::WrapAnywhere);
    url->setMinimumHeight(100);
    url->setMaximumHeight(180);
    form->addRow(QStringLiteral("名称"), name);
    if (mode == ConnectionDialogMode::GlobalCreate)
    {
        protocol = new QComboBox(this);
        protocol->setObjectName(QStringLiteral("connectionProtocol"));
        for (const auto value : {ConnectionProtocol::Wms, ConnectionProtocol::Xyz, ConnectionProtocol::ArcGisRest})
        {
            protocol->addItem(GroupName(value), static_cast<int>(value));
        }
        const auto selected = connection.protocol == ConnectionProtocol::Wmts ? ConnectionProtocol::Wms : connection.protocol;
        protocol->setCurrentIndex(protocol->findData(static_cast<int>(selected)));
        form->addRow(QStringLiteral("服务类型"), protocol);
        connect(protocol, &QComboBox::currentIndexChanged, this, &ConnectionDialog::UpdateValidation);
    }
    else
    {
        const auto type = new QLabel(GroupName(connection.protocol), this);
        type->setObjectName(QStringLiteral("connectionProtocol"));
        type->setTextFormat(Qt::PlainText);
        type->setTextInteractionFlags(Qt::TextSelectableByMouse);
        form->addRow(QStringLiteral("服务类型"), type);
    }
    form->addRow(QStringLiteral("服务地址"), url);
    serviceFields = form;
    const auto makeDpi = [&](const QString& title, const QString& objectName, const QString& defaultText, const ConnectionProtocol forProtocol)
    {
        const auto field = new QSpinBox(this);
        field->setObjectName(objectName);
        field->setRange(0, std::numeric_limits<int>::max());
        field->setSpecialValueText(defaultText);
        field->setValue(connection.protocol == forProtocol ? connection.defaultServiceDpi : 0);
        form->addRow(title, field);
        return field;
    };
    wmsDefaultDpi = makeDpi(QStringLiteral("GeoServer WMS 制图 DPI"), QStringLiteral("wmsDefaultDpi"), QStringLiteral("不添加厂商 DPI"), ConnectionProtocol::Wms);
    arcDefaultDpi = makeDpi(QStringLiteral("MapServer 制图 DPI"), QStringLiteral("arcDefaultDpi"), QStringLiteral("服务默认（96）"), ConnectionProtocol::ArcGisRest);
    signedTargets = new QPlainTextEdit(this);
    signedTargets->setObjectName(QStringLiteral("arcSignedImageTargets"));
    signedTargets->setTabChangesFocus(true);
    signedTargets->setMaximumHeight(74);
    signedTargets->setPlainText(WriteSignedImageTargets(connection.signedImageTargetRoots));
    signedTargets->setPlaceholderText(QStringLiteral("留空：仅允许连接同源 HTTPS。跨源或 HTTP 须每行填写允许的原点/路径，不要粘贴签名链接。"));
    signedTargets->setToolTip(QStringLiteral("目标覆盖该路径及其子路径。明确填写 http:// 将允许在该范围内明文发送当次签名。"));
    form->addRow(QStringLiteral("签名图像附加目标"), signedTargets);
    xyzOptions = new QWidget(this);
    const auto zoomLayout = new QHBoxLayout(xyzOptions);
    zoomLayout->setContentsMargins(0, 0, 0, 0);
    const auto makeZoom = [&](const QString& label, const QString& objectName, const int value)
    {
        const auto spin = new QSpinBox(xyzOptions);
        spin->setRange(0, 30);
        spin->setObjectName(objectName);
        spin->setAccessibleName(label);
        spin->setValue(value);
        zoomLayout->addWidget(new QLabel(label, xyzOptions));
        zoomLayout->addWidget(spin);
        connect(spin, &QSpinBox::valueChanged, this, &ConnectionDialog::UpdateValidation);
        return spin;
    };
    minZoom = makeZoom(QStringLiteral("最小级别"), QStringLiteral("xyzMinZoom"), connection.xyzMinZoom);
    maxZoom = makeZoom(QStringLiteral("最大级别"), QStringLiteral("xyzMaxZoom"), connection.xyzMaxZoom);
    const auto advancedXyz = new QPushButton(QStringLiteral("网格、模板与署名…"), xyzOptions);
    advancedXyz->setObjectName(QStringLiteral("xyzAdvanced"));
    zoomLayout->addWidget(advancedXyz);
    connect(advancedXyz, &QPushButton::clicked, this, [this]
    {
        auto draft = connection;
        draft.protocol = ConnectionProtocol::Xyz;
        draft.url = url->toPlainText().trimmed();
        draft.xyzMinZoom = minZoom->value();
        draft.xyzMaxZoom = maxZoom->value();
        if (EditXyzProfile(draft, this))
        {
            connection.xyzProfile = std::move(draft.xyzProfile);
            url->setPlainText(draft.url);
            UpdateValidation();
        }
    });
    zoomLayout->addStretch();
    form->addRow(xyzOptions);
    const auto identityButton = new QPushButton(this);
    identityButton->setObjectName(QStringLiteral("connectionIdentity"));
    const auto labelIdentity = [this, identityButton]
    {
        if (connection.authProfile && connection.authProfile->spec.method == ResourceAuthMethod::ArcGisToken && connection.authProfile->arcGis.mode == DesktopArcGisLogin::UserOAuth)
        {
            identityButton->setText(QStringLiteral("ArcGIS OAuth · 切换通用身份…"));
            return;
        }
        identityButton->setText(!connection.authProfile ? QStringLiteral("匿名 · 设置身份…") : connection.authProfile->spec.method == ResourceAuthMethod::ArcGisToken ? QStringLiteral("ArcGIS 令牌 · 切换通用身份…") : connection.authProfile->spec.method == ResourceAuthMethod::Basic ? QStringLiteral("HTTP Basic · 修改…") : connection.authProfile->spec.method == ResourceAuthMethod::Bearer ? QStringLiteral("Bearer 令牌 · 修改…") : QStringLiteral("API Key · 修改…"));
    };
    labelIdentity();
    const auto identityRow = new QHBoxLayout();
    identityRow->addWidget(identityButton);
    const auto arcLogin = new QPushButton(QStringLiteral("ArcGIS 登录…"), this);
    arcLogin->setObjectName(QStringLiteral("connectionArcGisLogin"));
    arcLogin->setEnabled(false);
    identityRow->addWidget(arcLogin);
    form->addRow(QStringLiteral("服务身份"), identityRow);
    connect(identityButton, &QPushButton::clicked, this, [this, labelIdentity]
    {
        auto draft = connection;
        draft.url = url->toPlainText().trimmed();
        if (protocol)
        {
            draft.protocol = static_cast<ConnectionProtocol>(protocol->currentData().toInt());
        }
        if (draft.authProfile && draft.authProfile->spec.method == ResourceAuthMethod::ArcGisToken)
        {
            draft.authProfile.reset();
        }
        if (EditConnectionAuthentication(draft, authSecret, this))
        {
            if (preparedIdentity) { preparedIdentity->Revoke(); preparedIdentity.reset(); }
            connection.authProfile = std::move(draft.authProfile);
            authChanged = true;
            labelIdentity();
            UpdateValidation();
        }
    });
    connect(arcLogin, &QPushButton::clicked, this, [this, labelIdentity]
    {
        auto draft = connection;
        draft.url = url->toPlainText().trimmed();
        if (protocol) { draft.protocol = static_cast<ConnectionProtocol>(protocol->currentData().toInt()); }
        std::shared_ptr<ConnectionAuthentication> identity;
        if (ChooseArcGisIdentity(draft, identity, authSecret, authRuntime, authSession, this))
        {
            if (preparedIdentity) { preparedIdentity->Revoke(); }
            preparedIdentity = std::move(identity);
            connection.authProfile = std::move(draft.authProfile);
            authChanged = true;
            labelIdentity();
            UpdateValidation();
        }
    });
    layout->addLayout(form);
    explanation = new QLabel(this);
    explanation->setTextFormat(Qt::PlainText);
    explanation->setWordWrap(true);
    layout->addWidget(explanation);
    diagnostic = new QLabel(this);
    diagnostic->setObjectName(QStringLiteral("connectionValidationStatus"));
    diagnostic->setTextFormat(Qt::PlainText);
    diagnostic->setWordWrap(true);
    layout->addWidget(diagnostic);
    layout->addStretch();
    buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(mode == ConnectionDialogMode::Edit ? QStringLiteral("保存更改") : QStringLiteral("创建连接"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    page.footer->addWidget(buttons);
    if (protocol)
    {
        setTabOrder(name, protocol);
        setTabOrder(protocol, url);
    }
    else
    {
        setTabOrder(name, url);
    }
    connect(name, &QLineEdit::textChanged, this, &ConnectionDialog::UpdateValidation);
    connect(url, &QPlainTextEdit::textChanged, this, &ConnectionDialog::UpdateValidation);
    connect(signedTargets, &QPlainTextEdit::textChanged, this, &ConnectionDialog::UpdateValidation);
    connect(buttons, &QDialogButtonBox::accepted, this, &ConnectionDialog::ReadAndAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    UpdateValidation();
    name->setFocus();
}
StoreResult ConnectionDialog::ReadCandidate(ConnectionRecord& candidate) const
{
    candidate = connection;
    candidate.name = name->text().trimmed();
    candidate.url = url->toPlainText().trimmed();
    if (protocol)
    {
        candidate.protocol = static_cast<ConnectionProtocol>(protocol->currentData().toInt());
    }
    candidate.allowHttp = true;
    candidate.signedImageTargetRoots.clear();
    if (candidate.protocol == ConnectionProtocol::ArcGisRest && !ReadSignedImageTargets(signedTargets->toPlainText(), candidate.signedImageTargetRoots))
    {
        return {StoreCode::InvalidInput, QStringLiteral("每行只填一个允许的 HTTP(S) 原点或路径；不允许查询、签名、用户信息或歧义路径。"), false};
    }
    candidate.defaultServiceDpi = candidate.protocol == ConnectionProtocol::Wms ? wmsDefaultDpi->value() : candidate.protocol == ConnectionProtocol::ArcGisRest ? arcDefaultDpi->value() : 0;
    if (candidate.protocol != ConnectionProtocol::Xyz) { candidate.xyzProfile.reset(); }
    if (candidate.authProfile && !authChanged && (candidate.url != connection.url || candidate.protocol != connection.protocol))
    {
        return {StoreCode::InvalidInput, QStringLiteral("服务地址已变更，请重新设置此连接的身份和授权范围，或选择匿名。"), false};
    }
    if (candidate.protocol == ConnectionProtocol::Xyz)
    {
        const bool regional = candidate.xyzProfile && candidate.xyzProfile->grid.kind == XyzGridKind::Regional;
        // 区域连接的层级来自矩阵表；不要让禁用的预设输入阻止保存。
        candidate.xyzMinZoom = regional ? connection.xyzMinZoom : minZoom->value();
        candidate.xyzMaxZoom = regional ? connection.xyzMaxZoom : maxZoom->value();
        if (candidate.xyzMinZoom > candidate.xyzMaxZoom || !candidate.url.contains(QStringLiteral("{z}")) || !candidate.url.contains(QStringLiteral("{x}")) || (!candidate.url.contains(QStringLiteral("{y}")) && !candidate.url.contains(QStringLiteral("{-y}"))))
        {
            return {StoreCode::InvalidInput, QStringLiteral("XYZ 需要 {z}、{x} 和 {y} 或 {-y}；最小级别不能超过最大级别。"), false};
        }
    }
    if (candidate.url.contains(QLatin1Char('\n')) || candidate.url.contains(QLatin1Char('\r')) || candidate.url.contains(QChar(0x2028)) || candidate.url.contains(QChar(0x2029)))
    {
        return {StoreCode::InvalidInput, QStringLiteral("请只输入一个完整服务地址，不要插入换行；长链接会自动折行显示。"), false};
    }
    ConnectionStore validation;
    return validation.AddConnection(candidate);
}
void ConnectionDialog::SetIdentityContext(std::shared_ptr<Runtime> runtime, std::shared_ptr<MapSession> session)
{
    authRuntime = std::move(runtime);
    authSession = std::move(session);
    findChild<QPushButton*>(QStringLiteral("connectionArcGisLogin"))->setEnabled(authRuntime && authSession);
}
ConnectionDialog::~ConnectionDialog()
{
    if (preparedIdentity) { preparedIdentity->Revoke(); }
    authSecret.fill(0);
}
void ConnectionDialog::UpdateValidation()
{
    if (!buttons)
    {
        return;
    }
    ConnectionRecord candidate;
    const auto result = ReadCandidate(candidate);
    serviceFields->setRowVisible(wmsDefaultDpi, candidate.protocol == ConnectionProtocol::Wms);
    serviceFields->setRowVisible(arcDefaultDpi, candidate.protocol == ConnectionProtocol::ArcGisRest);
    serviceFields->setRowVisible(signedTargets, candidate.protocol == ConnectionProtocol::ArcGisRest);
    xyzOptions->setVisible(candidate.protocol == ConnectionProtocol::Xyz);
    const bool preset = !candidate.xyzProfile || candidate.xyzProfile->grid.kind == XyzGridKind::WebMercator;
    minZoom->setEnabled(preset);
    maxZoom->setEnabled(preset);
    diagnostic->setText(result.IsSuccess() ? QString() : result.diagnostic);
    diagnostic->setVisible(!result.IsSuccess() && (!name->text().isEmpty() || !url->toPlainText().isEmpty()));
    buttons->button(QDialogButtonBox::Ok)->setEnabled(result.IsSuccess());
    if (candidate.protocol == ConnectionProtocol::Xyz)
    {
        const XyzGridSpec defaultGrid;
        const auto& grid = candidate.xyzProfile ? candidate.xyzProfile->grid : defaultGrid;
        const auto gridName = preset ? QStringLiteral("全球 Web Mercator（EPSG:3857）") : QStringLiteral("区域网格（%1 个已配置层级）").arg(grid.levels.size());
        explanation->setText(QStringLiteral("%1，逻辑瓦片 %2 × %3，服务像素比 %4。{-y} 按当级矩阵的实际高度反向。保存不会取片，双击连接或拖入地图即可加载。").arg(gridName).arg(grid.tileWidth).arg(grid.tileHeight).arg(candidate.xyzProfile ? candidate.xyzProfile->servicePixelRatio : 1.0));
    }
    else if (candidate.protocol == ConnectionProtocol::Wms)
    {
        explanation->setText(QStringLiteral("支持 WMS/WMTS 服务入口或完整能力地址；普通入口读取两种目录，明确的协议地址只读取该种。"));
    }
    else if (candidate.protocol == ConnectionProtocol::Wmts)
    {
        explanation->setText(QStringLiteral("读取 WMTS 1.0.0 瓦片目录，可使用 KVP 服务入口或能力 XML 地址。"));
    }
    else
    {
        explanation->setText(QStringLiteral("可输入 ArcGIS REST 服务目录、文件夹或直接的 MapServer / ImageServer 地址。展开目录后可加入整图或可动态出图的子层。"));
    }
}
void ConnectionDialog::ReadAndAccept()
{
    ConnectionRecord candidate;
    const auto result = ReadCandidate(candidate);
    if (!result.IsSuccess())
    {
        diagnostic->setText(result.diagnostic);
        (candidate.name.isEmpty() ? static_cast<QWidget*>(name) : static_cast<QWidget*>(url))->setFocus();
        return;
    }
    if (store)
    {
        const auto nameValidation = store->ValidateConnectionName(candidate);
        if (!nameValidation.IsSuccess())
        {
            QMessageBox::warning(this, QStringLiteral("连接名称重复"), nameValidation.diagnostic);
            name->setFocus();
            name->selectAll();
            return;
        }
    }
    connection = std::move(candidate);
    accept();
}
void ConnectionDialog::SetConnectionStore(const ConnectionStore& connectionStore) noexcept
{
    store = &connectionStore;
}
const ConnectionRecord& ConnectionDialog::GetConnection() const noexcept
{
    return connection;
}
}
}
