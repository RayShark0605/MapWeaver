#include "HeadlessTestMain.h"
#include "ServiceBrowserModel.h"
#include "GuiFixture.h"
#include <QAbstractItemModelTester>
#include <QMimeData>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;

namespace
{
ConnectionRecord MakeConnection(const GuiFixture& fixture, const QString& name, const QString& route)
{
    ConnectionRecord connection;
    connection.id = QUuid::createUuid();
    connection.name = name;
    connection.url = fixture.Url(route);
    return connection;
}
QModelIndex Expand(ServiceBrowserModel& model, const QModelIndex& index)
{
    if (model.canFetchMore(index))
    {
        model.fetchMore(index);
    }
    return index;
}
QModelIndex GetNamedParent(ServiceBrowserModel& model, const int connectionRow = 0)
{
    const auto connection = Expand(model, model.index(connectionRow, 0, model.index(0, 0)));
    const auto group = Expand(model, model.index(0, 0, connection));
    return model.index(0, 0, group);
}
} // namespace

class ServiceBrowserTests final : public QObject
{
    Q_OBJECT
private slots:
    void CurrentCanvasCrsUpdatesMaterializedDefaultsButNotOldDrag()
    {
        GuiFixture fixture;
        const auto source = fixture.Discover(QStringLiteral("/scene/plain/capabilities"));
        const auto preferred = fixture.Resolve("EPSG:4326");
        QVERIFY(source && preferred);
        const auto connection = MakeConnection(fixture, QStringLiteral("默认坐标系"), QStringLiteral("/scene/plain/capabilities"));
        ServiceBrowserModel model;
        model.SetConnections({connection});
        const auto discovery = model.BeginDiscovery(connection.id);
        QVERIFY(discovery.IsSuccess());
        QVERIFY(model.SetSource(connection.id, *discovery.GetValue(), source));
        const auto layer = GetNamedParent(model);
        const auto original = model.GetSelection(layer);
        QVERIFY(original.IsSuccess());
        QCOMPARE(original.GetValue()->crsIdentifier, std::string("CRS:84"));
        const auto heldSource = fixture.runtime->CreateLayerSource(*original.GetValue());
        QVERIFY(heldSource.IsSuccess());
        const std::unique_ptr<QMimeData> payload(model.mimeData({layer}));
        model.SetPreferredCrs(preferred);
        const auto current = model.GetSelection(layer);
        QVERIFY(current.IsSuccess());
        QCOMPARE(current.GetValue()->crsIdentifier, std::string("EPSG:4326"));
        const auto decoded = model.DecodeMimeData(payload.get());
        QVERIFY(decoded.IsSuccess());
        QCOMPARE(decoded.GetValue()->crsIdentifier, std::string("CRS:84"));
        QMimeData forwarded;
        forwarded.setData(model.mimeTypes().front(), payload->data(model.mimeTypes().front()));
        const auto forwardedSelection = model.DecodeMimeData(&forwarded);
        QVERIFY(forwardedSelection.IsSuccess());
        QCOMPARE(forwardedSelection.GetValue()->crsIdentifier, std::string("CRS:84"));
        QCOMPARE((*heldSource.GetValue())->GetWmsSelection()->crsIdentifier, std::string("CRS:84"));
        ServiceBrowserModel reversed;
        reversed.SetPreferredCrs(preferred);
        reversed.SetConnections({connection});
        const auto second = reversed.BeginDiscovery(connection.id);
        QVERIFY(second.IsSuccess());
        QVERIFY(reversed.SetSource(connection.id, *second.GetValue(), source));
        QCOMPARE(reversed.GetSelection(GetNamedParent(reversed)).GetValue()->crsIdentifier, current.GetValue()->crsIdentifier);
        model.SetPreferredCrs(nullptr);
        QCOMPARE(model.GetSelection(layer).GetValue()->crsIdentifier, std::string("CRS:84"));
        QVERIFY(fixture.Close());
    }
    void DiscoveryFailureIsVisibleAndRetryClearsIt()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto connection = MakeConnection(fixture, QStringLiteral("失败服务"), QStringLiteral("/gui/single/capabilities"));
        const auto source = fixture.Discover(QStringLiteral("/gui/single/capabilities"));
        QVERIFY(source);
        ServiceBrowserModel model;
        QAbstractItemModelTester modelTester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        modelTester.setUseFetchMore(false);
        model.SetConnections({connection});
        auto connectionIndex = model.index(0, 0, model.index(0, 0));
        const auto first = model.BeginDiscovery(connection.id);
        QVERIFY(first.IsSuccess());
        const auto failure = Status::Error(StatusCode::HttpError, OperationStage::Processing, "HTTP response status 403");
        QVERIFY(model.SetFailure(connection.id, *first.GetValue(), failure));
        QVERIFY(connectionIndex.data().toString().contains(QStringLiteral("失败")));
        QCOMPARE(model.rowCount(connectionIndex), 1);
        const auto errorIndex = model.index(0, 0, connectionIndex);
        const auto errorText = errorIndex.data().toString();
        QVERIFY(errorIndex.data().toString().contains(QStringLiteral("403")));
        QVERIFY(errorIndex.data().toString().contains(QStringLiteral("拒绝")));
        QVERIFY(!model.GetSelection(errorIndex).IsSuccess());
        QVERIFY(!(model.flags(errorIndex) & Qt::ItemIsDragEnabled));
        const auto other = MakeConnection(fixture, QStringLiteral("另一个连接"), QStringLiteral("/gui/other/capabilities"));
        model.SetConnections({connection, other});
        connectionIndex = model.index(0, 0, model.index(0, 0));
        QCOMPARE(model.rowCount(connectionIndex), 1);
        QCOMPARE(model.index(0, 0, connectionIndex).data().toString(), errorText);
        const auto retry = model.BeginDiscovery(connection.id);
        QVERIFY(retry.IsSuccess());
        QCOMPARE(model.rowCount(connectionIndex), 1); // 新读取保留明确加载占位，不沿用旧错误。
        QVERIFY(model.index(0, 0, connectionIndex).data().toString().contains(QStringLiteral("读取")));
        QVERIFY(!model.SetFailure(connection.id, *first.GetValue(), failure));
        QVERIFY(model.SetSource(connection.id, *retry.GetValue(), source));
        QVERIFY(!connectionIndex.data().toString().contains(QStringLiteral("（连接失败）")));
        QVERIFY(model.rowCount(connectionIndex) > 0);
        QVERIFY(model.index(0, 0, connectionIndex).data().toString() != errorText);
    }
    void SingletonCollapseAndAllUniqueNamedParent()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto connection = MakeConnection(fixture, QStringLiteral("一个连接"), QStringLiteral("/gui/single/capabilities"));
        const auto source = fixture.Discover(QStringLiteral("/gui/single/capabilities"));
        QVERIFY(source);
        ServiceBrowserModel model;
        QAbstractItemModelTester modelTester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        modelTester.setUseFetchMore(false);
        model.SetConnections({connection});
        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(model.index(0, 0).data().toString(), QStringLiteral("WMS/WMTS"));
        QCOMPARE(model.index(1, 0).data().toString(), QStringLiteral("XYZ"));
        QCOMPARE(model.index(2, 0).data().toString(), QStringLiteral("ArcGIS REST"));
        const auto discovery = model.BeginDiscovery(connection.id);
        QVERIFY(discovery.IsSuccess());
        QVERIFY(model.SetSource(connection.id, *discovery.GetValue(), source));
        const auto parent = GetNamedParent(model);
        const auto selection = model.GetSelection(parent);
        QVERIFY(selection.IsSuccess());
        QCOMPARE(selection.GetValue()->layerId, std::uint64_t(2));
        QCOMPARE(selection.GetValue()->styleKind, WmsStyleKind::ServiceDefault);
        QVERIFY(selection.GetValue()->styleName.empty());
        QCOMPARE(QString::fromStdString(selection.GetValue()->format), QStringLiteral("image/png"));
        QCOMPARE(QString::fromStdString(selection.GetValue()->crsIdentifier), QStringLiteral("CRS:84"));
        const auto summary = model.GetSummary(parent);
        QVERIFY(summary.contains(QStringLiteral("image/png")));
        QVERIFY(summary.contains(QStringLiteral("CRS:84")));
        QVERIFY(summary.contains(QStringLiteral("STYLES=")));
        Expand(model, parent);
        QCOMPARE(model.rowCount(parent), 1); // 真实业务子层保留，不制造单值参数节点。
        QCOMPARE(model.GetSelection(model.index(0, 0, parent)).GetValue()->layerId, std::uint64_t(3));
        QVERIFY(!model.GetSelection(model.parent(parent)).IsSuccess()); // 无Name的分组不加入。
        QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/single/map")), 0u);
        QVERIFY(fixture.Close());
    }
    void FormatsAreAutomaticAndRealLayersRemain()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto connection = MakeConnection(fixture, QStringLiteral("格式"), QStringLiteral("/gui/two-formats/capabilities"));
        const auto source = fixture.Discover(QStringLiteral("/gui/two-formats/capabilities"));
        QVERIFY(source);
        ServiceBrowserModel model;
        model.SetConnections({connection});
        const auto revision = model.BeginDiscovery(connection.id);
        QVERIFY(revision.IsSuccess());
        QVERIFY(model.SetSource(connection.id, *revision.GetValue(), source));
        const auto parent = Expand(model, GetNamedParent(model));
        QCOMPARE(model.rowCount(parent), 1); // 只保留真实业务子层，不把格式候选展开成选择树。
        const auto selection = model.GetSelection(parent);
        QVERIFY(selection.IsSuccess());
        QCOMPARE(selection.GetValue()->format, std::string("image/png"));
        QCOMPARE(source->GetFormats().size(), std::size_t(2)); // 自动选择不删除JPEG等真实声明。
        QCOMPARE(model.index(0, 0, parent).data().toString(), QStringLiteral("Child"));
        QVERIFY(model.flags(parent).testFlag(Qt::ItemIsDragEnabled));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/two-formats/map")), 0u);
        QVERIFY(fixture.Close());
    }
    void DefaultLayerNeedsNoStyleOrCrsTree()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto connection = MakeConnection(fixture, QStringLiteral("自动参数"), QStringLiteral("/scene/plain/capabilities"));
        const auto source = fixture.Discover(QStringLiteral("/scene/plain/capabilities"));
        QVERIFY(source);
        ServiceBrowserModel model;
        model.SetConnections({connection});
        const auto revision = model.BeginDiscovery(connection.id);
        QVERIFY(revision.IsSuccess());
        QVERIFY(model.SetSource(connection.id, *revision.GetValue(), source));
        const auto parent = Expand(model, GetNamedParent(model));
        const auto selected = model.GetSelection(parent);
        QVERIFY(selected.IsSuccess());
        QCOMPARE(selected.GetValue()->format, std::string("image/png"));
        QCOMPARE(selected.GetValue()->styleKind, WmsStyleKind::ServiceDefault);
        QCOMPARE(selected.GetValue()->crsIdentifier, std::string("CRS:84"));
        QCOMPARE(model.rowCount(parent), 1);
        const std::unique_ptr<QMimeData> mime(model.mimeData({parent}));
        QVERIFY(model.DecodeMimeData(mime.get()).IsSuccess());
        QCOMPARE(model.DecodeMimeData(mime.get()).GetValue()->crsIdentifier, std::string("CRS:84"));
        QVERIFY(fixture.Close());
    }
    void TwoConnectionsStayIndependent()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        auto first = MakeConnection(fixture, QStringLiteral("甲"), QStringLiteral("/gui/red/capabilities"));
        const auto second = MakeConnection(fixture, QStringLiteral("乙"), QStringLiteral("/gui/blue/capabilities"));
        const auto firstSource = fixture.Discover(QStringLiteral("/gui/red/capabilities"));
        const auto secondSource = fixture.Discover(QStringLiteral("/gui/blue/capabilities"));
        QVERIFY(firstSource && secondSource);
        ServiceBrowserModel model;
        model.SetConnections({first, second});
        const auto firstRevision = model.BeginDiscovery(first.id);
        const auto secondRevision = model.BeginDiscovery(second.id);
        QVERIFY(firstRevision.IsSuccess() && secondRevision.IsSuccess());
        QVERIFY(!model.SetSource(first.id, *firstRevision.GetValue(), secondSource));
        QVERIFY(model.SetSource(first.id, *firstRevision.GetValue(), firstSource));
        QVERIFY(model.SetSource(second.id, *secondRevision.GetValue(), secondSource));
        const auto firstSelection = model.GetSelection(GetNamedParent(model, 0));
        const auto secondSelection = model.GetSelection(GetNamedParent(model, 1));
        QVERIFY(firstSelection.IsSuccess() && secondSelection.IsSuccess());
        QVERIFY(firstSelection.GetValue()->source != secondSelection.GetValue()->source);
        const auto loaded = fixture.runtime->CreateLayerSource(*firstSelection.GetValue());
        const auto duplicate = fixture.runtime->CreateLayerSource(*firstSelection.GetValue());
        QVERIFY(loaded.IsSuccess() && duplicate.IsSuccess());
        QVERIFY((*loaded.GetValue())->GetInstanceId() != (*duplicate.GetValue())->GetInstanceId());
        first.url = fixture.Url(QStringLiteral("/gui/changed/capabilities"));
        model.SetConnections({first, second});
        QVERIFY(!model.SetSource(first.id, *firstRevision.GetValue(), firstSource));
        QCOMPARE(model.GetSelection(GetNamedParent(model, 1)).GetValue()->source, secondSource);
        QCOMPARE((*loaded.GetValue())->GetWmsSelection()->source, firstSource);
        QCOMPARE((*loaded.GetValue())->GetWmsSelection()->crsIdentifier, std::string("CRS:84"));
        QVERIFY(fixture.Close());
    }
    void StaleAndForgedDragNeverRebindSelection()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto connection = MakeConnection(fixture, QStringLiteral("拖放"), QStringLiteral("/gui/single/capabilities"));
        const auto source = fixture.Discover(QStringLiteral("/gui/single/capabilities"));
        QVERIFY(source);
        ServiceBrowserModel model;
        model.SetConnections({connection});
        const auto revision = model.BeginDiscovery(connection.id);
        QVERIFY(revision.IsSuccess());
        QVERIFY(model.SetSource(connection.id, *revision.GetValue(), source));
        const auto parent = GetNamedParent(model);
        const std::unique_ptr<QMimeData> mime(model.mimeData({parent}));
        const auto decoded = model.DecodeMimeData(mime.get());
        QVERIFY(decoded.IsSuccess());
        QCOMPARE(decoded.GetValue()->source, source);
        QCOMPARE(decoded.GetValue()->layerId, std::uint64_t(2));
        QMimeData forged;
        forged.setData(model.mimeTypes().front(), QByteArray(4096, 'x'));
        QVERIFY(!model.DecodeMimeData(&forged).IsSuccess());
        const auto refreshed = model.BeginDiscovery(connection.id);
        QVERIFY(refreshed.IsSuccess());
        QVERIFY(!model.DecodeMimeData(mime.get()).IsSuccess());
        QVERIFY(!model.SetSource(connection.id, *revision.GetValue(), source));
        QCOMPARE(fixture.RequestCount(QStringLiteral("/gui/single/map")), 0u);
        QVERIFY(fixture.Close());
    }
    void ResetSignalsObserveOldSnapshotUntilResetBegins()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto connection = MakeConnection(fixture, QStringLiteral("重置"), QStringLiteral("/gui/single/capabilities"));
        const auto source = fixture.Discover(QStringLiteral("/gui/single/capabilities"));
        QVERIFY(source);
        ServiceBrowserModel model;
        model.SetConnections({connection});
        const auto first = model.BeginDiscovery(connection.id);
        QVERIFY(first.IsSuccess());
        QVERIFY(model.SetSource(connection.id, *first.GetValue(), source));
        QVERIFY(GetNamedParent(model).isValid());
        bool observedOriginal = false;
        connect(&model, &QAbstractItemModel::modelAboutToBeReset, this, [&]
                {
                    observedOriginal = model.GetSource(connection.id) == source;
                });
        connect(&model, &QAbstractItemModel::rowsAboutToBeRemoved, this, [&]
                {
                    observedOriginal = model.GetSource(connection.id) == source;
                });
        const auto next = model.BeginDiscovery(connection.id);
        QVERIFY(next.IsSuccess());
        QVERIFY(observedOriginal); // 视图仍持旧索引时，旧元数据不能被先清除。
        QVERIFY(fixture.Close());
    }
    void DiagnosticRowsExplainCompatibilityAndKeepValidSiblings()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto connection = MakeConnection(fixture, QStringLiteral("诊断"), QStringLiteral("/wms/warnings-http"));
        const auto source = fixture.Discover(QStringLiteral("/wms/warnings-http"));
        QVERIFY(source);
        QVERIFY(!source->GetDiagnostics().empty());
        ServiceBrowserModel model;
        model.SetConnections({connection});
        const auto revision = model.BeginDiscovery(connection.id);
        QVERIFY(revision.IsSuccess());
        QVERIFY(model.SetSource(connection.id, *revision.GetValue(), source));
        const auto service = Expand(model, model.index(0, 0, model.index(0, 0)));
        QCOMPARE(model.rowCount(service), 2); // 原图层树和一处汇总，不连续弹窗或丢层。
        const auto diagnostics = Expand(model, model.index(1, 0, service));
        QCOMPARE(model.rowCount(diagnostics), static_cast<int>(source->GetDiagnostics().size()));
        QVERIFY(diagnostics.data().toString().contains(QStringLiteral("处理记录")));
        const auto parent = Expand(model, GetNamedParent(model));
        const auto invalidChild = model.index(model.rowCount(parent) - 1, 0, parent);
        QVERIFY(!source->GetLayers()[2].metadataStatus.IsSuccess());
        QCOMPARE(model.GetSelection(invalidChild).GetStatus().GetCode(), source->GetLayers()[2].metadataStatus.GetCode());
        QCOMPARE(fixture.RequestCount(QStringLiteral("/wms/http-map")), 0u);
        QVERIFY(fixture.Close());
    }
    void RefreshOneConnectionKeepsOtherCompleteSelection()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto first = MakeConnection(fixture, QStringLiteral("甲"), QStringLiteral("/gui/red/capabilities"));
        const auto second = MakeConnection(fixture, QStringLiteral("乙"), QStringLiteral("/gui/blue/capabilities"));
        const auto firstSource = fixture.Discover(QStringLiteral("/gui/red/capabilities"));
        const auto secondSource = fixture.Discover(QStringLiteral("/gui/blue/capabilities"));
        QVERIFY(firstSource && secondSource);
        ServiceBrowserModel model;
        model.SetConnections({first, second});
        const auto firstRevision = model.BeginDiscovery(first.id);
        const auto secondRevision = model.BeginDiscovery(second.id);
        QVERIFY(firstRevision.IsSuccess() && secondRevision.IsSuccess());
        QVERIFY(model.SetSource(first.id, *firstRevision.GetValue(), firstSource));
        QVERIFY(model.SetSource(second.id, *secondRevision.GetValue(), secondSource));
        const auto selected = GetNamedParent(model, 1);
        const QPersistentModelIndex retainedIndex(selected);
        const std::unique_ptr<QMimeData> payload(model.mimeData({selected}));
        const auto refreshed = model.BeginDiscovery(first.id);
        QVERIFY(refreshed.IsSuccess());
        QVERIFY(retainedIndex.isValid());
        QVERIFY(model.DecodeMimeData(payload.get()).IsSuccess());
        const auto nextSource = fixture.Discover(QStringLiteral("/gui/red/capabilities"));
        QVERIFY(nextSource);
        QVERIFY(model.SetSource(first.id, *refreshed.GetValue(), nextSource));
        QVERIFY(retainedIndex.isValid());
        QCOMPARE(model.DecodeMimeData(payload.get()).GetValue()->source, secondSource);
        QCOMPARE(model.GetSelection(retainedIndex).GetValue()->source, secondSource);
        QVERIFY(fixture.Close());
    }
    void UnsupportedRootsAndServiceMarkupStayHonest()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        const auto connection = MakeConnection(fixture, QStringLiteral("原文标签"), QStringLiteral("/gui/markup/capabilities"));
        const auto source = fixture.Discover(QStringLiteral("/gui/markup/capabilities"));
        QVERIFY(source);
        ServiceBrowserModel model;
        model.SetConnections({connection});
        QVERIFY(model.GetSummary(model.index(0, 0)).contains(QStringLiteral("WMTS")));
        QVERIFY(model.GetSummary(model.index(1, 0)).contains(QStringLiteral("瓦片模板")));
        QVERIFY(model.GetSummary(model.index(2, 0)).contains(QStringLiteral("MapServer")));
        QVERIFY(model.GetSummary(model.index(2, 0)).contains(QStringLiteral("ImageServer")));
        QVERIFY(!model.GetLayerInput(model.index(1, 0)).IsSuccess());
        QVERIFY(!model.GetLayerInput(model.index(2, 0)).IsSuccess());
        const auto revision = model.BeginDiscovery(connection.id);
        QVERIFY(revision.IsSuccess());
        QVERIFY(model.SetSource(connection.id, *revision.GetValue(), source));
        const auto parent = GetNamedParent(model);
        QVERIFY(parent.data().toString().contains(QStringLiteral("<img")));
        QVERIFY(model.GetSummary(parent).contains(QStringLiteral("<img")));
        QVERIFY(parent.data(Qt::ToolTipRole).toString().contains(QStringLiteral("&lt;img")));
        QVERIFY(model.GetSelection(parent).IsSuccess());
        QCOMPARE(model.GetSelection(parent).GetValue()->source->GetLayers()[1].name, std::string("parent"));
        QVERIFY(fixture.Close());
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(ServiceBrowserTests)
#include "ServiceBrowserTests.moc"
