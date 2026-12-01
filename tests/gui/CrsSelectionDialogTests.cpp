#include "HeadlessTestMain.h"
#include "CrsSelectionDialog.h"
#include "CrsAreaPreview.h"
#include "CustomCrsDialog.h"
#include "CustomCrsLibrary.h"
#include "MapController.h"
#include "GuiFixture.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableView>
#include <QTimer>
#include <QPainter>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QStyleOptionViewItem>
#include <QScrollBar>
#include <QWheelEvent>
#include <QTemporaryDir>
#include <mapweaver/CrsMetadataSnapshot.h>
using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;
namespace
{
// 复现按单元格单独绘制圆角的样式类别；不替换应用全局主题。
class RoundedCellStyle final : public QProxyStyle
{
  public:
    RoundedCellStyle()
        : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion")))
    {
    }
    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override
    {
        if (element == PE_PanelItemViewItem && (option->state & State_Selected))
        {
            painter->save();
            painter->setPen(Qt::NoPen);
            painter->setBrush(option->palette.highlight());
            painter->drawRoundedRect(option->rect.adjusted(3, 2, -3, -2), 4, 4);
            painter->restore();
            return;
        }
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
};
bool Choose(CrsSelectionDialog& dialog, const QString& identifier)
{
    const auto search = dialog.findChild<QLineEdit*>(QStringLiteral("crsSearch"));
    const auto table = dialog.findChild<QTableView*>(QStringLiteral("crsTable"));
    search->setText(identifier);
    if (!QTest::qWaitFor([&]
                         {
                             return table->model()->rowCount() > 0;
                         },
                         5000))
    {
        return false;
    }
    table->setCurrentIndex(table->model()->index(0, 0));
    return true;
}
}
class CrsSelectionDialogTests final : public QObject
{
    Q_OBJECT
  private slots:
    void LongAreaTextIsCompleteSelectableAndScrollable()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        library.Load(directory.filePath(QStringLiteral("connections.json")));
        MapController controller(fixture.runtime, fixture.session);
        CrsSelectionDialog dialog(&controller, fixture.session, &library);
        dialog.resize(900, 650);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QVERIFY(Choose(dialog, QStringLiteral("EPSG:6454")));
        const auto wkt = dialog.findChild<QPlainTextEdit*>(QStringLiteral("crsWkt"));
        QTRY_VERIFY_WITH_TIMEOUT(wkt->toPlainText().contains(QStringLiteral("Illinois East")), 5000);
        const auto description = dialog.findChild<QPlainTextEdit*>(QStringLiteral("crsAreaDescription"));
        QVERIFY(description);
        QVERIFY(description->isReadOnly());
        QVERIFY(description->textInteractionFlags().testFlag(Qt::TextSelectableByMouse));
        QVERIFY(description->textInteractionFlags().testFlag(Qt::TextSelectableByKeyboard));
        const auto inspected = fixture.session->InspectCrs({CrsDialect::Authority, "EPSG:6454"});
        QVERIFY(inspected.IsSuccess());
        const auto task = *inspected.GetValue();
        QTRY_VERIFY_WITH_TIMEOUT(task->GetOutcome().IsSuccess(), 5000);
        const auto metadata = task->GetOutcome().GetValue()->GetCrsMetadata();
        QVERIFY(metadata.IsSuccess());
        QVERIFY(description->toPlainText().contains(QString::fromStdString((*metadata.GetValue())->GetAreaOfUse().name)));
        QTRY_VERIFY_WITH_TIMEOUT(description->verticalScrollBar()->maximum() > 0, 5000);
        const auto text = description->toPlainText();
        QSignalSpy copyAvailable(description, &QPlainTextEdit::copyAvailable);
        description->selectAll();
        QCOMPARE(description->textCursor().selectedText().replace(QChar::ParagraphSeparator, QLatin1Char('\n')), text);
        QVERIFY(!copyAvailable.isEmpty() && copyAvailable.last()[0].toBool());
        const auto preview = static_cast<CrsAreaPreview*>(dialog.findChild<QWidget*>(QStringLiteral("crsAreaPreview")));
        const auto generation = controller.GetGeneration();
        const auto numRequests = fixture.Requests().size();
        const auto center = preview->rect().center();
        QWheelEvent zoom(center, preview->mapToGlobal(center), {}, QPoint(0, 240), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(preview, &zoom);
        QTest::mousePress(preview, Qt::LeftButton, Qt::NoModifier, center);
        QTest::mouseMove(preview, center + QPoint(20, 10));
        QTest::mouseRelease(preview, Qt::LeftButton, Qt::NoModifier, center + QPoint(20, 10));
        QCOMPARE(controller.GetGeneration(), generation);
        QCOMPARE(fixture.Requests().size(), numRequests);
        QCOMPARE(description->toPlainText(), text);
        const QString unbroken(8000, QLatin1Char('X'));
        description->setPlainText(unbroken); // 验证同一生产文本控件的无空格折行，不触碰主机剪贴板。
        description->selectAll();
        QCOMPARE(description->textCursor().selectedText(), unbroken);
        description->moveCursor(QTextCursor::End);
        description->ensureCursorVisible();
        QTRY_COMPARE_WITH_TIMEOUT(description->verticalScrollBar()->value(), description->verticalScrollBar()->maximum(), 5000);
        dialog.reject();
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void NormalViewUsesConciseLabelsWithoutDefensiveCopy()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        library.Load(directory.filePath(QStringLiteral("connections.json")));
        MapController controller(fixture.runtime, fixture.session);
        CrsSelectionDialog dialog(&controller, fixture.session, &library);
        QVERIFY(Choose(dialog, QStringLiteral("EPSG:6454")));
        const auto buttons = dialog.findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
        QTRY_VERIFY_WITH_TIMEOUT(buttons->button(QDialogButtonBox::Apply)->isEnabled(), 5000);
        for (const auto label : dialog.findChildren<QLabel*>())
        {
            QVERIFY(!label->text().contains(QStringLiteral("只读，可全选复制")));
            QVERIFY(!label->text().contains(QStringLiteral("声明范围，不是数据覆盖")));
            QVERIFY(!label->text().contains(QStringLiteral("实际变换仍检查")));
        }
        QVERIFY(dialog.findChild<QLabel*>(QStringLiteral("crsSelectionStatus"))->isHidden());
        QCOMPARE(dialog.findChild<QLabel*>(QStringLiteral("crsAppliedLabel"))->text(), QStringLiteral("当前画布：未设置"));
        dialog.reject();
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void SelectionHighlightIsContinuousAcrossColumns_data()
    {
        QTest::addColumn<QString>("styleName");
        QTest::newRow("fusion") << QStringLiteral("Fusion");
        QTest::newRow("rounded-cell-style") << QStringLiteral("RoundedCell");
        for (const auto& key : QStyleFactory::keys())
        {
            if (key.contains(QStringLiteral("windows"), Qt::CaseInsensitive))
            {
                QTest::newRow(qPrintable(key)) << key;
            }
        }
    }
    void SelectionHighlightIsContinuousAcrossColumns()
    {
        QFETCH(QString, styleName);
        const std::unique_ptr<QStyle> style(styleName == QStringLiteral("RoundedCell") ? new RoundedCellStyle() : QStyleFactory::create(styleName));
        QVERIFY(style);
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        library.Load(directory.filePath(QStringLiteral("connections.json")));
        MapController controller(fixture.runtime, fixture.session);
        CrsSelectionDialog dialog(&controller, fixture.session, &library);
        const auto table = dialog.findChild<QTableView*>(QStringLiteral("crsTable"));
        table->setStyle(style.get());
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QVERIFY(Choose(dialog, QStringLiteral("EPSG 645")));
        QTRY_VERIFY_WITH_TIMEOUT(table->model()->rowCount() > 1, 5000);
        table->setFocus();
        table->setCurrentIndex(table->model()->index(0, 0));
        QTest::keyClick(table, Qt::Key_Down);
        QCOMPARE(table->currentIndex().row(), 1);
        QCOMPARE(table->selectionModel()->selectedIndexes().size(), table->model()->columnCount());
        for (const bool focused : {true, false})
        {
            if (focused)
            {
                table->setFocus();
            }
            else
            {
                dialog.findChild<QLineEdit*>(QStringLiteral("crsSearch"))->setFocus();
            }
            QTest::qWait(20);
            const auto image = table->viewport()->grab().toImage();
            const double ratio = image.devicePixelRatio();
            const auto cell = table->visualRect(table->model()->index(1, 0));
            const int y = qRound((cell.bottom() - 2) * ratio);
            const auto fill = image.pixelColor(qRound((cell.left() + 12) * ratio), y);
            for (int column = 1; column < table->model()->columnCount(); column++)
            {
                const auto next = table->visualRect(table->model()->index(1, column));
                for (int offset = -3; offset <= 3; offset++)
                {
                    const auto sampled = image.pixelColor(qRound((next.left() + offset) * ratio), y);
                    if (sampled != fill)
                    {
                        const auto root = QFileInfo(qEnvironmentVariable("MAPWEAVER_HTTP_FIXTURE")).absoluteDir();
                        image.save(root.absoluteFilePath(QStringLiteral("../highlight-failure-%1-%2.png").arg(styleName).arg(ratio)));
                    }
                    QVERIFY2(sampled == fill, qPrintable(QStringLiteral("style=%1 focus=%2 column=%3 offset=%4 y=%5 ratio=%6 sampled=%7 expected=%8").arg(styleName).arg(focused).arg(column).arg(offset).arg(y).arg(ratio).arg(sampled.name(), fill.name())));
                }
            }
        }
        dialog.reject();
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void CatalogArrivalKeepsSelectedIdentity_data()
    {
        QTest::addColumn<bool>("filtered");
        QTest::newRow("same-name-id") << false;
        QTest::newRow("same-name-filtered") << true;
    }
    void CatalogArrivalKeepsActualSelectionAcrossMetadataFilters_data()
    {
        QTest::addColumn<QString>("filterKind");
        QTest::newRow("temporary-type") << QStringLiteral("type");
        QTest::newRow("temporary-source") << QStringLiteral("source");
        QTest::newRow("temporary-name") << QStringLiteral("name");
    }
    void CatalogArrivalKeepsActualSelectionAcrossMetadataFilters()
    {
        QFETCH(QString, filterKind);
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        QVERIFY(library.Load(directory.filePath(QStringLiteral("connections.json"))).IsSuccess());
        MapController controller(fixture.runtime, fixture.session);
        const auto original = fixture.Resolve("EPSG:3857");
        QVERIFY(original);
        QVERIFY(controller.RequestCanvasCrs(original).IsSuccess());
        QTRY_COMPARE_WITH_TIMEOUT(controller.GetCanvasCrs(), original, 5000);
        CrsSelectionDialog dialog(&controller, fixture.session, &library);
        const auto poll = dialog.findChild<QTimer*>();
        const auto table = dialog.findChild<QTableView*>(QStringLiteral("crsTable"));
        const auto proxy = static_cast<QSortFilterProxyModel*>(table->model());
        const auto model = static_cast<CrsCatalogModel*>(proxy->sourceModel());
        const auto authority = dialog.findChild<QComboBox*>(QStringLiteral("crsAuthorityFilter"));
        const auto type = dialog.findChild<QComboBox*>(QStringLiteral("crsTypeFilter"));
        const auto search = dialog.findChild<QLineEdit*>(QStringLiteral("crsSearch"));
        const auto buttons = dialog.findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
        poll->stop();
        QCOMPARE(model->GetChoice(proxy->mapToSource(table->currentIndex()))->actual, original);
        if (filterKind == QStringLiteral("type"))
        {
            type->setCurrentIndex(type->findData(static_cast<int>(CrsCatalogKind::Other)));
        }
        else if (filterKind == QStringLiteral("source"))
        {
            authority->setCurrentIndex(authority->findData(QStringLiteral("CURRENT")));
        }
        else
        {
            search->setText(QStringLiteral("当前"));
        }
        poll->stop();
        const auto previousAuthority = authority->currentData();
        const auto previousType = type->currentData();
        const auto previousSearch = search->text();
        poll->start();
        QTRY_VERIFY_WITH_TIMEOUT(authority->findData(QStringLiteral("EPSG")) >= 0, 5000);
        const auto after = model->GetChoice(proxy->mapToSource(table->currentIndex()));
        QVERIFY2(after, "Catalog metadata changes must not hide or invalidate the selected snapshot");
        QCOMPARE(after->actual, original);
        QCOMPARE(after->entry.identifier, std::string("EPSG:3857"));
        QCOMPARE(after->entry.kind, CrsCatalogKind::Projected);
        QCOMPARE(authority->currentData(), previousAuthority);
        QCOMPARE(type->currentData(), previousType);
        QCOMPARE(search->text(), previousSearch);
        QTRY_VERIFY_WITH_TIMEOUT(buttons->button(QDialogButtonBox::Apply)->isEnabled(), 5000);
        const auto generation = controller.GetGeneration();
        bool completed = false;
        bool succeeded = false;
        connect(&controller, &MapController::CanvasCrsChangeFinished, &dialog, [&](std::uint64_t, const Status& status)
                {
                    completed = true;
                    succeeded = status.IsSuccess();
                });
        buttons->button(QDialogButtonBox::Apply)->click();
        QTRY_VERIFY_WITH_TIMEOUT(completed, 5000);
        QVERIFY(succeeded);
        QCOMPARE(controller.GetCanvasCrs(), original);
        QCOMPARE(controller.GetGeneration(), generation);
        search->setText(QStringLiteral("no-coordinate-system-matches-this-query"));
        QCOMPARE(proxy->rowCount(), 0);
        QVERIFY(!buttons->button(QDialogButtonBox::Apply)->isEnabled());
        dialog.reject();
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void CatalogArrivalKeepsSelectedIdentity()
    {
        QFETCH(bool, filtered);
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        QVERIFY(library.Load(directory.filePath(QStringLiteral("connections.json"))).IsSuccess());
        const CustomCrsRecord first{QUuid(QStringLiteral("00000001-0000-4000-8000-000000000001")), QUuid::createUuid(), QStringLiteral("同名候选"), {CrsDialect::Authority, "EPSG:3857"}};
        auto second = first;
        second.id = QUuid(QStringLiteral("ffffffff-ffff-4fff-8fff-ffffffffffff"));
        second.revision = QUuid::createUuid();
        QVERIFY(library.Save({first, second}).IsSuccess());
        MapController controller(fixture.runtime, fixture.session);
        CrsSelectionDialog dialog(&controller, fixture.session, &library);
        const auto table = dialog.findChild<QTableView*>(QStringLiteral("crsTable"));
        const auto poll = dialog.findChild<QTimer*>();
        QVERIFY(poll);
        poll->stop(); // 不派发目录；真实核心工作仍运行，不注入假结果。
        if (filtered)
        {
            dialog.findChild<QLineEdit*>(QStringLiteral("crsSearch"))->setText(QStringLiteral("同名候选"));
        }
        const auto proxy = static_cast<QSortFilterProxyModel*>(table->model());
        const auto model = static_cast<CrsCatalogModel*>(proxy->sourceModel());
        QModelIndex target;
        for (int row = 0; row < proxy->rowCount(); row++)
        {
            const auto index = proxy->index(row, 0);
            const auto choice = model->GetChoice(proxy->mapToSource(index));
            if (choice && choice->custom && choice->custom->id == second.id)
            {
                target = index;
                break;
            }
        }
        QVERIFY(target.isValid());
        table->setCurrentIndex(target);
        poll->stop();
        QCOMPARE(model->GetChoice(proxy->mapToSource(table->currentIndex()))->custom->id, second.id);
        poll->start();
        const auto authority = dialog.findChild<QComboBox*>(QStringLiteral("crsAuthorityFilter"));
        QTRY_VERIFY_WITH_TIMEOUT(authority->findData(QStringLiteral("EPSG")) >= 0, 5000);
        const auto after = model->GetChoice(proxy->mapToSource(table->currentIndex()));
        QVERIFY(after && after->custom);
        QCOMPARE(after->custom->id, second.id);
        QCOMPARE(after->custom->revision, second.revision);
        if (filtered)
        {
            QCOMPARE(dialog.findChild<QLineEdit*>(QStringLiteral("crsSearch"))->text(), QStringLiteral("同名候选"));
        }
        const auto buttons = dialog.findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
        QTRY_VERIFY_WITH_TIMEOUT(buttons->button(QDialogButtonBox::Apply)->isEnabled(), 5000);
        QVERIFY(library.FindResolved(second));
        QVERIFY(!controller.GetCanvasCrs());
        dialog.reject();
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void DiskLoadedCustomReselectionKeepsActualSnapshot()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        const auto config = directory.filePath(QStringLiteral("connections.json"));
        QVERIFY(library.Load(config).IsSuccess());
        const CrsDefinition engineering{CrsDialect::Wkt, "ENGCRS[\"Stable plane\",EDATUM[\"Stable frame\"],CS[Cartesian,2],AXIS[\"east\",east,ORDER[1]],AXIS[\"north\",north,ORDER[2]],LENGTHUNIT[\"metre\",1]]"};
        const CustomCrsRecord record{QUuid(QStringLiteral("ffffffff-ffff-4fff-8fff-ffffffffffff")), QUuid::createUuid(), QStringLiteral("磁盘加载的工程参考"), engineering};
        const CustomCrsRecord other{QUuid(QStringLiteral("00000001-0000-4000-8000-000000000001")), QUuid::createUuid(), QStringLiteral("另一个磁盘条目"), {CrsDialect::Authority, "EPSG:3857"}};
        QVERIFY(library.Save({other, record}).IsSuccess());
        QVERIFY(library.Load(config).IsSuccess());
        QVERIFY(!library.FindResolved(record));
        MapController controller(fixture.runtime, fixture.session);
        controller.SetViewport(QSize(80, 60), 1.0);
        CrsSelectionDialog dialog(&controller, fixture.session, &library);
        const auto table = dialog.findChild<QTableView*>(QStringLiteral("crsTable"));
        QTRY_VERIFY_WITH_TIMEOUT(table->model()->rowCount() > 1000, 5000);
        QVERIFY(!library.FindResolved(record));
        QVERIFY(Choose(dialog, record.name));
        const auto buttons = dialog.findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
        QTRY_VERIFY_WITH_TIMEOUT(buttons->button(QDialogButtonBox::Apply)->isEnabled(), 5000);
        buttons->button(QDialogButtonBox::Apply)->click();
        QTRY_VERIFY_WITH_TIMEOUT(controller.GetCanvasCrs(), 5000);
        const auto original = controller.GetCanvasCrs();
        const auto view = controller.MakeView(original, {{10, 20, 70, 50}});
        QVERIFY(view.IsSuccess());
        QVERIFY(controller.ApplyView(*view.GetValue()).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller.IsFrameCurrent(), 5000);
        const auto generation = controller.GetGeneration();
        QVERIFY(Choose(dialog, QStringLiteral("EPSG:3857")));
        QTRY_VERIFY_WITH_TIMEOUT(dialog.findChild<QPlainTextEdit*>(QStringLiteral("crsWkt"))->toPlainText().contains(QStringLiteral("Pseudo-Mercator")), 5000);
        QVERIFY(Choose(dialog, record.name));
        QTRY_VERIFY_WITH_TIMEOUT(buttons->button(QDialogButtonBox::Apply)->isEnabled(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(dialog.findChild<QPlainTextEdit*>(QStringLiteral("crsWkt"))->toPlainText().startsWith(QStringLiteral("ENGCRS")), 5000);
        bool completed = false;
        bool succeeded = false;
        connect(&controller, &MapController::CanvasCrsChangeFinished, &dialog, [&](std::uint64_t, const Status& status)
                {
                    completed = true;
                    succeeded = status.IsSuccess();
                });
        buttons->button(QDialogButtonBox::Apply)->click();
        QTRY_VERIFY_WITH_TIMEOUT(completed, 5000);
        QVERIFY(succeeded);
        QCOMPARE(controller.GetCanvasCrs(), original);
        QCOMPARE(controller.GetGeneration(), generation);
        dialog.reject();
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void LayoutAndCaptureAtDevicePixelRatio()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        library.Load(directory.filePath(QStringLiteral("connections.json")));
        MapController controller(fixture.runtime, fixture.session);
        CrsSelectionDialog dialog(&controller, fixture.session, &library);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QVERIFY(Choose(dialog, QStringLiteral("EPSG:6454")));
        dialog.findChild<QLineEdit*>(QStringLiteral("crsSearch"))->setText(QStringLiteral("454"));
        const auto catalogTable = dialog.findChild<QTableView*>(QStringLiteral("crsTable"));
        const auto catalogProxy = static_cast<QSortFilterProxyModel*>(catalogTable->model());
        const auto catalogModel = static_cast<CrsCatalogModel*>(catalogProxy->sourceModel());
        for (int row = 0; row < catalogProxy->rowCount(); row++)
        {
            const auto index = catalogProxy->index(row, 0);
            if (catalogModel->GetChoice(catalogProxy->mapToSource(index))->entry.identifier == "EPSG:6454")
            {
                catalogTable->setCurrentIndex(index);
                break;
            }
        }
        const auto wkt = dialog.findChild<QPlainTextEdit*>(QStringLiteral("crsWkt"));
        QTRY_VERIFY_WITH_TIMEOUT(wkt->toPlainText().contains(QStringLiteral("Illinois East")), 5000);
        const auto root = QFileInfo(qEnvironmentVariable("MAPWEAVER_HTTP_FIXTURE")).absoluteDir();
        const auto screenshot = root.absoluteFilePath(QStringLiteral("../crs-polish-selector-%1-%2.png").arg(dialog.devicePixelRatioF()).arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
        QVERIFY(dialog.grab().save(screenshot));
        const auto preview = static_cast<CrsAreaPreview*>(dialog.findChild<QWidget*>(QStringLiteral("crsAreaPreview")));
        QVERIFY(preview->height() >= 150);
        const auto anchor = preview->GetMapTransform().map(QPointF(-89, 40));
        QWheelEvent zoom(anchor, preview->mapToGlobal(anchor.toPoint()), {}, QPoint(0, 720), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(preview, &zoom);
        QVERIFY(dialog.grab().save(root.absoluteFilePath(QStringLiteral("../crs-polish-zoom-%1-%2.png").arg(dialog.devicePixelRatioF()).arg(QUuid::createUuid().toString(QUuid::WithoutBraces)))));
        preview->ResetView();
        dialog.resize(780, 560);
        QTest::qWait(30);
        const auto table = dialog.findChild<QTableView*>(QStringLiteral("crsTable"));
        QVERIFY(table->width() >= 200);
        QVERIFY(wkt->width() >= 150);
        const auto description = dialog.findChild<QPlainTextEdit*>(QStringLiteral("crsAreaDescription"));
        QVERIFY(description && description->height() >= 52);
        const QRect descriptionRect(description->mapTo(&dialog, QPoint()), description->size());
        if (!dialog.rect().contains(descriptionRect))
        {
            qInfo() << "Compact selector:" << dialog.size() << "table:" << table->size() << "WKT:" << wkt->size() << "preview:" << preview->size() << "description:" << descriptionRect;
            QVERIFY(dialog.grab().save(root.absoluteFilePath(QStringLiteral("../crs-compact-layout-%1.png").arg(dialog.devicePixelRatioF()))));
        }
        QVERIFY(dialog.rect().contains(descriptionRect));
        const auto buttons = dialog.findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
        QVERIFY(dialog.rect().contains(buttons->geometry()));
        dialog.reject();
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void CatalogSearchFiltersMetadataAndCurrentIdentity()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        library.Load(directory.filePath(QStringLiteral("connections.json")));
        MapController controller(fixture.runtime, fixture.session);
        const auto crs = fixture.Resolve("EPSG:4326");
        QVERIFY(crs);
        QVERIFY(controller.RequestCanvasCrs(crs).IsSuccess());
        QTRY_COMPARE_WITH_TIMEOUT(controller.GetCanvasCrs(), crs, 5000);
        CrsSelectionDialog dialog(&controller, fixture.session, &library);
        const auto table = dialog.findChild<QTableView*>(QStringLiteral("crsTable"));
        QVERIFY(table);
        QTRY_VERIFY_WITH_TIMEOUT(table->model()->rowCount() > 1000, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(table->currentIndex().isValid(), 5000);
        const auto originalGeneration = controller.GetGeneration();
        QVERIFY(Choose(dialog, QStringLiteral("EPSG 3857")));
        const auto wkt = dialog.findChild<QPlainTextEdit*>(QStringLiteral("crsWkt"));
        QTRY_VERIFY_WITH_TIMEOUT(wkt->toPlainText().contains(QStringLiteral("Pseudo-Mercator")), 5000);
        QVERIFY(wkt->isReadOnly());
        QVERIFY(dialog.findChild<QLabel*>(QStringLiteral("crsDetails"))->text().contains(QStringLiteral("WGS 84")));
        const auto source = dialog.findChild<QComboBox*>(QStringLiteral("crsAuthorityFilter"));
        source->setCurrentIndex(source->findData(QStringLiteral("ESRI")));
        QCOMPARE(table->model()->rowCount(), 0);
        source->setCurrentIndex(0);
        QVERIFY(Choose(dialog, QStringLiteral("EPSG:2000")));
        QTRY_VERIFY_WITH_TIMEOUT(wkt->toPlainText().contains(QStringLiteral("Anguilla")), 5000);
        const auto type = dialog.findChild<QComboBox*>(QStringLiteral("crsTypeFilter"));
        type->setCurrentIndex(type->findData(0));
        QCOMPARE(table->model()->rowCount(), 0);
        type->setCurrentIndex(0);
        dialog.findChild<QPushButton*>(QStringLiteral("crsCurrent"))->click();
        QTRY_VERIFY_WITH_TIMEOUT(wkt->toPlainText().startsWith(QStringLiteral("GEOGCRS")), 5000);
        QCOMPARE(controller.GetGeneration(), originalGeneration);
        const auto buttons = dialog.findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
        QTRY_VERIFY_WITH_TIMEOUT(buttons->button(QDialogButtonBox::Apply)->isEnabled(), 5000);
        buttons->button(QDialogButtonBox::Apply)->click();
        QTRY_COMPARE_WITH_TIMEOUT(controller.GetCanvasCrs(), crs, 5000);
        dialog.reject();
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void ApplyOkCancelWaitForActualCanvasAdmission()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        library.Load(directory.filePath(QStringLiteral("connections.json")));
        MapController controller(fixture.runtime, fixture.session);
        controller.SetViewport(QSize(80, 60), 1.0);
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller.IsFrameCurrent(), 5000);
        CrsSelectionDialog dialog(&controller, fixture.session, &library);
        QVERIFY(Choose(dialog, QStringLiteral("EPSG:3857")));
        const auto buttons = dialog.findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
        QTRY_VERIFY_WITH_TIMEOUT(buttons->button(QDialogButtonBox::Ok)->isEnabled(), 5000);
        QCOMPARE(dialog.findChild<QLineEdit*>(QStringLiteral("crsSearch"))->text(), QStringLiteral("EPSG:3857"));
        QVERIFY(dialog.findChild<QPlainTextEdit*>(QStringLiteral("crsWkt"))->toPlainText().contains(QStringLiteral("Pseudo-Mercator")));
        buttons->button(QDialogButtonBox::Ok)->click();
        QVERIFY(dialog.result() != QDialog::Accepted);
        QVERIFY2(QTest::qWaitFor([&]
                                 {
                                     return dialog.result() == QDialog::Accepted;
                                 },
                                 5000),
                 dialog.findChild<QLabel*>(QStringLiteral("crsSelectionStatus"))->text().toUtf8().constData());
        QCOMPARE(controller.GetCanvasCrs()->GetDefinition().text, std::string("EPSG:3857"));
        QTRY_VERIFY_WITH_TIMEOUT(controller.IsFrameCurrent(), 5000);
        const auto applied = controller.GetCanvasCrs();
        CrsSelectionDialog canceled(&controller, fixture.session, &library);
        QVERIFY(Choose(canceled, QStringLiteral("EPSG:4326")));
        const auto cancelButtons = canceled.findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
        QTRY_VERIFY_WITH_TIMEOUT(cancelButtons->button(QDialogButtonBox::Apply)->isEnabled(), 5000);
        cancelButtons->button(QDialogButtonBox::Apply)->click();
        canceled.reject();
        QTest::qWait(150);
        QCOMPARE(controller.GetCanvasCrs(), applied);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void SavedCustomEntrySurvivesSelectorCancelAndReusesSnapshot()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        const auto config = directory.filePath(QStringLiteral("connections.json"));
        library.Load(config);
        MapController controller(fixture.runtime, fixture.session);
        const CrsDefinition definition{CrsDialect::Authority, "EPSG:3857"};
        const CustomCrsRecord record{QUuid::createUuid(), QUuid::createUuid(), QStringLiteral("已保存自定义"), definition};
        const auto crs = fixture.Resolve("EPSG:3857");
        QVERIFY(crs);
        QVERIFY(library.Save({record}).IsSuccess());
        library.RememberResolved(record, crs);
        CrsSelectionDialog first(&controller, fixture.session, &library);
        QVERIFY(Choose(first, record.name));
        const auto buttons = first.findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
        QTRY_VERIFY_WITH_TIMEOUT(buttons->button(QDialogButtonBox::Apply)->isEnabled(), 5000);
        buttons->button(QDialogButtonBox::Apply)->click();
        QTRY_COMPARE_WITH_TIMEOUT(controller.GetCanvasCrs(), crs, 5000);
        first.reject();
        CrsSelectionDialog second(&controller, fixture.session, &library);
        QVERIFY(Choose(second, record.name));
        const auto secondButtons = second.findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
        QTRY_VERIFY_WITH_TIMEOUT(secondButtons->button(QDialogButtonBox::Apply)->isEnabled(), 5000);
        secondButtons->button(QDialogButtonBox::Apply)->click();
        QTest::qWait(80);
        QCOMPARE(controller.GetCanvasCrs(), crs);
        second.reject();
        CustomCrsStore reopened;
        QVERIFY(reopened.Load(config).persisted);
        QCOMPARE(reopened.GetRecords()[0].id, record.id);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void RapidSelectionUnsupportedDimensionAndCloseAreSafe()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        library.Load(directory.filePath(QStringLiteral("connections.json")));
        const CustomCrsRecord dimensional{QUuid::createUuid(), QUuid::createUuid(), QStringLiteral("三维不可用于画布"), {CrsDialect::Authority, "EPSG:4979"}};
        QVERIFY(library.Save({dimensional}).IsSuccess());
        MapController controller(fixture.runtime, fixture.session);
        CrsSelectionDialog dialog(&controller, fixture.session, &library);
        QVERIFY(Choose(dialog, QStringLiteral("EPSG:3857")));
        QVERIFY(Choose(dialog, QStringLiteral("EPSG:4326")));
        const auto wkt = dialog.findChild<QPlainTextEdit*>(QStringLiteral("crsWkt"));
        QTRY_VERIFY_WITH_TIMEOUT(wkt->toPlainText().startsWith(QStringLiteral("GEOGCRS")), 5000);
        QVERIFY(Choose(dialog, dimensional.name));
        QTRY_VERIFY_WITH_TIMEOUT(wkt->toPlainText().contains(QStringLiteral("ellipsoidal,3")), 5000);
        const auto buttons = dialog.findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
        QVERIFY(!buttons->button(QDialogButtonBox::Apply)->isEnabled());
        QVERIFY(!dialog.findChild<QLabel*>(QStringLiteral("crsSelectionStatus"))->text().isEmpty());
        dialog.reject();
        CrsSelectionDialog early(&controller, fixture.session, &library);
        early.reject();
        QTest::qWait(100);
        QVERIFY(!controller.GetCanvasCrs());
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(CrsSelectionDialogTests)
#include "CrsSelectionDialogTests.moc"
