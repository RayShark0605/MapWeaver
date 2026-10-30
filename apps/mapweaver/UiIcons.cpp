#include "UiIcons.h"
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

namespace mapweaver
{
namespace app
{
QIcon GetUiIcon(const UiIcon icon)
{
    QIcon result;
    for (const int size : {16, 20, 24, 32, 48, 64})
    {
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(size / 24.0, size / 24.0);
        const QColor ink(65, 80, 94);
        const QColor blue(48, 125, 179);
        const QColor green(72, 151, 80);
        painter.setPen(QPen(ink, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const auto line = [&](const double firstX, const double firstY, const double secondX, const double secondY)
        {
            painter.drawLine(QPointF(firstX, firstY), QPointF(secondX, secondY));
        };
        if (icon == UiIcon::Connection || icon == UiIcon::Crs || icon == UiIcon::FullExtent)
        {
            painter.setPen(QPen(blue, 1.5));
            painter.setBrush(QColor(224, 241, 248));
            painter.drawEllipse(QRectF(3, 3, 18, 18));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(QRectF(8, 3, 8, 18));
            line(3, 12, 21, 12);
            painter.drawArc(QRectF(3, 5, 18, 9), 180 * 16, 180 * 16);
            if (icon == UiIcon::Connection)
            {
                painter.setPen(QPen(green, 2.5));
                line(17, 16, 17, 23);
                line(13.5, 19.5, 20.5, 19.5);
            }
        }
        else if (icon == UiIcon::ZoomIn || icon == UiIcon::ZoomOut)
        {
            painter.setBrush(QColor(235, 247, 252));
            painter.drawEllipse(QRectF(3, 3, 12, 12));
            painter.setPen(QPen(ink, 3, Qt::SolidLine, Qt::RoundCap));
            line(14, 14, 21, 21);
            painter.setPen(QPen(blue, 1.8, Qt::SolidLine, Qt::RoundCap));
            line(6, 9, 12, 9);
            if (icon == UiIcon::ZoomIn)
            {
                line(9, 6, 9, 12);
            }
        }
        else if (icon == UiIcon::Pan)
        {
            QPainterPath hand;
            hand.moveTo(7, 12);
            hand.lineTo(7, 5);
            hand.cubicTo(7, 3, 10, 3, 10, 5);
            hand.lineTo(10, 11);
            hand.lineTo(10, 3.5);
            hand.cubicTo(10, 1.5, 13, 1.5, 13, 3.5);
            hand.lineTo(13, 11);
            hand.lineTo(13, 5);
            hand.cubicTo(13, 3, 16, 3, 16, 5);
            hand.lineTo(16, 12);
            hand.lineTo(16, 8);
            hand.cubicTo(16, 6, 19, 6, 19, 8);
            hand.lineTo(19, 16);
            hand.lineTo(16, 22);
            hand.lineTo(9, 22);
            hand.lineTo(3, 15);
            hand.cubicTo(1, 12, 3, 10, 5, 12);
            hand.lineTo(7, 14);
            painter.setBrush(QColor(250, 249, 238));
            painter.drawPath(hand);
        }
        else if (icon == UiIcon::Folder)
        {
            painter.setBrush(QColor(245, 205, 91));
            painter.drawPolygon(QPolygonF{QPointF(2, 6), QPointF(10, 6), QPointF(12, 9), QPointF(22, 9), QPointF(20, 21), QPointF(2, 21)});
        }
        else if (icon == UiIcon::Raster || icon == UiIcon::AddLayer)
        {
            painter.setBrush(QColor(210, 231, 241));
            painter.drawRoundedRect(QRectF(3, 4, 18, 15), 1, 1);
            painter.setPen(Qt::NoPen);
            painter.setBrush(green);
            painter.drawPolygon(QPolygonF{QPointF(4, 18), QPointF(10, 9), QPointF(15, 15), QPointF(18, 11), QPointF(20, 18)});
            painter.setBrush(QColor(240, 189, 73));
            painter.drawEllipse(QRectF(15, 6, 3, 3));
            if (icon == UiIcon::AddLayer)
            {
                painter.setPen(QPen(blue, 2.6));
                line(17, 16, 17, 23);
                line(13.5, 19.5, 20.5, 19.5);
            }
        }
        else if (icon == UiIcon::Refresh)
        {
            painter.setPen(QPen(blue, 2.5, Qt::SolidLine, Qt::RoundCap));
            painter.drawArc(QRectF(4, 4, 16, 16), 35 * 16, 285 * 16);
            painter.setBrush(blue);
            painter.drawPolygon(QPolygonF{QPointF(21, 3), QPointF(21, 10), QPointF(15, 7)});
        }
        else if (icon == UiIcon::Save)
        {
            painter.setBrush(blue);
            painter.drawRoundedRect(QRectF(3, 3, 18, 18), 1, 1);
            painter.setBrush(QColor(246, 249, 252));
            painter.drawRect(QRectF(7, 3, 10, 6));
            painter.drawRect(QRectF(7, 14, 10, 7));
        }
        else if (icon == UiIcon::Cancel || icon == UiIcon::Remove)
        {
            painter.setPen(QPen(QColor(190, 65, 62), 2.7, Qt::SolidLine, Qt::RoundCap));
            if (icon == UiIcon::Cancel)
            {
                painter.setBrush(QColor(210, 85, 79));
                painter.drawRoundedRect(QRectF(5, 5, 14, 14), 1, 1);
            }
            else
            {
                line(6, 6, 18, 18);
                line(6, 18, 18, 6);
            }
        }
        else if (icon == UiIcon::Edit)
        {
            painter.setBrush(QColor(249, 205, 87));
            painter.drawPolygon(QPolygonF{QPointF(4, 20), QPointF(6, 13), QPointF(17, 2), QPointF(22, 7), QPointF(11, 18)});
            line(6, 13, 11, 18);
        }
        else if (icon == UiIcon::Up || icon == UiIcon::Down)
        {
            painter.setPen(QPen(blue, 2.5));
            const double sign = icon == UiIcon::Up ? 1.0 : -1.0;
            line(12, 12 - 7 * sign, 12, 12 + 7 * sign);
            line(6, 12 - sign, 12, 12 - 7 * sign);
            line(18, 12 - sign, 12, 12 - 7 * sign);
        }
        else
        {
            painter.setBrush(QColor(234, 241, 246));
            painter.drawEllipse(QRectF(3, 3, 18, 18));
            painter.setPen(QPen(blue, 2.2));
            line(12, 11, 12, 18);
            painter.drawPoint(QPointF(12, 7));
        }
        painter.end();
        result.addPixmap(pixmap);
    }
    return result;
}
}
}
