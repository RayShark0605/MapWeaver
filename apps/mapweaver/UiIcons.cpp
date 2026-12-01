#include "UiIcons.h"
#include <QApplication>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <algorithm>

namespace mapweaver
{
namespace app
{
namespace
{
class WorkbenchIcon final : public QIconEngine
{
public:
    explicit WorkbenchIcon(const UiIcon symbol) : symbol(symbol)
    {
    }

    QIconEngine* clone() const override
    {
        return new WorkbenchIcon(symbol);
    }

    QPixmap scaledPixmap(const QSize& logicalSize, const QIcon::Mode mode, const QIcon::State state, const qreal ratio) override
    {
        if (logicalSize.isEmpty() || ratio <= 0.0)
        {
            return {};
        }
        QPixmap result(logicalSize * ratio);
        result.fill(Qt::transparent);
        result.setDevicePixelRatio(ratio);
        QPainter painter(&result);
        paint(&painter, QRect(QPoint(), logicalSize), mode, state);
        return result;
    }

    QPixmap pixmap(const QSize& size, const QIcon::Mode mode, const QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1.0);
    }

    void paint(QPainter* painter, const QRect& bounds, const QIcon::Mode mode, QIcon::State) override
    {
        const auto palette = QApplication::palette();
        const auto group = mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active;
        const auto ink = palette.color(group, mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::WindowText);
        const auto highlight = palette.color(group, QPalette::Highlight);
        const auto accent = mode == QIcon::Disabled || mode == QIcon::Selected ? ink : QColor((2 * highlight.red() + ink.red()) / 3, (2 * highlight.green() + ink.green()) / 3, (2 * highlight.blue() + ink.blue()) / 3);
        const auto side = std::min(bounds.width(), bounds.height());
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->translate(bounds.x() + (bounds.width() - side) * 0.5, bounds.y() + (bounds.height() - side) * 0.5);
        painter->scale(side / 24.0, side / 24.0);
        painter->setPen(QPen(ink, 1.65, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        const auto stroke = [painter](const std::initializer_list<QPointF> points)
        {
            painter->drawPolyline(points.begin(), static_cast<int>(points.size()));
        };
        const auto useAccent = [painter, &accent]
        {
            auto pen = painter->pen();
            pen.setColor(accent);
            painter->setPen(pen);
        };
        switch (symbol)
        {
        case UiIcon::Workbench:
        {
            useAccent();
            auto paper = accent;
            paper.setAlpha(24);
            painter->setBrush(paper);
            painter->drawPolygon(QPolygonF{{2, 6}, {8, 3}, {16, 6}, {22, 3}, {22, 18}, {16, 21}, {8, 18}, {2, 21}});
            stroke({{8, 3}, {8, 18}});
            stroke({{16, 6}, {16, 21}});
            QPainterPath river;
            river.moveTo(3.5, 14.5);
            river.cubicTo(7, 13, 8, 8, 11, 9);
            river.cubicTo(14.5, 9.5, 15, 15, 20.5, 10);
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(river);
            break;
        }
        case UiIcon::Connection:
        case UiIcon::Server:
            useAccent();
            painter->drawRoundedRect(QRectF(3, 4, 17, 6), 1.5, 1.5);
            stroke({{6, 7}, {8, 7}});
            if (symbol == UiIcon::Server)
            {
                painter->drawRoundedRect(QRectF(3, 13, 17, 6), 1.5, 1.5);
                stroke({{6, 16}, {8, 16}});
            }
            else
            {
                stroke({{10, 17}, {4, 17}, {4, 13}, {12, 13}});
                stroke({{17.5, 12.5}, {17.5, 21.5}});
                stroke({{13, 17}, {22, 17}});
            }
            break;
        case UiIcon::Crs:
            useAccent();
            painter->drawEllipse(QRectF(3, 3, 18, 18));
            painter->drawEllipse(QRectF(8, 3, 8, 18));
            stroke({{3, 12}, {21, 12}});
            break;
        case UiIcon::Tiles:
            useAccent();
            for (const int first : {3, 14})
            {
                for (const int second : {3, 14})
                {
                    painter->drawRoundedRect(QRectF(first, second, 7, 7), 0.8, 0.8);
                }
            }
            break;
        case UiIcon::FullExtent:
            stroke({{3, 9}, {3, 4}, {9, 4}});
            stroke({{15, 4}, {21, 4}, {21, 9}});
            stroke({{21, 15}, {21, 20}, {15, 20}});
            stroke({{9, 20}, {3, 20}, {3, 15}});
            stroke({{7, 14}, {10, 10}, {13, 12}, {17, 9}});
            break;
        case UiIcon::ZoomIn:
        case UiIcon::ZoomOut:
        case UiIcon::Search:
            painter->drawEllipse(QRectF(3, 3, 13, 13));
            stroke({{14.5, 14.5}, {21, 21}});
            if (symbol != UiIcon::Search)
            {
                stroke({{6.5, 9.5}, {12.5, 9.5}});
            }
            if (symbol == UiIcon::ZoomIn)
            {
                stroke({{9.5, 6.5}, {9.5, 12.5}});
            }
            break;
        case UiIcon::Pan:
        {
            QPainterPath hand;
            hand.moveTo(7.5, 14);
            hand.lineTo(7.5, 6);
            hand.cubicTo(7.5, 3.6, 10.5, 3.6, 10.5, 6);
            hand.lineTo(10.5, 11);
            hand.lineTo(10.5, 3.8);
            hand.cubicTo(10.5, 1.5, 13.5, 1.5, 13.5, 3.8);
            hand.lineTo(13.5, 11);
            hand.lineTo(13.5, 5);
            hand.cubicTo(13.5, 2.8, 16.5, 2.8, 16.5, 5);
            hand.lineTo(16.5, 12);
            hand.lineTo(16.5, 8);
            hand.cubicTo(16.5, 6, 19.5, 6, 19.5, 8);
            hand.lineTo(19.5, 15);
            hand.quadTo(19.5, 18, 17, 21);
            hand.lineTo(10, 21);
            hand.lineTo(4, 13);
            hand.quadTo(2.8, 10.3, 5.4, 11);
            hand.closeSubpath();
            painter->drawPath(hand);
            break;
        }
        case UiIcon::PreviousView:
        case UiIcon::NextView:
        case UiIcon::Up:
        case UiIcon::Down:
            painter->translate(12, 12);
            painter->rotate(symbol == UiIcon::PreviousView ? 0 : symbol == UiIcon::NextView ? 180 : symbol == UiIcon::Up ? 90 : -90);
            stroke({{7, 0}, {-7, 0}, {-1, -6}});
            stroke({{-7, 0}, {-1, 6}});
            break;
        case UiIcon::Refresh:
            painter->drawArc(QRectF(4, 4, 16, 16), 37 * 16, 285 * 16);
            stroke({{19.5, 4}, {19.5, 9}, {14.5, 9}});
            break;
        case UiIcon::Cancel:
            painter->drawRoundedRect(QRectF(5, 5, 14, 14), 2, 2);
            break;
        case UiIcon::Close:
        case UiIcon::Remove:
            stroke({{6, 6}, {18, 18}});
            stroke({{18, 6}, {6, 18}});
            break;
        case UiIcon::Folder:
            stroke({{2.5, 19}, {2.5, 5}, {9, 5}, {11, 8}, {21, 8}, {21, 19}, {2.5, 19}});
            break;
        case UiIcon::Raster:
        case UiIcon::AddLayer:
            useAccent();
            painter->drawRoundedRect(QRectF(2.5, 4, 18, 15), 1.6, 1.6);
            stroke({{4, 16}, {9, 10.5}, {13.5, 15}, {17, 11}, {19.5, 13}});
            painter->drawPoint(QPointF(15, 8));
            if (symbol == UiIcon::AddLayer)
            {
                stroke({{18, 17}, {18, 22}});
                stroke({{15.5, 19.5}, {20.5, 19.5}});
            }
            break;
        case UiIcon::Edit:
            stroke({{4, 20}, {5.5, 14}, {16, 3.5}, {20.5, 8}, {10, 18.5}, {4, 20}});
            stroke({{14, 6}, {18, 10}});
            break;
        case UiIcon::Save:
            stroke({{4, 3}, {17, 3}, {21, 7}, {21, 21}, {4, 21}, {4, 3}});
            painter->drawRect(QRectF(8, 3, 7, 5));
            painter->drawRect(QRectF(8, 13, 9, 8));
            break;
        case UiIcon::Options:
            stroke({{3, 7}, {21, 7}});
            stroke({{3, 17}, {21, 17}});
            painter->setBrush(palette.color(group, QPalette::Window));
            painter->drawEllipse(QPointF(8, 7), 2.6, 2.6);
            painter->drawEllipse(QPointF(16, 17), 2.6, 2.6);
            break;
        case UiIcon::Collapse:
            stroke({{6, 8}, {12, 3}, {18, 8}});
            stroke({{5, 12}, {19, 12}});
            stroke({{6, 16}, {12, 21}, {18, 16}});
            break;
        case UiIcon::More:
            painter->setBrush(ink);
            painter->setPen(Qt::NoPen);
            for (const int center : {5, 12, 19})
            {
                painter->drawEllipse(QPointF(center, 12), 1.5, 1.5);
            }
            break;
        case UiIcon::Plus:
            stroke({{4, 12}, {20, 12}});
            stroke({{12, 4}, {12, 20}});
            break;
        case UiIcon::Information:
            painter->drawEllipse(QRectF(3, 3, 18, 18));
            stroke({{12, 11}, {12, 17}});
            painter->drawPoint(QPointF(12, 7.5));
            break;
        }
        painter->restore();
    }

private:
    const UiIcon symbol;
};
}

QIcon GetUiIcon(const UiIcon icon)
{
    return QIcon(new WorkbenchIcon(icon));
}
}
}
