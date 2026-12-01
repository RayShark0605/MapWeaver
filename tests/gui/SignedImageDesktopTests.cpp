#include "ConnectionDialog.h"
#include "GuiFixture.h"
#include "HeadlessTestMain.h"
#include "MapController.h"
#include "ServiceBrowserModel.h"
#include <QDialogButtonBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <algorithm>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;

namespace
{
const QString rootRoute = QStringLiteral("/signed-image-fixture/native-start");
const QString exportRoute = QStringLiteral("/signed-image-fixture/native/rest/services/Atlas/MapServer/export");
const QString imageRoute = QStringLiteral("/signed-image-fixture/native/allowed/map.png");
bool HasDisplayColor(const std::shared_ptr<const FrameSnapshot>& frame, const std::array<unsigned char, 4>& expected)
{
    if (!frame || frame->GetMetadata().completeness != FrameCompleteness::Complete || frame->GetMetadata().layers.size() != 1 || !frame->GetMetadata().layers.front().acquired)
    {
        return false;
    }
    const auto color = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!color.IsSuccess() || color.GetValue()->width != 64 || color.GetValue()->height != 48)
    {
        return false;
    }
    const auto& plane = *color.GetValue();
    for (const auto row : {11u, 24u, 36u})
    {
        for (const auto column : {16u, 32u, 47u})
        {
            const auto* pixel = static_cast<const unsigned char*>(plane.data) + row * plane.rowStride + 4 * column;
            if (!std::equal(expected.begin(), expected.end(), pixel))
            {
                return false;
            }
        }
    }
    return true;
}
}
class SignedImageDesktopTests final : public QObject
{
    Q_OBJECT
private slots:
    void SignedImageDirectoryAnchorAndStoredTargets()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto filename = directory.filePath(QStringLiteral("connections.json"));
        const auto id = QUuid::createUuid();
        for (int pass = 0; pass < 2; pass++)
        {
            GuiFixture fixture;
            QVERIFY(fixture.session);
            const auto savedOrigin = fixture.Url(QString());
            const auto cdn = fixture.metadata.value(QStringLiteral("urls")).toObject().value(QStringLiteral("signed-cdn")).toString();
            const auto scope = cdn + QStringLiteral("/signed-image-fixture/native/allowed");
            const auto root = fixture.Url(rootRoute);
            ConnectionStore store;
            QVERIFY(store.Load(filename).IsSuccess());
            if (!pass)
            {
                ConnectionRecord initial;
                initial.id = id;
                initial.protocol = ConnectionProtocol::ArcGisRest;
                initial.name = QStringLiteral("签名图像测试");
                initial.url = root;
                QVERIFY(store.AddConnection(initial).IsSuccess());
                QVERIFY(store.Save().IsSuccess());
            }
            QCOMPARE(store.GetConnections().size(), 1);
            const auto record = store.GetConnections().front();
            if (pass)
            {
                QCOMPARE(record.signedImageTargetRoots, std::vector<std::string>{scope.toStdString()});
            }
            else
            {
                QVERIFY(record.signedImageTargetRoots.empty());
            }
            ServiceBrowserModel browser;
            MapController controller(fixture.runtime, fixture.session, &browser);
            controller.UpdateConnections(store.GetConnections());
            QVERIFY(controller.SetViewport({64, 48}, 1).IsSuccess());
            QVERIFY(controller.DiscoverConnection(id).IsSuccess());
            QTRY_VERIFY_WITH_TIMEOUT(browser.GetArcSource(id, root), 4500);
            const auto catalog = browser.GetArcSource(id, root);
            QCOMPARE(catalog->GetEntries().size(), std::size_t(1));
            const auto child = QString::fromStdString(catalog->GetEntries().front().url);
            QVERIFY(child.startsWith(cdn + QStringLiteral("/signed-image-fixture/native/rest/services/Atlas/MapServer")));
            QVERIFY(controller.DiscoverArcResource(id, child).IsSuccess());
            QTRY_VERIFY_WITH_TIMEOUT(browser.GetArcSource(id, child), 4500);
            const auto service = browser.GetArcSource(id, child);
            QCOMPARE(QString::fromStdString(service->GetConnectionSpec().signedImageConnectionOrigin), savedOrigin);
            QCOMPARE(service->GetConnectionSpec().signedImageTargetRoots, record.signedImageTargetRoots);
            ArcGisLayerSelection selected;
            selected.source = service;
            selected.mode = ArcGisRenderMode::DynamicExport;
            selected.format = "png32";
            QVERIFY(controller.AddLayer(selected).IsSuccess());
            if (!pass)
            {
                QTRY_VERIFY_WITH_TIMEOUT(controller.GetWorkState() == MapWorkState::Failed, 4500);
                QCOMPARE(controller.GetWorkStatus().GetCode(), StatusCode::CredentialTargetRejected);
                QCOMPARE(fixture.RequestCount(exportRoute), 1u);
                QCOMPARE(fixture.RequestCount(imageRoute), 0u);
                ConnectionDialog editor(record, ConnectionDialogMode::Edit);
                editor.show();
                QVERIFY(QTest::qWaitForWindowExposed(&editor));
                const auto targets = editor.findChild<QPlainTextEdit*>("arcSignedImageTargets");
                const auto buttons = editor.findChild<QDialogButtonBox*>();
                QVERIFY(targets && targets->isVisible() && targets->toPlainText().isEmpty() && buttons);
                targets->setPlainText(scope + QStringLiteral("?sig=disposable"));
                QVERIFY(!buttons->button(QDialogButtonBox::Ok)->isEnabled());
                targets->setPlainText(scope);
                QVERIFY(buttons->button(QDialogButtonBox::Ok)->isEnabled());
                QTest::mouseClick(buttons->button(QDialogButtonBox::Ok), Qt::LeftButton);
                QCOMPARE(editor.result(), int(QDialog::Accepted));
                QVERIFY(store.UpdateConnection(editor.GetConnection()).IsSuccess());
                QVERIFY(store.Save().IsSuccess());
                controller.UpdateConnections(store.GetConnections());
                QVERIFY(!browser.GetArcSource(id, child));
                QFile config(filename);
                QVERIFY(config.open(QIODevice::ReadOnly));
                const auto bytes = config.readAll();
                QVERIFY(bytes.contains("signedImageTargets") && bytes.contains(scope.toUtf8()) && !bytes.contains("disposable") && !bytes.contains("?sig=") && !bytes.contains("generation="));
            }
            else
            {
                QTRY_VERIFY_WITH_TIMEOUT(controller.GetWorkState() == MapWorkState::Ready, 4500);
                const auto retained = controller.GetFrame();
                QVERIFY(HasDisplayColor(retained, {{63, 157, 93, 255}}));
                QCOMPARE(fixture.RequestCount(imageRoute), 1u);
                QVERIFY(controller.Refresh().IsSuccess());
                QTRY_VERIFY_WITH_TIMEOUT(controller.GetWorkState() == MapWorkState::Ready && controller.GetFrame()->GetMetadata().generation > retained->GetMetadata().generation, 4500);
                QVERIFY(HasDisplayColor(controller.GetFrame(), {{34, 113, 167, 255}}));
                QVERIFY(HasDisplayColor(retained, {{63, 157, 93, 255}}));
                QCOMPARE(fixture.RequestCount(imageRoute), 2u);
                QCOMPARE(fixture.RequestCount(exportRoute), 3u);
                for (const auto& entry : fixture.Requests())
                {
                    QVERIFY(entry.value(QStringLiteral("query")).toArray().isEmpty());
                }
            }
            controller.PrepareClose();
            QVERIFY(fixture.Close());
        }
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(SignedImageDesktopTests)
#include "SignedImageDesktopTests.moc"
