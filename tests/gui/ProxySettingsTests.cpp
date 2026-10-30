#include "ModelIndexes.h"
#include "HeadlessTestMain.h"
#include "GuiFixture.h"
#include "MainWindow.h"
#include "MapController.h"
#include "ProxySettingsDialog.h"
#include "ProxySettingsStore.h"
#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;

namespace
{
QByteArray ReadBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
bool WriteBytes(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
ProxyOptions CustomOptions()
{
    ProxyOptions options;
    options.mode = ProxyMode::Custom;
    options.type = ProxyType::Socks5;
    options.host = "proxy.example.invalid";
    options.port = 1080;
    options.username = "fixture-user";
    options.password = "fixture-session-password";
    options.bypassHosts = {"localhost", "*.example.invalid"};
    return options;
}
QPushButton* OkButton(ProxySettingsDialog& dialog)
{
    return dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
}
void SelectMode(ProxySettingsDialog& dialog, const ProxyMode mode)
{
    const auto modes = dialog.findChild<QComboBox*>(QStringLiteral("proxyMode"));
    modes->setCurrentIndex(modes->findData(static_cast<int>(mode)));
}
bool WaitFrame(MapController& controller)
{
    return QTest::qWaitFor([&]
    {
        const auto frame = controller.GetFrame();
        return frame && frame->GetMetadata().generation == controller.GetGeneration() && controller.GetWorkState() != MapWorkState::Loading;
    }, 10000);
}
} // namespace

class ProxySettingsTests final : public QObject
{
    Q_OBJECT
private slots:
    void DefaultSystemAndExplicitConfigAreIsolated()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto connectionPath = directory.filePath(QStringLiteral("first/connections.json"));
        const auto otherConnectionPath = directory.filePath(QStringLiteral("second/connections.json"));
        ProxySettingsStore store;
        QVERIFY(store.Load(connectionPath).IsSuccess());
        QCOMPARE(store.GetOptions().mode, ProxyMode::System);
        QVERIFY(!QFile::exists(directory.filePath(QStringLiteral("first"))));
        const auto options = CustomOptions();
        QVERIFY(store.Save(options).persisted);
        const auto proxyPath = ProxySettingsStore::GetPathForConnectionConfig(connectionPath);
        QCOMPARE(QFileInfo(proxyPath).absolutePath(), QFileInfo(connectionPath).absolutePath());
        QVERIFY(QFile::exists(proxyPath));
        QVERIFY(!QFile::exists(connectionPath));
        ProxySettingsStore other;
        QVERIFY(other.Load(otherConnectionPath).IsSuccess());
        QCOMPARE(other.GetOptions().mode, ProxyMode::System);
        QVERIFY(!QFile::exists(ProxySettingsStore::GetPathForConnectionConfig(otherConnectionPath)));
        ProxySettingsStore reopened;
        QVERIFY(reopened.Load(connectionPath).persisted);
        QCOMPARE(reopened.GetOptions().mode, ProxyMode::Custom);
        QCOMPARE(reopened.GetOptions().type, ProxyType::Socks5);
        QCOMPARE(reopened.GetOptions().host, std::string("proxy.example.invalid"));
        QCOMPARE(reopened.GetOptions().port, std::uint16_t(1080));
        QCOMPARE(reopened.GetOptions().username, std::string("fixture-user"));
        QVERIFY(reopened.GetOptions().password.empty());
    }
    void ThreeModesEnableOnlyCustomFieldsAndKeepInput()
    {
        auto initial = CustomOptions();
        initial.mode = ProxyMode::System;
        ProxySettingsDialog dialog(initial);
        const auto buttons = dialog.findChild<QDialogButtonBox*>(QStringLiteral("proxyButtons"));
        QVERIFY(buttons);
        QCOMPARE(buttons->button(QDialogButtonBox::Ok)->text(), QStringLiteral("确定"));
        QCOMPARE(buttons->button(QDialogButtonBox::Cancel)->text(), QStringLiteral("取消"));
        const auto host = dialog.findChild<QLineEdit*>(QStringLiteral("proxyHost"));
        const auto port = dialog.findChild<QLineEdit*>(QStringLiteral("proxyPort"));
        const auto type = dialog.findChild<QComboBox*>(QStringLiteral("proxyType"));
        const auto username = dialog.findChild<QLineEdit*>(QStringLiteral("proxyUsername"));
        const auto password = dialog.findChild<QLineEdit*>(QStringLiteral("proxyPassword"));
        const auto bypass = dialog.findChild<QPlainTextEdit*>(QStringLiteral("proxyBypassHosts"));
        QVERIFY(host && port && type && username && password && bypass);
        for (const auto mode : {ProxyMode::System, ProxyMode::Direct, ProxyMode::Custom})
        {
            SelectMode(dialog, mode);
            const bool enabled = mode == ProxyMode::Custom;
            QCOMPARE(host->isEnabled(), enabled);
            QCOMPARE(port->isEnabled(), enabled);
            QCOMPARE(type->isEnabled(), enabled);
            QCOMPARE(username->isEnabled(), enabled);
            QCOMPARE(password->isEnabled(), enabled);
            QCOMPARE(bypass->isEnabled(), enabled);
            QVERIFY(OkButton(dialog)->isEnabled());
        }
        QCOMPARE(host->text(), QStringLiteral("proxy.example.invalid"));
        QCOMPARE(port->text(), QStringLiteral("1080"));
        QCOMPARE(username->text(), QStringLiteral("fixture-user"));
        QCOMPARE(password->text(), QStringLiteral("fixture-session-password"));
        QCOMPARE(password->echoMode(), QLineEdit::Password);
        host->clear();
        port->clear();
        QVERIFY(!OkButton(dialog)->isEnabled());
        SelectMode(dialog, ProxyMode::System);
        QVERIFY(OkButton(dialog)->isEnabled());
        SelectMode(dialog, ProxyMode::Direct);
        QVERIFY(OkButton(dialog)->isEnabled());
    }
    void CustomProxyAddressPortAndAuthenticationAreValidated()
    {
        ProxySettingsDialog dialog(CustomOptions());
        const auto host = dialog.findChild<QLineEdit*>(QStringLiteral("proxyHost"));
        const auto port = dialog.findChild<QLineEdit*>(QStringLiteral("proxyPort"));
        const auto username = dialog.findChild<QLineEdit*>(QStringLiteral("proxyUsername"));
        const auto password = dialog.findChild<QLineEdit*>(QStringLiteral("proxyPassword"));
        for (const auto& invalid : {QString(), QStringLiteral("0"), QStringLiteral("65536"), QStringLiteral("12x"), QStringLiteral("-1")})
        {
            port->setText(invalid);
            QVERIFY(!OkButton(dialog)->isEnabled());
        }
        port->setText(QStringLiteral("8080"));
        for (const auto& invalid : {QString(), QStringLiteral("bad host"), QStringLiteral("http://proxy.example.invalid/path"), QStringLiteral("ftp://proxy.example.invalid:21")})
        {
            host->setText(invalid);
            QVERIFY(!OkButton(dialog)->isEnabled());
        }
        host->setText(QStringLiteral("proxy.example.invalid"));
        username->clear();
        password->clear();
        QVERIFY(OkButton(dialog)->isEnabled());
        password->setText(QStringLiteral("orphan-secret"));
        QVERIFY(!OkButton(dialog)->isEnabled());
        username->setText(QStringLiteral("fixture-user"));
        QVERIFY(OkButton(dialog)->isEnabled());
        OkButton(dialog)->click();
        QCOMPARE(dialog.result(), int(QDialog::Accepted));
        QCOMPARE(dialog.GetProxyOptions().port, std::uint16_t(8080));
        QVERIFY(dialog.GetProxyOptions().password == "orphan-secret");
    }
    void PastedProxyUrlNormalizesTypeEndpointAndSessionAuthentication()
    {
        ProxyOptions initial;
        initial.mode = ProxyMode::Custom;
        ProxySettingsDialog dialog(initial);
        const auto host = dialog.findChild<QLineEdit*>(QStringLiteral("proxyHost"));
        host->setText(QStringLiteral("socks5://fixture-user:fixture-secret@proxy.example.invalid:1080"));
        QVERIFY(OkButton(dialog)->isEnabled());
        OkButton(dialog)->click();
        QCOMPARE(dialog.GetProxyOptions().type, ProxyType::Socks5);
        QCOMPARE(dialog.GetProxyOptions().host, std::string("proxy.example.invalid"));
        QCOMPARE(dialog.GetProxyOptions().port, std::uint16_t(1080));
        QCOMPARE(dialog.GetProxyOptions().username, std::string("fixture-user"));
        QVERIFY(dialog.GetProxyOptions().password == "fixture-secret");
        QCOMPARE(host->text(), QStringLiteral("proxy.example.invalid"));
        QVERIFY(!host->text().contains(QStringLiteral("fixture-secret")));
        ProxySettingsDialog ipv6(initial);
        ipv6.findChild<QLineEdit*>(QStringLiteral("proxyHost"))->setText(QStringLiteral("http://[::1]:3128/"));
        QVERIFY(OkButton(ipv6)->isEnabled());
        OkButton(ipv6)->click();
        QCOMPARE(ipv6.GetProxyOptions().type, ProxyType::Http);
        QCOMPARE(ipv6.GetProxyOptions().host, std::string("::1"));
        QCOMPARE(ipv6.GetProxyOptions().port, std::uint16_t(3128));
        ProxySettingsDialog international(initial);
        international.findChild<QLineEdit*>(QStringLiteral("proxyHost"))->setText(QStringLiteral("http://bücher.de:3128"));
        QVERIFY(OkButton(international)->isEnabled());
        OkButton(international)->click();
        QCOMPARE(international.GetProxyOptions().host, std::string("xn--bcher-kva.de"));
    }
    void PasswordNeverReachesDiskAndInactiveCustomFieldsSurvive()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto connectionPath = directory.filePath(QStringLiteral("connections.json"));
        ProxySettingsStore store;
        QVERIFY(store.Load(connectionPath).IsSuccess());
        auto options = CustomOptions();
        options.mode = ProxyMode::Direct;
        QVERIFY(store.Save(options).persisted);
        const auto bytes = ReadBytes(ProxySettingsStore::GetPathForConnectionConfig(connectionPath));
        QVERIFY(!bytes.contains("fixture-session-password"));
        QVERIFY(!QJsonDocument::fromJson(bytes).object().contains(QStringLiteral("password")));
        ProxySettingsStore reopened;
        QVERIFY(reopened.Load(connectionPath).persisted);
        const auto restored = reopened.GetOptions();
        QCOMPARE(restored.mode, ProxyMode::Direct);
        QCOMPARE(restored.host, std::string("proxy.example.invalid"));
        QCOMPARE(restored.username, std::string("fixture-user"));
        QCOMPARE(restored.bypassHosts.size(), std::size_t(2));
        QCOMPARE(restored.bypassHosts[1], std::string("*.example.invalid"));
        QVERIFY(restored.password.empty());
        ProxySettingsDialog dialog(restored);
        SelectMode(dialog, ProxyMode::Custom);
        QVERIFY(OkButton(dialog)->isEnabled());
    }
    void BadOrUnknownConfigUsesSystemAndNeverOverwritesOriginal()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto connectionPath = directory.filePath(QStringLiteral("connections.json"));
        const auto proxyPath = ProxySettingsStore::GetPathForConnectionConfig(connectionPath);
        for (const auto& bytes : {QByteArray("{broken"), QByteArray("{\"schemaVersion\":99}"), QByteArray("{\"schemaVersion\":1,\"mode\":\"unexpected\"}"), QByteArray("{\"schemaVersion\":1,\"mode\":\"custom\",\"type\":\"http\",\"host\":\"http:proxy\",\"port\":3128,\"username\":\"\",\"bypassHosts\":[]}")})
        {
            QVERIFY(WriteBytes(proxyPath, bytes));
            ProxySettingsStore store;
            const auto result = store.Load(connectionPath);
            QVERIFY(!result.IsSuccess());
            QVERIFY(!result.diagnostic.isEmpty());
            QVERIFY(!result.diagnostic.contains(proxyPath));
            QCOMPARE(store.GetOptions().mode, ProxyMode::System);
            QVERIFY(!store.Save(CustomOptions()).persisted);
            QCOMPARE(ReadBytes(proxyPath), bytes);
        }
    }
    void ExternalProxySettingsEditsAreNotOverwritten()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto connectionPath = directory.filePath(QStringLiteral("connections.json"));
        const auto proxyPath = ProxySettingsStore::GetPathForConnectionConfig(connectionPath);
        ProxySettingsStore first;
        ProxySettingsStore second;
        QVERIFY(first.Load(connectionPath).IsSuccess());
        QVERIFY(second.Load(connectionPath).IsSuccess());
        QVERIFY(first.Save(CustomOptions()).persisted);
        const auto original = ReadBytes(proxyPath);
        ProxyOptions direct;
        QVERIFY(!second.Save(direct).persisted);
        QCOMPARE(ReadBytes(proxyPath), original);
    }
    void WindowConstructorAndCancelPreserveRuntimeAndFiles()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto connectionPath = directory.filePath(QStringLiteral("connections.json"));
        ProxySettingsStore saved;
        QVERIFY(saved.Load(connectionPath).IsSuccess());
        QVERIFY(saved.Save(CustomOptions()).persisted);
        const auto original = ReadBytes(ProxySettingsStore::GetPathForConnectionConfig(connectionPath));
        MainWindow window(fixture.runtime, fixture.session, connectionPath);
        QCOMPARE(fixture.runtime->GetProxyOptions().mode, ProxyMode::Direct);
        const auto action = window.findChild<QAction*>(QStringLiteral("proxySettings"));
        QVERIFY(action);
        const auto settings = window.findChild<QMenu*>(QStringLiteral("settingsMenu"));
        QVERIFY(settings && settings->actions().contains(action));
        bool canceled = false;
        QTimer::singleShot(0, &window, [&]
        {
            const auto dialog = qobject_cast<ProxySettingsDialog*>(QApplication::activeModalWidget());
            if (!dialog)
            {
                return;
            }
            SelectMode(*dialog, ProxyMode::System);
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
            canceled = dialog->result() == QDialog::Rejected;
        });
        action->trigger();
        QVERIFY(canceled);
        QCOMPARE(fixture.runtime->GetProxyOptions().mode, ProxyMode::Direct);
        QCOMPARE(ReadBytes(ProxySettingsStore::GetPathForConnectionConfig(connectionPath)), original);
        window.close();
        QVERIFY(fixture.Close());
    }
    void WindowAppliesNewProxyWithoutClearingMap()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto source = fixture.Discover(QStringLiteral("/gui/single/capabilities"));
        QVERIFY(source);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto connectionPath = directory.filePath(QStringLiteral("connections.json"));
        MainWindow window(fixture.runtime, fixture.session, connectionPath);
        window.show();
        const auto controller = window.findChild<MapController*>(QStringLiteral("mapController"));
        QVERIFY(controller);
        QVERIFY(controller->AddLayer(GuiFixture::Select(source)).IsSuccess());
        QVERIFY(WaitFrame(*controller));
        const auto frame = controller->GetFrame();
        const auto scene = controller->GetScene();
        const auto generation = controller->GetGeneration();
        const auto requests = fixture.RequestCount(QStringLiteral("/gui/single/map"));
        bool accepted = false;
        QTimer::singleShot(0, &window, [&]
        {
            const auto dialog = qobject_cast<ProxySettingsDialog*>(QApplication::activeModalWidget());
            if (!dialog)
            {
                return;
            }
            SelectMode(*dialog, ProxyMode::Custom);
            dialog->findChild<QLineEdit*>(QStringLiteral("proxyHost"))->setText(QStringLiteral("http://proxy.example.invalid:3128"));
            dialog->findChild<QLineEdit*>(QStringLiteral("proxyUsername"))->setText(QStringLiteral("fixture-user"));
            dialog->findChild<QLineEdit*>(QStringLiteral("proxyPassword"))->setText(QStringLiteral("fixture-session-password"));
            OkButton(*dialog)->click();
            accepted = dialog->result() == QDialog::Accepted;
        });
        window.findChild<QAction*>(QStringLiteral("proxySettings"))->trigger();
        QVERIFY(accepted);
        const auto applied = fixture.runtime->GetProxyOptions();
        QCOMPARE(applied.mode, ProxyMode::Custom);
        QCOMPARE(applied.host, std::string("proxy.example.invalid"));
        QCOMPARE(applied.port, std::uint16_t(3128));
        QVERIFY(applied.password == "fixture-session-password");
        QCOMPARE(controller->GetFrame(), frame);
        QCOMPARE(controller->GetScene(), scene);
        QCOMPARE(controller->GetGeneration(), generation);
        QCOMPARE(controller->GetScene()->layers.size(), std::size_t(1));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/single/map")), requests);
        QVERIFY(!ReadBytes(ProxySettingsStore::GetPathForConnectionConfig(connectionPath)).contains("fixture-session-password"));
        window.close();
        QVERIFY(fixture.Close());
    }
    void WindowReportsAppliedButNotSavedAndKeepsBadFile()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto connectionPath = directory.filePath(QStringLiteral("connections.json"));
        const auto proxyPath = ProxySettingsStore::GetPathForConnectionConfig(connectionPath);
        const QByteArray broken("{broken");
        QVERIFY(WriteBytes(proxyPath, broken));
        MainWindow window(fixture.runtime, fixture.session, connectionPath);
        const auto status = window.findChild<QLabel*>(QStringLiteral("mapStatus"));
        QVERIFY(status && status->text().contains(QStringLiteral("代理")));
        bool accepted = false;
        QTimer::singleShot(0, &window, [&]
        {
            const auto dialog = qobject_cast<ProxySettingsDialog*>(QApplication::activeModalWidget());
            if (!dialog)
            {
                return;
            }
            SelectMode(*dialog, ProxyMode::System);
            OkButton(*dialog)->click();
            accepted = dialog->result() == QDialog::Accepted;
        });
        window.findChild<QAction*>(QStringLiteral("proxySettings"))->trigger();
        QVERIFY(accepted);
        QCOMPARE(fixture.runtime->GetProxyOptions().mode, ProxyMode::System);
        QVERIFY(status->text().contains(QStringLiteral("已应用")));
        QVERIFY(status->text().contains(QStringLiteral("未保存")));
        QCOMPARE(ReadBytes(proxyPath), broken);
        window.close();
        QVERIFY(fixture.Close());
    }
};

MAPWEAVER_HEADLESS_TEST_MAIN(ProxySettingsTests)
#include "ProxySettingsTests.moc"
