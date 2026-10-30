#include "CrsAreaPreview.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QResizeEvent>
#include <algorithm>
#include <cmath>

static void InitializeCrsResources()
{
    Q_INIT_RESOURCE(crs_preview_resources);
}
namespace mapweaver
{
namespace app
{
namespace
{
const QPainterPath& LandOutline()
{
    static const QPainterPath outline = []
    {
        InitializeCrsResources();
        QPainterPath path;
        path.setFillRule(Qt::OddEvenFill);
        QFile file(QStringLiteral(":/mapweaver/crs/land.json"));
        if (!file.open(QIODevice::ReadOnly))
        {
            return path;
        }
        const auto rings = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("rings")).toArray();
        for (const auto& ring : rings)
        {
            bool first = true;
            for (const auto& point : ring.toArray())
            {
                const auto coordinates = point.toArray();
                if (coordinates.size() != 2)
                {
                    continue;
                }
                const QPointF position(coordinates[0].toDouble(), coordinates[1].toDouble());
                if (first)
                {
                    path.moveTo(position);
                    first = false;
                }
                else
                {
                    path.lineTo(position);
                }
            }
            path.closeSubpath();
        }
        return path;
    }();
    return outline;
}
}
CrsAreaPreview::CrsAreaPreview(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("crsAreaPreview"));
    setMinimumSize(230, 110);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    SetArea({}, {});
}
void CrsAreaPreview::SetArea(const CrsAreaOfUse& inputArea, const QString& inputBody)
{
    area = inputArea;
    celestialBody = inputBody;
    validArea = area.hasBounds && std::isfinite(area.westLongitudeDegrees) && std::isfinite(area.eastLongitudeDegrees) && std::isfinite(area.southLatitudeDegrees) && std::isfinite(area.northLatitudeDegrees) && area.westLongitudeDegrees >= -180 && area.westLongitudeDegrees <= 180 && area.eastLongitudeDegrees >= -180 && area.eastLongitudeDegrees <= 180 && area.southLatitudeDegrees >= -90 && area.northLatitudeDegrees <= 90 && area.southLatitudeDegrees < area.northLatitudeDegrees;
    if (celestialBody.compare(QStringLiteral("Earth"), Qt::CaseInsensitive) != 0)
    {
        notice = celestialBody.isEmpty() ? QStringLiteral("无地理适用范围") : QStringLiteral("天体：%1；暂无范围预览").arg(celestialBody);
    }
    else if (!validArea)
    {
        notice = QStringLiteral("适用范围未知");
    }
    else
    {
        notice = area.westLongitudeDegrees == -180 && area.eastLongitudeDegrees == 180 && area.southLatitudeDegrees == -90 && area.northLatitudeDegrees == 90 ? QStringLiteral("全球") : QString::fromStdString(area.name);
        if (area.westLongitudeDegrees > area.eastLongitudeDegrees)
        {
            notice += QStringLiteral("（跨反经线）");
        }
        notice += QStringLiteral("  [%1, %2] — [%3, %4] 度").arg(area.westLongitudeDegrees, 0, 'g', 9).arg(area.southLatitudeDegrees, 0, 'g', 9).arg(area.eastLongitudeDegrees, 0, 'g', 9).arg(area.northLatitudeDegrees, 0, 'g', 9);
    }
    setAccessibleName(QStringLiteral("坐标系声明适用范围预览"));
    setAccessibleDescription(notice);
    setToolTip(IsEarth() ? QStringLiteral("滚轮缩放 · 左键拖动 · 双击复位") : notice);
    ResetView();
}
const QString& CrsAreaPreview::GetDescription() const noexcept
{
    return notice;
}
bool CrsAreaPreview::IsEarth() const
{
    return celestialBody.compare(QStringLiteral("Earth"), Qt::CaseInsensitive) == 0;
}
QRectF CrsAreaPreview::GetMapRect() const
{
    return QRectF(rect()).adjusted(8, 8, -8, -8);
}
QTransform CrsAreaPreview::GetMapTransform() const
{
    const auto available = GetMapRect();
    if (available.isEmpty())
    {
        return {};
    }
    const double scale = std::min(available.width() / 360.0, available.height() / 180.0) * zoomFactor;
    return QTransform(scale, 0, 0, -scale, available.center().x() - center.x() * scale, available.center().y() + center.y() * scale);
}
void CrsAreaPreview::EndDrag()
{
    dragging = false;
    setCursor(IsEarth() ? Qt::OpenHandCursor : Qt::ArrowCursor);
}
void CrsAreaPreview::ResetView()
{
    zoomFactor = 1.0;
    center = {};
    EndDrag();
    update();
}
void CrsAreaPreview::ConstrainCenter()
{
    // 中心始终留在世界范围内，原始缩放也允许拖动，不把拖拽限制成“先放大才能用”。
    if (!std::isfinite(center.x()) || !std::isfinite(center.y()))
    {
        center = {};
        return;
    }
    center.setX(std::clamp(center.x(), -180.0, 180.0));
    center.setY(std::clamp(center.y(), -90.0, 90.0));
}
void CrsAreaPreview::wheelEvent(QWheelEvent* event)
{
    if (!IsEarth() || dragging || !GetMapRect().contains(event->position()))
    {
        event->ignore();
        return;
    }
    const int delta = event->angleDelta().y() ? event->angleDelta().y() : event->pixelDelta().y();
    if (!delta)
    {
        event->ignore();
        return;
    }
    const auto anchor = GetMapTransform().inverted().map(event->position());
    const double nextZoom = std::clamp(zoomFactor * std::pow(2.0, std::clamp(delta, -1200, 1200) / 240.0), 1.0, 256.0);
    zoomFactor = nextZoom;
    const double scale = GetMapTransform().m11();
    if (scale <= 0 || !std::isfinite(scale))
    {
        event->ignore();
        return;
    }
    const auto offset = event->position() - GetMapRect().center();
    center = anchor + QPointF(-offset.x() / scale, offset.y() / scale);
    ConstrainCenter();
    update();
    event->accept();
}
void CrsAreaPreview::mousePressEvent(QMouseEvent* event)
{
    if (IsEarth() && event->button() == Qt::LeftButton && GetMapRect().contains(event->position()))
    {
        dragging = true;
        pressPosition = event->position();
        pressCenter = center;
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}
void CrsAreaPreview::PanTo(const QPointF& position)
{
    const double scale = GetMapTransform().m11();
    if (scale <= 0 || !std::isfinite(scale))
    {
        return;
    }
    const auto offset = position - pressPosition;
    center = pressCenter + QPointF(-offset.x() / scale, offset.y() / scale);
    ConstrainCenter();
    update();
}
void CrsAreaPreview::mouseMoveEvent(QMouseEvent* event)
{
    if (dragging)
    {
        PanTo(event->position());
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}
void CrsAreaPreview::mouseReleaseEvent(QMouseEvent* event)
{
    if (dragging && event->button() == Qt::LeftButton)
    {
        PanTo(event->position());
        EndDrag();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}
void CrsAreaPreview::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (IsEarth() && event->button() == Qt::LeftButton && GetMapRect().contains(event->position()))
    {
        ResetView();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}
void CrsAreaPreview::resizeEvent(QResizeEvent* event)
{
    EndDrag();
    ConstrainCenter();
    QWidget::resizeEvent(event);
}
bool CrsAreaPreview::event(QEvent* event)
{
    if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::WindowDeactivate || event->type() == QEvent::Hide)
    {
        EndDrag();
    }
    return QWidget::event(event);
}
void CrsAreaPreview::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), palette().base());
    painter.setPen(palette().text().color());
    const auto available = GetMapRect();
    if (celestialBody.compare(QStringLiteral("Earth"), Qt::CaseInsensitive) != 0)
    {
        painter.drawText(available, Qt::AlignCenter | Qt::TextWordWrap, QStringLiteral("暂无范围预览"));
        return;
    }
    const auto transform = GetMapTransform();
    const auto world = transform.mapRect(QRectF(-180, -90, 360, 180));
    const bool dark = palette().base().color().lightness() < 128;
    painter.save();
    painter.setClipRect(available);
    painter.fillRect(world, dark ? QColor(40, 59, 71) : QColor(221, 237, 247));
    painter.setPen(Qt::NoPen);
    painter.setBrush(dark ? QColor(72, 93, 76) : QColor(174, 190, 159));
    painter.drawPath(transform.map(LandOutline()));
    painter.setPen(QPen(palette().mid().color(), 0.5));
    for (int longitude = -120; longitude <= 120; longitude += 60)
    {
        const double x = transform.map(QPointF(longitude, 0)).x();
        painter.drawLine(QPointF(x, world.top()), QPointF(x, world.bottom()));
    }
    for (int latitude = -60; latitude <= 60; latitude += 30)
    {
        const double y = transform.map(QPointF(0, latitude)).y();
        painter.drawLine(QPointF(world.left(), y), QPointF(world.right(), y));
    }
    if (validArea)
    {
        auto fill = palette().highlight().color();
        fill.setAlpha(65);
        painter.setBrush(fill);
        painter.setPen(QPen(palette().highlight().color(), 2));
        const auto drawPart = [&](const double west, const double east)
        {
            const auto bounds = transform.mapRect(QRectF(west, area.southLatitudeDegrees, east - west, area.northLatitudeDegrees - area.southLatitudeDegrees));
            painter.drawRect(bounds);
            if (bounds.width() < 4 || bounds.height() < 4)
            {
                painter.drawLine(bounds.center() - QPointF(4, 0), bounds.center() + QPointF(4, 0));
                painter.drawLine(bounds.center() - QPointF(0, 4), bounds.center() + QPointF(0, 4));
            }
        };
        if (area.westLongitudeDegrees > area.eastLongitudeDegrees)
        {
            drawPart(area.westLongitudeDegrees, 180);
            drawPart(-180, area.eastLongitudeDegrees);
        }
        else
        {
            drawPart(area.westLongitudeDegrees, area.eastLongitudeDegrees);
        }
    }
    painter.setPen(palette().mid().color());
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(world);
    painter.restore();
}
}
}
