#include "ConnectionDialog.h"
#include "GuiFixture.h"
#include "HeadlessTestMain.h"
#include "MainWindow.h"
#include "MapController.h"
#include "ModelIndexes.h"
#include "ServiceBrowserModel.h"
#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeView>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;
namespace
{
bool HasGreen(const MapController& controller, const int green)
{
    const auto frame = controller.GetFrame();
    if (!controller.IsFrameCurrent() || !frame || frame->GetMetadata().completeness != FrameCompleteness::Complete)
    {
        return false;
    }
    const auto result = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!result.IsSuccess())
    {
        return false;
    }
    const auto& plane = *result.GetValue();
    const auto pixel = static_cast<const std::uint8_t*>(plane.data) + plane.rowStride * (plane.height / 2) + 4 * (plane.width / 2);
    return pixel[1] == green && pixel[3] == 255;
}
int EffectiveDpi(const LayerSource& source)
{
    return source.GetWmsSelection() ? source.GetWmsSelection()->geoServerDpi : static_cast<int>(source.GetArcGisSelection()->mapDpi);
}
} // namespace
class ServiceDpiTests final : public QObject
{
    Q_OBJECT
  private:
    void CheckDesktop(const bool arc)
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        QVERIFY(directory.isValid() && fixture.session);
        const auto filename = directory.filePath(QStringLiteral("catalog.json"));
        const auto service = arc ? fixture.Url("/arcgis/rest/services/City/MapServer?case=dpi") : fixture.Url("/scene/identify-dpi/capabilities?SERVICE=WMS");
        const auto protocol = arc ? ConnectionProtocol::ArcGisRest : ConnectionProtocol::Wms;
        const auto fieldName = arc ? QStringLiteral("arcDefaultDpi") : QStringLiteral("wmsDefaultDpi");
        QUuid id;
        {
            ConnectionStore store;
            QVERIFY(store.Load(filename).IsSuccess());
            ConnectionDialog editor(ConnectionRecord{}, ConnectionDialogMode::GlobalCreate);
            editor.show();
            QVERIFY(QTest::qWaitForWindowExposed(&editor));
            const auto kinds = editor.findChild<QComboBox*>("connectionProtocol");
            kinds->setCurrentIndex(kinds->findData(static_cast<int>(ConnectionProtocol::Xyz)));
            QVERIFY(!editor.findChild<QSpinBox*>("wmsDefaultDpi")->isVisible() && !editor.findChild<QSpinBox*>("arcDefaultDpi")->isVisible());
            kinds->setCurrentIndex(kinds->findData(static_cast<int>(protocol)));
            const auto dpi = editor.findChild<QSpinBox*>(fieldName);
            QVERIFY(dpi && dpi->isVisible() && dpi->value() == 0);
            dpi->setValue(144);
            editor.findChild<QLineEdit*>("connectionName")->setText(QStringLiteral("服务制图比例"));
            editor.findChild<QPlainTextEdit*>("connectionUrl")->setPlainText(service);
            editor.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            QCOMPARE(editor.result(), QDialog::Accepted);
            const auto record = editor.GetConnection();
            id = record.id;
            QVERIFY(!id.isNull());
            QCOMPARE(record.defaultServiceDpi, 144);
            QVERIFY(store.AddConnection(record).IsSuccess());
            QVERIFY(store.Save().IsSuccess());
        }
        MainWindow window(fixture.runtime, fixture.session, filename);
        const auto cleanup = qScopeGuard([&]
                                         {
                                             window.close();
                                             if (!fixture.Close() || !QTest::qWaitFor([&]
                                                                                      {
                                                                                          return !window.isVisible();
                                                                                      },
                                                                                      2000))
                                             {
                                                 QTest::qFail("Desktop DPI test did not close cleanly", __FILE__, __LINE__);
                                             }
                                         });
        window.resize(900, 640);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto controller = window.findChild<MapController*>();
        const auto browser = window.findChild<ServiceBrowserModel*>();
        const auto tree = window.findChild<QTreeView*>("serviceBrowser");
        QVERIFY(controller && browser && tree && browser->FindConnection(id));
        QCOMPARE(browser->FindConnection(id)->defaultServiceDpi, 144);
        QVERIFY(controller->DiscoverConnection(id).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(arc ? static_cast<bool>(browser->GetArcSource(id, service)) : static_cast<bool>(browser->GetSource(id)), 8500);
        const auto leaf = [&]
        {
            if (!arc)
            {
                return browser->FindLayerIndex(id, 2);
            }
            const auto root = browser->FindLayerIndex(id, 0);
            browser->fetchMore(root);
            const auto group = browser->index(1, 0, root);
            browser->fetchMore(group);
            return browser->index(0, 0, group);
        };
        const auto select = [&](const QModelIndex& source)
        {
            const auto view = mapweaver_test::MapIndexToView(*tree, source);
            QList<QModelIndex> parents;
            for (auto parent = view.parent(); parent.isValid(); parent = parent.parent())
            {
                parents.prepend(parent);
            }
            for (const auto& parent : parents)
            {
                tree->expand(parent);
            }
            tree->setCurrentIndex(view);
            tree->scrollTo(view);
        };
        QVERIFY(leaf().isValid());
        select(leaf());
        tree->setFocus();
        QTest::keyClick(tree, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(HasGreen(*controller, 144), 10000);
        const auto original = controller->GetScene()->layers.front().source;
        QCOMPARE(EffectiveDpi(*original), 144);
        bool overridden = false;
        select(leaf());
        QTimer::singleShot(0, &window, [&]
                           {
                               const auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                               if (!dialog)
                               {
                                   return;
                               }
                               const auto dpi = dialog->findChild<QSpinBox*>(arc ? "arcGisLayerDpi" : "layerGeoServerDpi");
                               if (!dpi || !dpi->isVisible() || dpi->value() != 144)
                               {
                                   dialog->reject();
                                   return;
                               }
                               dpi->setValue(192);
                               overridden = true;
                               dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                           });
        window.findChild<QAction*>("layerOptions")->trigger();
        QVERIFY(overridden);
        QTRY_VERIFY_WITH_TIMEOUT(controller->IsFrameCurrent() && controller->GetFrame()->GetMetadata().layers.size() == 2, 12000);
        QVERIFY(controller->SetLayerVisible(original->GetInstanceId(), false).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(HasGreen(*controller, 192), 10000);
        QCOMPARE(EffectiveDpi(*original), 144);
        const auto catalogRequests = fixture.RequestCount(QUrl(service).path());
        select(browser->FindLayerIndex(id, 0));
        QTimer::singleShot(0, &window, [&]
                           {
                               const auto editor = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
                               if (!editor)
                               {
                                   return;
                               }
                               editor->findChild<QSpinBox*>(fieldName)->setValue(96);
                               editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                           });
        window.findChild<QAction*>("editConnection")->trigger();
        QVERIFY(browser->FindConnection(id));
        QCOMPARE(browser->FindConnection(id)->defaultServiceDpi, 96);
        const auto next = browser->GetLayerInput(leaf());
        QVERIFY(next.IsSuccess());
        QCOMPARE(arc ? static_cast<int>(std::get<ArcGisLayerSelection>(*next.GetValue()).mapDpi) : std::get<WmsLayerSelection>(*next.GetValue()).geoServerDpi, 96);
        QCOMPARE(EffectiveDpi(*original), 144);
        QCOMPARE(fixture.RequestCount(QUrl(service).path()), catalogRequests);
        QVERIFY(HasGreen(*controller, 192));
    }
  private slots:
    void WmsSavedDefaultAndLayerOverride()
    {
        CheckDesktop(false);
    }
    void ArcGisSavedDefaultAndLayerOverride()
    {
        CheckDesktop(true);
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(ServiceDpiTests)
#include "ServiceDpiTests.moc"
