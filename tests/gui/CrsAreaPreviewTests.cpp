#include "HeadlessTestMain.h"
#include "CrsAreaPreview.h"
#include <QImage>
#include <QPainter>
#include <QWheelEvent>
#include <QMouseEvent>
#include <cmath>
using namespace mapweaver;
using namespace mapweaver::app;
class CrsAreaPreviewTests final : public QObject
{
    Q_OBJECT
  private slots:
    void DefaultViewCanPanAndReset()
    {
        CrsAreaPreview preview;
        preview.resize(420, 240);
        preview.SetArea({true, "Example", 110, 20, 115, 25}, QStringLiteral("Earth"));
        preview.show();
        QVERIFY(QTest::qWaitForWindowExposed(&preview));
        const auto original = preview.GetMapTransform();
        QTest::mousePress(&preview, Qt::LeftButton, Qt::NoModifier, QPoint(210, 120));
        QTest::mouseMove(&preview, QPoint(245, 140));
        QTest::mouseRelease(&preview, Qt::LeftButton, Qt::NoModifier, QPoint(245, 140));
        QVERIFY(preview.GetMapTransform() != original);
        QTest::mouseDClick(&preview, Qt::LeftButton, Qt::NoModifier, QPoint(210, 120));
        QTest::mouseRelease(&preview, Qt::LeftButton, Qt::NoModifier, QPoint(210, 120));
        QCOMPARE(preview.GetMapTransform(), original);
    }
    void ZoomAnchorLimitsResizeAndSelectionReset()
    {
        CrsAreaPreview preview;
        preview.resize(420, 240);
        const CrsAreaOfUse area{true, "Example", 110, 20, 115, 25};
        preview.SetArea(area, QStringLiteral("Earth"));
        preview.show();
        QVERIFY(QTest::qWaitForWindowExposed(&preview));
        const auto original = preview.GetMapTransform();
        const QPointF anchor(265, 120);
        const auto geographicAnchor = original.inverted().map(anchor);
        const auto wheel = [&](const int delta)
        {
            QWheelEvent event(anchor, preview.mapToGlobal(anchor.toPoint()), {}, QPoint(0, delta), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(&preview, &event);
        };
        wheel(240);
        const auto mapped = preview.GetMapTransform().map(geographicAnchor);
        QVERIFY(std::abs(mapped.x() - anchor.x()) < 1e-8);
        QVERIFY(std::abs(mapped.y() - anchor.y()) < 1e-8);
        for (int index = 0; index < 24; index++)
        {
            wheel(1200);
        }
        QVERIFY(preview.GetMapTransform().m11() <= original.m11() * 256.0);
        QTest::mousePress(&preview, Qt::LeftButton, Qt::NoModifier, QPoint(210, 120));
        QMouseEvent outside(QEvent::MouseMove, QPointF(10000, 10000), QPointF(10000, 10000), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&preview, &outside);
        const auto center = preview.GetMapTransform().inverted().map(QPointF(210, 120));
        QVERIFY(std::isfinite(center.x()) && std::isfinite(center.y()));
        QVERIFY(std::abs(center.x()) <= 180 && std::abs(center.y()) <= 90);
        QEvent lostGrab(QEvent::UngrabMouse);
        QApplication::sendEvent(&preview, &lostGrab);
        const auto stopped = preview.GetMapTransform();
        QTest::mouseMove(&preview, QPoint(260, 140));
        QCOMPARE(preview.GetMapTransform(), stopped);
        QTest::mouseRelease(&preview, Qt::LeftButton, Qt::NoModifier, QPoint(260, 140));
        preview.SetArea({true, "Another", -80, 20, -70, 30}, QStringLiteral("Earth"));
        QCOMPARE(preview.GetMapTransform(), original);
        wheel(240);
        preview.resize(520, 210);
        preview.ResetView();
        const auto reset = preview.GetMapTransform();
        QVERIFY(reset.map(QPointF(-180, 0)).x() >= 7.999);
        QVERIFY(reset.map(QPointF(180, 0)).x() <= preview.width() - 7.999);
        preview.SetArea(area, QStringLiteral("Mars"));
        const auto otherBody = preview.GetMapTransform();
        wheel(240);
        QCOMPARE(preview.GetMapTransform(), otherBody);
        preview.SetArea(area, QStringLiteral("Earth"));
        for (int index = 0; index < 24; index++)
        {
            wheel(-1200);
        }
        QCOMPARE(preview.GetMapTransform(), reset);
    }
    void WheelZoomDragAndDoubleClickRestoreView()
    {
        CrsAreaPreview preview;
        preview.resize(420, 240);
        preview.SetArea({true, "Example area", 110, 20, 115, 25}, QStringLiteral("Earth"));
        preview.show();
        QVERIFY(QTest::qWaitForWindowExposed(&preview));
        const auto original = preview.grab().toImage();
        const QPointF anchor(265, 120);
        QWheelEvent wheel(anchor, preview.mapToGlobal(anchor.toPoint()), {}, QPoint(0, 240), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&preview, &wheel);
        QVERIFY(preview.grab().toImage() != original);
        const auto zoomed = preview.grab().toImage();
        QTest::mousePress(&preview, Qt::LeftButton, Qt::NoModifier, QPoint(210, 120));
        QTest::mouseMove(&preview, QPoint(250, 145));
        QTest::mouseRelease(&preview, Qt::LeftButton, Qt::NoModifier, QPoint(250, 145));
        QVERIFY(preview.grab().toImage() != zoomed);
        QTest::mouseDClick(&preview, Qt::LeftButton, Qt::NoModifier, QPoint(210, 120));
        QTest::mouseRelease(&preview, Qt::LeftButton, Qt::NoModifier, QPoint(210, 120));
        QCOMPARE(preview.grab().toImage(), original);
        QTest::mouseMove(&preview, QPoint(280, 160));
        QCOMPARE(preview.grab().toImage(), original);
    }
    void UnknownGlobalLocalCrossingAndOtherBodies()
    {
        CrsAreaPreview preview;
        preview.resize(420, 240);
        CrsAreaOfUse area;
        preview.SetArea(area, QStringLiteral("Earth"));
        QVERIFY(preview.accessibleDescription().contains(QStringLiteral("未知")));
        area.hasBounds = true;
        area.westLongitudeDegrees = -180;
        area.eastLongitudeDegrees = 180;
        area.southLatitudeDegrees = -90;
        area.northLatitudeDegrees = 90;
        preview.SetArea(area, QStringLiteral("Earth"));
        QVERIFY(preview.accessibleDescription().contains(QStringLiteral("全球")));
        QImage world(preview.size(), QImage::Format_ARGB32_Premultiplied);
        preview.render(&world);
        area.westLongitudeDegrees = 110;
        area.eastLongitudeDegrees = 115;
        area.southLatitudeDegrees = 20;
        area.northLatitudeDegrees = 25;
        preview.SetArea(area, QStringLiteral("Earth"));
        QImage local(preview.size(), world.format());
        preview.render(&local);
        QVERIFY(local != world);
        area.westLongitudeDegrees = 170;
        area.eastLongitudeDegrees = -170;
        preview.SetArea(area, QStringLiteral("Earth"));
        QVERIFY(preview.accessibleDescription().contains(QStringLiteral("反经线")));
        preview.SetArea(area, QStringLiteral("Mars"));
        QVERIFY(preview.accessibleDescription().contains(QStringLiteral("Mars")));
        QVERIFY(preview.accessibleDescription().contains(QStringLiteral("暂无范围预览")));
        QImage mars(preview.size(), world.format());
        preview.render(&mars);
        QVERIFY(mars != world);
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(CrsAreaPreviewTests)
#include "CrsAreaPreviewTests.moc"
