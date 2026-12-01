#include "ModelIndexes.h"
#include "HeadlessTestMain.h"
#include "MainWindow.h"
#include "ConnectionDialog.h"
#include "CrsWorkflow.h"
#include <QPlainTextEdit>
#include "MapController.h"
#include "ServiceBrowserModel.h"
#include "wms/WmsSourceBounds.h"
#include <QAction>
#include <QCommandLineParser>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QImage>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QStyleFactory>
#include <QStyle>
#include <QStylePlugin>
#include <QPluginLoader>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeView>
#include <algorithm>

using namespace mapweaver;
using namespace mapweaver::app;

namespace
{
QString StatusName(const StatusCode code)
{
    switch (code)
    {
    case StatusCode::Ok: return QStringLiteral("Ok");
    case StatusCode::NotReady: return QStringLiteral("NotReady");
    case StatusCode::InvalidArgument: return QStringLiteral("InvalidArgument");
    case StatusCode::UnsupportedInput: return QStringLiteral("UnsupportedInput");
    case StatusCode::ResourceExhausted: return QStringLiteral("ResourceExhausted");
    case StatusCode::DeadlineExceeded: return QStringLiteral("DeadlineExceeded");
    case StatusCode::InvalidCrs: return QStringLiteral("InvalidCrs");
    case StatusCode::TransportError: return QStringLiteral("TransportError");
    case StatusCode::TlsValidationFailed: return QStringLiteral("TlsValidationFailed");
    case StatusCode::HttpError: return QStringLiteral("HttpError");
    case StatusCode::RedirectRejected: return QStringLiteral("RedirectRejected");
    case StatusCode::InvalidCapabilities: return QStringLiteral("InvalidCapabilities");
    case StatusCode::ServiceException: return QStringLiteral("ServiceException");
    case StatusCode::UnexpectedResponse: return QStringLiteral("UnexpectedResponse");
    case StatusCode::InvalidImage: return QStringLiteral("InvalidImage");
    case StatusCode::NoCoordinateOperation: return QStringLiteral("NoCoordinateOperation");
    case StatusCode::OutsideDomain: return QStringLiteral("OutsideDomain");
    case StatusCode::UnprovenGeometry: return QStringLiteral("UnprovenGeometry");
    case StatusCode::AccuracyNotAchieved: return QStringLiteral("AccuracyNotAchieved");
    case StatusCode::ProxyResolutionFailed: return QStringLiteral("ProxyResolutionFailed");
    case StatusCode::ProxyAuthenticationFailed: return QStringLiteral("ProxyAuthenticationFailed");
    case StatusCode::ProxyConnectionFailed: return QStringLiteral("ProxyConnectionFailed");
    default: return QStringLiteral("StatusCode_%1").arg(static_cast<int>(code));
    }
}
QJsonObject DescribeStatus(const Status& status)
{
    return {{QStringLiteral("code"), StatusName(status.GetCode())}, {QStringLiteral("numericCode"), static_cast<int>(status.GetCode())},
            {QStringLiteral("diagnostic"), QString::fromStdString(status.GetDiagnostic())}};
}
bool WriteReport(const QString& path, const QJsonObject& report)
{
    QSaveFile file(path);
    const auto encoded = QJsonDocument(report).toJson(QJsonDocument::Indented);
    return file.open(QIODevice::WriteOnly) && file.write(encoded) == encoded.size() && file.commit();
}
bool Capture(QWidget& widget, const QDir& directory, const QString& name)
{
    return widget.grab().save(directory.filePath(name + QStringLiteral(".png")));
}
struct BrowserSelection
{
    QModelIndex index;
    int numSelectable = 0;
    int numNodes = 0;
    QJsonArray rejectedLayers;
    int numMissingExtents = 0;
    Status selectionStatus = Status::Ok();
};
BrowserSelection FindDefaultLayer(ServiceBrowserModel& model, const QModelIndex& connection, Runtime& runtime)
{
    BrowserSelection result;
    const auto visit = [&](const auto& recurse, const QModelIndex& parent, const int depth) -> void
    {
        if (depth > 64 || result.numNodes >= 100000)
        {
            return;
        }
        if (model.canFetchMore(parent))
        {
            model.fetchMore(parent);
        }
        for (int row = 0; row < model.rowCount(parent); row++)
        {
            const auto child = model.index(row, 0, parent);
            result.numNodes++;
            const auto selected = model.GetSelection(child);
            if (selected.IsSuccess())
            {
                result.numSelectable++;
                const auto& selection = *selected.GetValue();
                if (!result.index.isValid())
                {
                    const auto source = runtime.CreateLayerSource(selection);
                    const auto extent = source.IsSuccess() ? mapweaver::detail::GetWmsSourceDisplayBounds(**source.GetValue()) : Result<std::array<double, 4>>::Failure(source.GetStatus());
                    if (extent.IsSuccess())
                    {
                        result.index = child;
                    }
                    else if (source.IsSuccess() && extent.GetStatus().GetCode() == StatusCode::NotReady)
                    {
                        result.numMissingExtents++;
                    }
                    else
                    {
                        if (result.selectionStatus.IsSuccess())
                        {
                            result.selectionStatus = extent.GetStatus();
                        }
                        if (result.rejectedLayers.size() < 8)
                        {
                            result.rejectedLayers.append(QJsonObject{{QStringLiteral("title"), child.data().toString()}, {QStringLiteral("status"), DescribeStatus(extent.GetStatus())}});
                        }
                    }
                }
            }
            else if (result.rejectedLayers.size() < 8 && model.rowCount(child) == 0)
            {
                result.rejectedLayers.append(QJsonObject{{QStringLiteral("title"), child.data().toString()}, {QStringLiteral("status"), DescribeStatus(selected.GetStatus())}});
            }
            recurse(recurse, child, depth + 1);
        }
    };
    visit(visit, connection, 0);
    return result;
}

bool ProbeWms(const QString& url, const QString& resources, const QString& proxyMode, const QString& canvasCrs, const QDir& output, const QString& reportPath, QJsonObject& report)
{
    RuntimeOptions options;
    options.coordinateOperationPolicy = CoordinateOperationPolicy::BestAvailable;
    options.proxyOptions.mode = proxyMode == QStringLiteral("system") ? ProxyMode::System : ProxyMode::Direct;
    report.insert(QStringLiteral("proxyMode"), proxyMode);
    options.resourceLocations.resourceDirectory = resources.toUtf8().toStdString();
    const auto created = Runtime::Create(options);
    if (!created.IsSuccess())
    {
        report.insert(QStringLiteral("runtimeStatus"), DescribeStatus(created.GetStatus()));
        return false;
    }
    const auto runtime = *created.GetValue();
    const auto opened = runtime->CreateMapSession();
    if (!opened.IsSuccess())
    {
        report.insert(QStringLiteral("sessionStatus"), DescribeStatus(opened.GetStatus()));
        return false;
    }
    QTemporaryDir configuration;
    if (!configuration.isValid())
    {
        return false;
    }
    MainWindow window(runtime, *opened.GetValue(), configuration.filePath(QStringLiteral("connections.json")));
    window.resize(1100, 760);
    window.show(); // offscreen QPA only: creates no desktop window.
    QTest::qWait(30);
    if (!Capture(window, output, QStringLiteral("empty-window")))
    {
        return false;
    }
    const auto model = window.findChild<ServiceBrowserModel*>(QStringLiteral("serviceBrowserModel"));
    const auto browser = window.findChild<QTreeView*>(QStringLiteral("serviceBrowser"));
    const auto controller = window.findChild<MapController*>(QStringLiteral("mapController"));
    const auto create = window.findChild<QAction*>(QStringLiteral("newConnection"));
    const auto discover = window.findChild<QAction*>(QStringLiteral("discoverConnection"));
    const auto add = window.findChild<QAction*>(QStringLiteral("addLayer"));
    bool workflowValid = model && browser && controller && create && discover && add;
    bool screenshotsValid = true;
    bool unexpectedDialog = false;
    bool changingCanvasCrs = false;
    report.insert(QStringLiteral("stage"), QStringLiteral("connection_dialog"));
    WriteReport(reportPath, report);
    if (workflowValid)
    {
        bool dialogAccepted = false;
        QTimer dialogInput;
        dialogInput.setInterval(20);
        QElapsedTimer dialogDeadline;
        dialogDeadline.start();
        QObject::connect(&dialogInput, &QTimer::timeout, &window, [&]
                         {
                             const auto modal = QApplication::activeModalWidget();
                             const auto dialog = qobject_cast<ConnectionDialog*>(modal);
                             if (dialog)
                             {
                                 dialogInput.stop();
                                 dialog->findChild<QLineEdit*>(QStringLiteral("connectionName"))->setText(QStringLiteral("WMS 自动化验证"));
                                 dialog->findChild<QPlainTextEdit*>(QStringLiteral("connectionUrl"))->setPlainText(url);
                                 screenshotsValid = Capture(*dialog, output, QStringLiteral("connection")) && screenshotsValid;
                                 dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                                 dialogAccepted = dialog->result() == QDialog::Accepted;
                             }
                             else if (modal || dialogDeadline.elapsed() > 5000)
                             {
                                 unexpectedDialog = true;
                                 if (const auto other = qobject_cast<QDialog*>(modal))
                                 {
                                     other->reject();
                                 }
                             }
                         });
        dialogInput.start();
        create->trigger();
        dialogInput.stop();
        report.insert(QStringLiteral("dialogAccepted"), dialogAccepted);
        workflowValid = dialogAccepted && !unexpectedDialog;
    }
    // Unexpected dialogs are rejected inside the offscreen process, never shown to the desktop.
    QTimer modalGuard;
    QObject::connect(&modalGuard, &QTimer::timeout, &window, [&]
                     {
                         if (const auto modal = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
                         {
                             if (changingCanvasCrs && qobject_cast<CrsSelectionDialog*>(modal))
                             {
                                 return;
                             }
                             unexpectedDialog = true;
                             modal->reject();
                         }
                     });
    modalGuard.start(20);
    if (workflowValid)
    {
        const auto connectionIndex = model->index(0, 0, model->index(0, 0));
        const auto connection = model->GetConnection(connectionIndex);
        workflowValid = connection != nullptr;
        if (connection)
        {
            const auto connectionId = connection->id;
            browser->expand(mapweaver_test::MapIndexToView(*browser, model->index(0, 0)));
            browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, connectionIndex));
            report.insert(QStringLiteral("stage"), QStringLiteral("discovery"));
            WriteReport(reportPath, report);
            QElapsedTimer elapsed;
            elapsed.start();
            if (!controller->IsDiscovering(connectionId) && !model->GetSource(connectionId) && model->GetDiscoveryStatus(connectionId).GetCode() == StatusCode::NotReady)
            {
                discover->trigger();
            }
            const bool settled = QTest::qWaitFor([&] { return model->GetDiscoveryStatus(connectionId).GetCode() != StatusCode::NotReady; }, 35000);
            report.insert(QStringLiteral("discoveryMs"), static_cast<double>(elapsed.elapsed()));
            report.insert(QStringLiteral("discoveryStatus"), DescribeStatus(model->GetDiscoveryStatus(connectionId)));
            report.insert(QStringLiteral("browserSummary"), model->GetSummary(connectionIndex));
            report.insert(QStringLiteral("numBrowserChildren"), model->rowCount(connectionIndex));
            browser->expand(mapweaver_test::MapIndexToView(*browser, connectionIndex));
            const auto source = model->GetSource(connectionId);
            if (!settled || !source)
            {
                report.insert(QStringLiteral("result"), settled ? QStringLiteral("discovery_failed") : QStringLiteral("discovery_timeout"));
            }
            else
            {
                report.insert(QStringLiteral("version"), source->GetVersion() == WmsVersion::V111 ? QStringLiteral("1.1.1") : QStringLiteral("1.3.0"));
                report.insert(QStringLiteral("numLayers"), static_cast<int>(source->GetLayers().size()));
                report.insert(QStringLiteral("numCrsCandidates"), static_cast<int>(source->GetCrsCandidates().size()));
                QJsonArray formats;
                for (const auto& format : source->GetFormats())
                {
                    formats.append(QString::fromStdString(format));
                }
                report.insert(QStringLiteral("formats"), formats);
                const auto selected = FindDefaultLayer(*model, connectionIndex, *runtime);
                report.insert(QStringLiteral("numSelectableLayers"), selected.numSelectable);
                report.insert(QStringLiteral("numBrowserNodes"), selected.numNodes);
                report.insert(QStringLiteral("rejectedLayers"), selected.rejectedLayers);
                report.insert(QStringLiteral("numMissingExtentLayers"), selected.numMissingExtents);
                report.insert(QStringLiteral("selectionStatus"), DescribeStatus(selected.selectionStatus));
                if (!selected.index.isValid())
                {
                    report.insert(QStringLiteral("result"), !selected.selectionStatus.IsSuccess() ? QStringLiteral("layer_admission_failed") : selected.numMissingExtents > 0 ? QStringLiteral("needs_extent") : QStringLiteral("no_supported_default_layer"));
                }
                else
                {
                    const auto selection = *model->GetSelection(selected.index).GetValue();
                    report.insert(QStringLiteral("layerId"), static_cast<double>(selection.layerId));
                    report.insert(QStringLiteral("layerTitle"), selected.index.data().toString());
                    report.insert(QStringLiteral("format"), QString::fromStdString(selection.format));
                    report.insert(QStringLiteral("crs"), QString::fromStdString(selection.crsIdentifier));
                    report.insert(QStringLiteral("getMapEndpoint"), QString::fromStdString(source->GetMapUrl()));
                    const auto& layer = source->GetLayers()[static_cast<std::size_t>(selection.layerId - 1)];
                    report.insert(QStringLiteral("layerName"), QString::fromStdString(layer.name));
                    report.insert(QStringLiteral("stage"), QStringLiteral("map"));
                    WriteReport(reportPath, report);
                    for (auto parent = selected.index.parent(); parent.isValid(); parent = parent.parent())
                    {
                        browser->expand(mapweaver_test::MapIndexToView(*browser, parent));
                    }
                    browser->setCurrentIndex(mapweaver_test::MapIndexToView(*browser, selected.index));
                    browser->scrollTo(mapweaver_test::MapIndexToView(*browser, selected.index));
                    elapsed.restart();
                    add->trigger();
                    bool frameSettled = QTest::qWaitFor([&] { return controller->GetWorkState() != MapWorkState::Loading; }, 65000);
                    bool canvasApplied = true;
                    if (!canvasCrs.isEmpty() && frameSettled && controller->IsFrameCurrent())
                    {
                        report.insert(QStringLiteral("initialCanvasCrs"), QString::fromStdString(controller->GetCanvasCrs()->GetDefinition().text));
                        report.insert(QStringLiteral("initialFrameGeneration"), static_cast<double>(controller->GetFrame()->GetMetadata().generation));
                        report.insert(QStringLiteral("initialMapStatus"), DescribeStatus(controller->GetWorkStatus()));
                        report.insert(QStringLiteral("stage"), QStringLiteral("canvas_crs"));
                        WriteReport(reportPath, report);
                        changingCanvasCrs = true;
                        canvasApplied = mapweaver_test::ChangeCanvasCrs(window, canvasCrs);
                        changingCanvasCrs = false;
                        report.insert(QStringLiteral("canvasCrsAccepted"), canvasApplied);
                        if (canvasApplied)
                        {
                            frameSettled = QTest::qWaitFor([&]
                            {
                                return controller->GetWorkState() != MapWorkState::Loading;
                            }, 65000);
                        }
                    }
                    if (controller->GetCanvasCrs())
                    {
                        report.insert(QStringLiteral("canvasCrs"), QString::fromStdString(controller->GetCanvasCrs()->GetDefinition().text));
                    }
                    report.insert(QStringLiteral("mapMs"), static_cast<double>(elapsed.elapsed()));
                    report.insert(QStringLiteral("mapAdmissionStatus"), DescribeStatus(controller->GetLastStatus()));
                    report.insert(QStringLiteral("mapStatus"), DescribeStatus(controller->GetScene() ? controller->GetWorkStatus() : controller->GetLastStatus()));
                    report.insert(QStringLiteral("mapSummary"), controller->GetStatusText());
                    if (const auto target = controller->GetTargetView())
                    {
                        QJsonArray transform;
                        for (const auto value : target->grid.transform)
                        {
                            transform.append(value);
                        }
                        report.insert(QStringLiteral("viewGrid"), QJsonObject{{QStringLiteral("columns"), static_cast<int>(target->grid.numColumns)}, {QStringLiteral("rows"), static_cast<int>(target->grid.numRows)}, {QStringLiteral("transform"), transform}});
                    }
                    const auto frame = controller->GetFrame();
                    if (canvasApplied && frameSettled && frame && controller->IsFrameCurrent())
                    {
                        report.insert(QStringLiteral("frameCurrent"), true);
                        const auto& metadata = frame->GetMetadata();
                        report.insert(QStringLiteral("frameGeneration"), static_cast<double>(metadata.generation));
                        report.insert(QStringLiteral("frameCanvasCrs"), QString::fromStdString(metadata.view.crs->GetDefinition().text));
                        QJsonArray operations;
                        for (const auto& frameLayer : metadata.layers)
                        {
                            if (frameLayer.processing)
                            {
                                const auto& operation = frameLayer.processing->operation;
                                operations.append(QJsonObject{{QStringLiteral("isBallpark"), operation.isBallpark}, {QStringLiteral("usedFallback"), operation.usedFallback}, {QStringLiteral("hasAccuracy"), operation.hasAccuracy}, {QStringLiteral("accuracyMetres"), operation.accuracyMetres}, {QStringLiteral("identity"), QString::fromStdString(operation.identity)}});
                            }
                        }
                        report.insert(QStringLiteral("operations"), operations);
                        report.insert(QStringLiteral("numSucceededLayers"), static_cast<int>(metadata.numSucceededLayers));
                        report.insert(QStringLiteral("numContributingLayers"), static_cast<int>(metadata.numContributingLayers));
                        report.insert(QStringLiteral("result"), metadata.completeness == FrameCompleteness::Complete ? QStringLiteral("frame_complete") : QStringLiteral("frame_partial"));
                        const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
                        report.insert(QStringLiteral("rgba8Generated"), pixels.IsSuccess());
                        if (pixels.IsSuccess())
                        {
                            const auto& view = *pixels.GetValue();
                            const auto bytes = static_cast<const uchar*>(view.data);
                            std::uint64_t numNonTransparent = 0;
                            for (std::uint32_t row = 0; row < view.height; row++)
                            {
                                for (std::uint32_t column = 0; column < view.width; column++)
                                {
                                    numNonTransparent += bytes[row * view.rowStride + column * 4 + 3] != 0;
                                }
                            }
                            report.insert(QStringLiteral("numNonTransparentPixels"), static_cast<double>(numNonTransparent));
                            report.insert(QStringLiteral("width"), static_cast<int>(view.width));
                            report.insert(QStringLiteral("height"), static_cast<int>(view.height));
                            const QImage image(bytes, static_cast<int>(view.width), static_cast<int>(view.height), static_cast<qsizetype>(view.rowStride), QImage::Format_RGBA8888);
                            screenshotsValid = image.save(output.filePath(QStringLiteral("frame.png"))) && screenshotsValid;
                        }
                        else
                        {
                            report.insert(QStringLiteral("result"), QStringLiteral("map_output_missing"));
                        }
                    }
                    else
                    {
                        report.insert(QStringLiteral("result"), !canvasApplied ? QStringLiteral("canvas_crs_failed") : frameSettled ? QStringLiteral("map_failed") : QStringLiteral("map_timeout"));
                    }
                    report.insert(QStringLiteral("unexpectedDialog"), unexpectedDialog);
                }
            }
            screenshotsValid = Capture(window, output, QStringLiteral("window")) && screenshotsValid;
        }
    }
    window.close();
    const auto close = runtime->Close();
    const bool closed = QTest::qWaitFor([&] { return close->GetState().IsQuiescent(); }, 5000);
    report.insert(QStringLiteral("closed"), closed);
    report.insert(QStringLiteral("screenshotsSaved"), screenshotsValid);
    report.insert(QStringLiteral("stage"), QStringLiteral("finished"));
    return workflowValid && !unexpectedDialog && screenshotsValid && closed;
}
} // namespace

int main(int numArguments, char* arguments[])
{
    mapweaver_test::HeadlessArguments headless(numArguments, arguments);
    QApplication application(headless.count, headless.pointers.data());
    mapweaver_test::ConfigureHeadlessFonts(application);
    application.setQuitOnLastWindowClosed(false);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption(QCommandLineOption(QStringLiteral("proxy-mode"), QStringLiteral("Desktop default system proxy, or explicit direct for controlled fixtures."), QStringLiteral("mode"), QStringLiteral("system")));
    parser.addOption(QCommandLineOption(QStringLiteral("canvas-crs"), QStringLiteral("Change the canvas using its real selector after the initial frame, using an authority:code identifier."), QStringLiteral("identifier")));
    parser.addOptions({{{QStringLiteral("url")}, QStringLiteral("One external WMS URL; never read from the user configuration."), QStringLiteral("url")},
                       {{QStringLiteral("resources")}, QStringLiteral("Fixed production resource directory."), QStringLiteral("directory")},
                       {{QStringLiteral("output")}, QStringLiteral("Required JSON report; screenshots are written alongside."), QStringLiteral("file")},
                       {{QStringLiteral("style-root")}, QStringLiteral("Isolate Qt style search to this plugin root."), QStringLiteral("directory")},
                       {{QStringLiteral("inspect-styles")}, QStringLiteral("Check native style keys and real style construction, without a window.")}});
    parser.process(application);
    const auto reportPath = parser.value(QStringLiteral("output"));
    const QDir output(QFileInfo(reportPath).absolutePath());
    if (reportPath.isEmpty() || !output.mkpath(QStringLiteral(".")) || QGuiApplication::platformName() != QStringLiteral("offscreen"))
    {
        return 2;
    }
    QJsonObject report{{QStringLiteral("platform"), QGuiApplication::platformName()}, {QStringLiteral("nativeDialogsDisabled"), QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs)},
                       {QStringLiteral("result"), QStringLiteral("workflow_error")}};
    if (parser.isSet(QStringLiteral("inspect-styles")))
    {
        // Windows CRT的窄argv不是UTF-8；只使用Qt解析后的Unicode路径。
        const auto styleRoot = parser.value(QStringLiteral("style-root"));
        QCoreApplication::setLibraryPaths({styleRoot});
#ifdef QT_DEBUG
        const auto pluginName = QStringLiteral("styles/qmodernwindowsstyled.dll");
#else
        const auto pluginName = QStringLiteral("styles/qmodernwindowsstyle.dll");
#endif
        QPluginLoader loader(QDir(styleRoot).filePath(pluginName));
        const auto plugin = qobject_cast<QStylePlugin*>(loader.instance());
        const auto keys = QStyleFactory::keys();
        const std::unique_ptr<QStyle> vista(plugin ? plugin->create(QStringLiteral("windowsvista")) : nullptr);
        const std::unique_ptr<QStyle> modern(plugin ? plugin->create(QStringLiteral("windows11")) : nullptr);
        report.insert(QStringLiteral("styleKeys"), QJsonArray::fromStringList(keys));
        report.insert(QStringLiteral("pluginError"), plugin ? QString() : loader.errorString());
        report.insert(QStringLiteral("nativeStylesCreatable"), vista != nullptr && modern != nullptr);
        report.insert(QStringLiteral("result"), vista && modern ? QStringLiteral("styles_ready") : QStringLiteral("styles_missing"));
        return WriteReport(reportPath, report) && vista && modern ? 0 : 1;
    }
    const auto proxyMode = parser.value(QStringLiteral("proxy-mode"));
    if (proxyMode != QStringLiteral("system") && proxyMode != QStringLiteral("direct"))
    {
        return 2;
    }
    const bool valid = ProbeWms(parser.value(QStringLiteral("url")), parser.value(QStringLiteral("resources")), proxyMode, parser.value(QStringLiteral("canvas-crs")), output, reportPath, report);
    if (!valid)
    {
        report.insert(QStringLiteral("serviceResult"), report.value(QStringLiteral("result")));
        report.insert(QStringLiteral("result"), QStringLiteral("workflow_error"));
    }
    return WriteReport(reportPath, report) && valid ? 0 : 2;
}
