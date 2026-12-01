#include "ConnectionDialog.h"
#include "GuiFixture.h"
#include "HeadlessTestMain.h"
#include "MainWindow.h"
#include "MapController.h"
#include "ProtectedCredentialStore.h"
#include "ServiceBrowserModel.h"
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeView>
#include <QUrl>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;

// 两种网页协议均固定到当前测试进程的夹具，绝不打开用户默认浏览器。
class FixtureBrowser final : public QObject
{
    Q_OBJECT
  public:
    FixtureBrowser()
    {
        QDesktopServices::setUrlHandler(QStringLiteral("https"), this, "Open");
        QDesktopServices::setUrlHandler(QStringLiteral("http"), this, "Open");
    }
    ~FixtureBrowser()
    {
        QDesktopServices::unsetUrlHandler(QStringLiteral("http"));
        QDesktopServices::unsetUrlHandler(QStringLiteral("https"));
        if (process.state() != QProcess::NotRunning && !process.waitForFinished(1500))
        {
            process.kill();
            process.waitForFinished(1500);
        }
    }
    bool Finished() const
    {
        return calls == 1 && process.state() == QProcess::NotRunning && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    }
    int calls = 0;
  public slots:
    void Open(const QUrl& url)
    {
        calls++;
        if (calls != 1 || url.host() != QStringLiteral("localhost") || url.scheme() != QStringLiteral("https"))
        {
            return;
        }
        process.start(qEnvironmentVariable("MAPWEAVER_TEST_BROWSER_PYTHON"), {qEnvironmentVariable("MAPWEAVER_TEST_BROWSER_SCRIPT")});
        process.write(url.toEncoded() + '\n');
        process.closeWriteChannel();
    }

  private:
    QProcess process;
};

namespace
{
enum class Scenario
{
    Remember,
    Session,
    Forget,
    Refused,
    NoGrant
};

bool OpenLogin(MainWindow& window, const GuiFixture& fixture, const QString& service, const bool remember)
{
    bool applied = false;
    QTimer::singleShot(0, &window, [&]
                       {
                           const auto editor = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
                           if (!editor)
                           {
                               return;
                           }
                           QTimer::singleShot(12500, editor, &QDialog::reject);
                           const auto protocol = editor->findChild<QComboBox*>("connectionProtocol");
                           protocol->setCurrentIndex(protocol->findData(static_cast<int>(ConnectionProtocol::ArcGisRest)));
                           editor->findChild<QLineEdit*>("connectionName")->setText(QStringLiteral("浏览器授权地图"));
                           editor->findChild<QPlainTextEdit*>("connectionUrl")->setPlainText(service);
                           QTimer::singleShot(0, editor, [&]
                                              {
                                                  const auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                                                  if (!dialog || dialog->objectName() != QStringLiteral("arcGisIdentityDialog"))
                                                  {
                                                      return;
                                                  }
                                                  QTimer::singleShot(10000, dialog, &QDialog::reject);
                                                  const auto type = dialog->findChild<QComboBox*>("arcLoginType");
                                                  type->setCurrentIndex(type->findText(QStringLiteral("系统浏览器 OAuth（PKCE）")));
                                                  const auto ok = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
                                                  const auto optIn = dialog->findChild<QCheckBox*>("arcRememberToken");
                                                  if (ok->isEnabled() || optIn->isChecked() || (remember && !optIn->isEnabled()) || dialog->findChild<QLineEdit*>("arcLoginUser")->isVisible() || dialog->findChild<QLineEdit*>("arcLoginSecret")->isVisible() || dialog->findChild<QCheckBox*>("arcRememberIssuerPassword")->isVisible())
                                                  {
                                                      dialog->reject();
                                                      return;
                                                  }
                                                  dialog->findChild<QLineEdit*>("arcResourceRoot")->setText(service);
                                                  dialog->findChild<QLineEdit*>("oauthIssuer")->setText(fixture.Url("/oauth-fixture"));
                                                  dialog->findChild<QLineEdit*>("oauthAuthorize")->setText(fixture.Url("/oauth-fixture/authorize?tenant=Arc%2BGIS"));
                                                  dialog->findChild<QLineEdit*>("arcIssuer")->setText(fixture.Url("/oauth-fixture/token?tenant=Arc%2BGIS"));
                                                  dialog->findChild<QLineEdit*>("oauthClientId")->setText(QStringLiteral("installed-public-client"));
                                                  dialog->findChild<QLineEdit*>("oauthScope")->setText(QStringLiteral("map.read"));
                                                  dialog->findChild<QLineEdit*>("oauthPath")->setText(QStringLiteral("/map/callback"));
                                                  dialog->findChild<QCheckBox*>("oauthEphemeral")->setChecked(true);
                                                  optIn->setChecked(remember);
                                                  if (!ok->isEnabled() || ok->text() != QStringLiteral("用系统浏览器登录"))
                                                  {
                                                      dialog->reject();
                                                      return;
                                                  }
                                                  ok->click();
                                              });
                           editor->findChild<QPushButton*>("connectionArcGisLogin")->click();
                           if (editor->HasAuthChange() && editor->findChild<QPushButton*>("connectionIdentity")->text().contains("OAuth"))
                           {
                               editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                               applied = editor->result() == QDialog::Accepted;
                           }
                           if (editor->isVisible())
                           {
                               editor->reject();
                           }
                       });
    window.findChild<QAction*>("newConnection")->trigger();
    return applied;
}

bool HasGeneration(const MapController& controller, const unsigned number)
{
    const auto frame = controller.GetFrame();
    if (!controller.IsFrameCurrent() || !frame || frame->GetMetadata().completeness != FrameCompleteness::Complete)
    {
        return false;
    }
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!pixels.IsSuccess())
    {
        return false;
    }
    const auto& plane = *pixels.GetValue();
    const auto offset = plane.rowStride * (plane.height / 2) + (plane.width / 2) * 4;
    const auto data = static_cast<const std::uint8_t*>(plane.data);
    return offset + 3 < plane.numBytes && data[offset + 1] == 60 + number * 25 && data[offset + 3] == 255;
}
} // namespace

class DesktopOAuthTests final : public QObject
{
    Q_OBJECT
  private:
    void CheckLogin(const Scenario scenario)
    {
        const bool remember = scenario != Scenario::Session;
        if (remember && !ProtectedCredentialStore::IsSupported())
        {
            QSKIP("Current-user protected persistence is not supported on this platform");
        }
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto filename = directory.filePath(QStringLiteral("connections.json"));
        const QDir vault(filename + QStringLiteral(".credentials"));
        const auto protectedCount = [&]
        {
            return vault.entryList({QStringLiteral("*.bin")}, QDir::Files).size();
        };
        FixtureBrowser external;
        QUuid id;
        for (int pass = 0; pass < 2; pass++)
        {
            GuiFixture fixture;
            QVERIFY(fixture.session);
            MainWindow window(fixture.runtime, fixture.session, filename);
            const auto cleanup = qScopeGuard([&]
                                             {
                                                 window.close();
                                                 if (!fixture.Close() || !QTest::qWaitFor([&]
                                                                                          {
                                                                                              return !window.isVisible();
                                                                                          },
                                                                                          1500))
                                                 {
                                                     QTest::qFail("Window or runtime did not close cleanly", __FILE__, __LINE__);
                                                 }
                                             });
            window.resize(880, 620);
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            const auto controller = window.findChild<MapController*>();
            const auto browser = window.findChild<ServiceBrowserModel*>();
            const QString service = fixture.Url("/arcgis/rest/services/City/MapServer");
            const QString refreshPost = QStringLiteral("/oauth-observed/refresh-post");
            if (!pass)
            {
                QVERIFY(OpenLogin(window, fixture, service, remember));
                QTRY_VERIFY_WITH_TIMEOUT(external.Finished(), 2500);
                id = browser->DescribeItem(browser->index(0, 0, browser->index(2, 0))).connectionId;
                QVERIFY(!id.isNull());
                QCOMPARE(protectedCount(), remember ? 1 : 0);
                QFile config(filename);
                QVERIFY(config.open(QIODevice::ReadOnly));
                const auto json = config.readAll();
                QVERIFY(json.contains("arcgis-oauth") && json.contains("installed-public-client"));
                QVERIFY(!json.contains("MWOA1") && !json.contains("access_token") && !json.contains("refresh_token") && !json.contains("code_verifier"));
            }
            else if (scenario == Scenario::Forget)
            {
                QVERIFY(!browser->FindConnection(id));
                QCOMPARE(protectedCount(), 0);
                QCOMPARE(fixture.RequestCount(refreshPost), 1u);
                break;
            }
            else
            {
                QVERIFY(browser->FindConnection(id));
                const auto read = controller->DiscoverConnection(id);
                if (scenario != Scenario::Remember)
                {
                    QCOMPARE(read.GetCode(), scenario == Scenario::Session ? StatusCode::OriginAuthenticationFailed : StatusCode::CredentialExpired);
                    QVERIFY(!browser->GetArcSource(id, service));
                    QCOMPARE(fixture.RequestCount(refreshPost), scenario == Scenario::NoGrant ? 0u : 1u);
                    break;
                }
                QVERIFY(read.IsSuccess());
            }
            QTRY_VERIFY_WITH_TIMEOUT(browser->GetArcSource(id, service), 9000);
            const auto catalog = browser->GetArcSource(id, service);
            const auto identity = catalog->GetConnectionSpec().authentication;
            QVERIFY(identity && identity->GetArcGisTokenInfo());
            QVERIFY(identity->GetArcGisTokenInfo()->kind == ArcGisTokenKind::UserOAuth);
            QCOMPARE(identity->HasOAuthRefreshGrant(), scenario != Scenario::NoGrant);
            ArcGisLayerSelection layer;
            layer.source = catalog;
            layer.mode = ArcGisRenderMode::DynamicExport;
            layer.layerIds = {19};
            QVERIFY(controller->AddLayer(layer).IsSuccess());
            QTRY_VERIFY_WITH_TIMEOUT(HasGeneration(*controller, pass ? 2 : 0), 9000);
            if (pass)
            {
                QCOMPARE(fixture.RequestCount(refreshPost), 2u);
                QCOMPARE(fixture.RequestCount("/oauth-observed/validated-proof"), 1u);
                QCOMPARE(fixture.RequestCount("/oauth-observed/reused-or-wrong-refresh"), 0u);
                break;
            }
            const auto original = controller->GetScene()->layers.front().source;
            QTRY_VERIFY_WITH_TIMEOUT(identity->IsExpired(), 8500);
            if (scenario == Scenario::NoGrant)
            {
                QCOMPARE(controller->Refresh().GetCode(), StatusCode::CredentialExpired);
                QCOMPARE(fixture.RequestCount(refreshPost), 0u);
                continue;
            }
            QVERIFY(controller->Refresh().IsSuccess());
            QVERIFY(controller->Refresh().IsSuccess());
            QTRY_COMPARE_WITH_TIMEOUT(fixture.RequestCount(refreshPost), 1u, 4000);
            if (scenario == Scenario::Forget)
            {
                const auto tree = window.findChild<QTreeView*>("serviceBrowser");
                tree->setCurrentIndex(browser->index(0, 0, browser->index(2, 0)));
                QTimer::singleShot(0, &window, []
                                   {
                                       if (const auto box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                                       {
                                           box->button(QMessageBox::Yes)->click();
                                       }
                                   });
                window.findChild<QAction*>("removeConnection")->trigger();
                QVERIFY(identity->IsRevoked());
                QVERIFY(!browser->FindConnection(id));
                QTRY_COMPARE_WITH_TIMEOUT(fixture.RequestCount("/oauth-observed/late-reply"), 1u, 5000);
                QVERIFY(!controller->GetScene() || controller->GetScene()->layers.empty());
                QCOMPARE(protectedCount(), 0);
                QCOMPARE(fixture.RequestCount("/oauth-observed/resource-1"), 0u);
            }
            else if (scenario == Scenario::Refused)
            {
                QTRY_VERIFY_WITH_TIMEOUT(controller->Refresh().GetCode() == StatusCode::OriginAuthenticationFailed, 4000);
                QCOMPARE(fixture.RequestCount(refreshPost), 1u);
                QVERIFY(identity->IsExpired() && !identity->HasOAuthRefreshGrant());
                QCOMPARE(fixture.RequestCount("/oauth-observed/resource-1"), 0u);
            }
            else
            {
                QTRY_VERIFY_WITH_TIMEOUT(HasGeneration(*controller, 1), 6500);
                QCOMPARE(controller->GetFrame()->GetMetadata().layers.front().source, original);
                QVERIFY(!identity->IsExpired() && identity->HasOAuthRefreshGrant());
                QCOMPARE(fixture.RequestCount(refreshPost), 1u);
                if (remember)
                {
                    QTRY_VERIFY_WITH_TIMEOUT(identity->IsExpired(), 5500);
                }
            }
        }
        QCOMPARE(external.calls, 1);
    }
  private slots:
    // 原生安装版验证使用独立测试进程办理一次受控授权；只有调用方专门生成的空目录可写。
    void PrepareNativeLoginFixture()
    {
        const auto location = QFileInfo(qEnvironmentVariable("MAPWEAVER_HTTP_FIXTURE")).absoluteDir();
        const auto filename = location.filePath("connections.json");
        QFile intent(location.filePath("native-seed.intent"));
        QVERIFY(intent.open(QIODevice::ReadOnly) && intent.readAll() == QByteArray("prepare synthetic OAuth connection"));
        QVERIFY(!QFileInfo::exists(filename) && !QFileInfo::exists(filename + ".credentials"));
        QVERIFY(ProtectedCredentialStore::IsSupported());
        FixtureBrowser external;
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MainWindow window(fixture.runtime, fixture.session, filename);
        const auto cleanup = qScopeGuard([&]
                                         {
                                             window.close();
                                             if (!fixture.Close() || !QTest::qWaitFor([&]
                                                                                      {
                                                                                          return !window.isVisible();
                                                                                      },
                                                                                      1500))
                                             {
                                                 QTest::qFail("Seed window did not shut down", __FILE__, __LINE__);
                                             }
                                         });
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(OpenLogin(window, fixture, fixture.Url("/arcgis/rest/services/City/MapServer"), true));
        QTRY_VERIFY_WITH_TIMEOUT(external.Finished(), 2500);
        QCOMPARE(fixture.RequestCount("/oauth-observed/validated-proof"), 1u);
        QCOMPARE(QDir(filename + ".credentials").entryList({"*.bin"}, QDir::Files).size(), 1);
    }
    void BrowserLoginAndProtectedReopen()
    {
        CheckLogin(Scenario::Remember);
    }
    void SessionLoginDoesNotSurviveReopen()
    {
        CheckLogin(Scenario::Session);
    }
    void ForgetWhileIssuerReplies()
    {
        CheckLogin(Scenario::Forget);
    }
    void RejectedRefreshIsNotReplayedOnReopen()
    {
        CheckLogin(Scenario::Refused);
    }
    void NoRefreshAuthorityRequiresNewLogin()
    {
        CheckLogin(Scenario::NoGrant);
    }
    void OldVaultRevisionCannotReplaceOrResurrect()
    {
        if (!ProtectedCredentialStore::IsSupported())
        {
            QSKIP("No protected store");
        }
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const ProtectedCredentialStore vault(directory.filePath("connections.json"));
        const auto id = QUuid::createUuid();
        const QByteArray binding("fixture-binding");
        QByteArray first, second;
        QVERIFY(vault.Remember(id, binding, "first", nullptr, &first).IsSuccess());
        QVERIFY(vault.Remember(id, binding, "second", &first, &second).IsSuccess());
        QVERIFY(!first.isEmpty() && !second.isEmpty() && first != second);
        QCOMPARE(vault.Remember(id, binding, "late", &first).GetCode(), StatusCode::CredentialRevoked);
        const auto restored = vault.Recall(id, binding);
        QVERIFY(restored.IsSuccess());
        QCOMPARE(*restored.GetValue(), QByteArray("second"));
        QVERIFY(vault.Forget(id).IsSuccess());
        QCOMPARE(vault.Remember(id, binding, "late", &second).GetCode(), StatusCode::CredentialRevoked);
        QVERIFY(!vault.Recall(id, binding).IsSuccess());
    }
};

MAPWEAVER_HEADLESS_TEST_MAIN(DesktopOAuthTests)
#include "DesktopOAuthTests.moc"
