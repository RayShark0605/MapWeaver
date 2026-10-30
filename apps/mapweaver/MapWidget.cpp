#include "MapWidget.h"
#include "MapController.h"
#include "ServiceBrowserModel.h"
#include "ViewGeometry.h"
#include <QColorSpace>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QResizeEvent>
#include <QShowEvent>
#include <QWheelEvent>
#include <cmath>
#include <limits>

namespace mapweaver
{
namespace app
{
namespace
{
Status WidgetError(const StatusCode code, const char* diagnostic)
{
    return Status::Error(code, OperationStage::Validation, diagnostic);
}
QSize WidgetPhysicalSize(const QWidget& widget)
{
    return QSize(static_cast<int>(std::floor(widget.width() * widget.devicePixelRatioF() + 0.5)), static_cast<int>(std::floor(widget.height() * widget.devicePixelRatioF() + 0.5)));
}
QPointF CenteredOrigin(const QSize& viewport, const std::uint32_t width, const std::uint32_t height)
{
    return QPointF(std::floor((viewport.width() - static_cast<double>(width)) / 2.0), std::floor((viewport.height() - static_cast<double>(height)) / 2.0));
}
void ReleaseFrame(void* context)
{
    delete static_cast<std::shared_ptr<const FrameSnapshot>*>(context);
}
bool FiniteTransform(const QTransform& transform)
{
    return std::isfinite(transform.m11()) && std::isfinite(transform.m12()) && std::isfinite(transform.m21()) && std::isfinite(transform.m22()) && std::isfinite(transform.dx()) && std::isfinite(transform.dy());
}
bool InsideWidget(const QWidget& widget, const QPointF& point)
{
    return point.x() >= 0.0 && point.y() >= 0.0 && point.x() < widget.width() && point.y() < widget.height();
}
} // namespace
struct MapWidget::Private
{
    QPointer<MapController> controller;
    QPointer<ServiceBrowserModel> browser;
    std::shared_ptr<const FrameSnapshot> frame;
    QImage image;
    QString imageDiagnostic;
    bool dragging = false;
    bool dragMoved = false;
    bool zoomGesture = false;
    Qt::MouseButton dragButton = Qt::NoButton;
    MapNavigationTool tool = MapNavigationTool::Pan;
    QPointF currentPosition;
    QPointF pressPosition;
    ViewSpec pressView;
    double pressDevicePixelRatio = 1.0;
    std::function<Status(const WmsLayerSelection&)> addHandler;
};
MapWidget::MapWidget(MapController* controller, ServiceBrowserModel* browser, QWidget* parent)
    : QWidget(parent), state(new Private())
{
    state->controller = controller;
    state->browser = browser;
    setObjectName(QStringLiteral("mapArea"));
    setAcceptDrops(true);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setCursor(Qt::OpenHandCursor);
    if (controller)
    {
        connect(controller, &MapController::StateChanged, this, [this]
                {
                    SynchronizeFrame();
                    update();
                });
        connect(controller, &MapController::NavigationCanceled, this, [this]
                {
                    state->dragging = false;
                    state->dragButton = Qt::NoButton;
                    UpdateCursor();
                    update();
                });
    }
}
MapWidget::~MapWidget() = default;
void MapWidget::SynchronizeFrame()
{
    const auto frame = state->controller ? state->controller->GetFrame() : nullptr;
    if (frame == state->frame)
    {
        return;
    }
    state->image = QImage();
    state->frame = frame;
    state->imageDiagnostic.clear();
    if (!frame || frame->GetMetadata().completeness == FrameCompleteness::Empty)
    {
        return;
    }
    const auto pixels = frame->GetWhiteBackgroundPixels();
    if (!pixels.IsSuccess())
    {
        state->imageDiagnostic = QStringLiteral("核心未提供合法白底呈现平面；不以透明输出临时混白。");
        return;
    }
    const auto& view = *pixels.GetValue();
    if (!view.data || view.format != PixelFormat::Rgba8Srgb || !view.width || !view.height || view.width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) || view.height > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) || view.rowStride > static_cast<std::size_t>(std::numeric_limits<qsizetype>::max()) || view.rowStride < static_cast<std::uint64_t>(view.width) * 4 || view.height > view.numBytes / view.rowStride)
    {
        state->imageDiagnostic = QStringLiteral("核心呈现平面的尺寸或步长无效。");
        return;
    }
    auto owner = std::make_unique<std::shared_ptr<const FrameSnapshot>>(frame);
    QImage image(static_cast<const uchar*>(view.data), static_cast<int>(view.width), static_cast<int>(view.height), static_cast<qsizetype>(view.rowStride), QImage::Format_RGBA8888, &ReleaseFrame, owner.get());
    if (image.isNull())
    {
        state->imageDiagnostic = QStringLiteral("无法建立地图呈现图像。");
        return;
    }
    owner.release();
    image.setColorSpace(QColorSpace::SRgb);
    state->image = std::move(image);
}
MapPresentation MapWidget::GetPresentation() const
{
    MapPresentation presentation;
    presentation.image = state->image;
    presentation.isCurrent = state->controller && state->controller->IsFrameCurrent();
    presentation.isDragging = state->dragging;
    if (presentation.image.isNull() || !state->frame)
    {
        return presentation;
    }
    const auto targetView = state->controller ? state->controller->GetTargetView() : nullptr;
    if (targetView && state->frame->GetMetadata().view.crs != targetView->crs)
    {
        presentation.image = QImage(); // 不把另一坐标平面的旧图放在新坐标标尺下。
        return presentation;
    }
    const auto viewport = WidgetPhysicalSize(*this);
    const auto centered = CenteredOrigin(viewport, static_cast<std::uint32_t>(state->image.width()), static_cast<std::uint32_t>(state->image.height()));
    presentation.imageToPhysical = QTransform::fromTranslate(centered.x(), centered.y());
    if (!state->controller || !state->controller->CanPreviewFrame() || presentation.isCurrent)
    {
        return presentation;
    }
    const auto target = state->controller->GetTargetView();
    if (!target)
    {
        return presentation;
    }
    const auto& input = state->frame->GetMetadata().view.grid.transform;
    const auto& output = target->grid.transform;
    const auto determinant = output[1] * output[5] - output[2] * output[4];
    if (!std::isfinite(determinant) || determinant == 0.0)
    {
        return presentation;
    }
    const auto targetOrigin = CenteredOrigin(viewport, target->grid.numColumns, target->grid.numRows);
    const auto offsetX = input[0] - output[0];
    const auto offsetY = input[3] - output[3];
    const QTransform transform((input[1] * output[5] - input[4] * output[2]) / determinant, (output[1] * input[4] - output[4] * input[1]) / determinant, (input[2] * output[5] - input[5] * output[2]) / determinant, (output[1] * input[5] - output[4] * input[2]) / determinant, (offsetX * output[5] - offsetY * output[2]) / determinant + targetOrigin.x(), (output[1] * offsetY - output[4] * offsetX) / determinant + targetOrigin.y());
    if (FiniteTransform(transform))
    {
        presentation.imageToPhysical = transform;
        presentation.isNavigationPreview = true;
    }
    return presentation;
}
void MapWidget::paintEvent(QPaintEvent*)
{
    SynchronizeFrame();
    QPainter painter(this);
    painter.fillRect(rect(), palette().base());
    const auto presentation = GetPresentation();
    if (!presentation.image.isNull())
    {
        const auto ratio = devicePixelRatioF();
        const auto& transform = presentation.imageToPhysical;
        const QTransform logical(transform.m11() / ratio, transform.m12() / ratio, transform.m21() / ratio, transform.m22() / ratio, transform.dx() / ratio, transform.dy() / ratio);
        painter.save();
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
        painter.setWorldTransform(logical);
        painter.drawImage(QPointF(0.0, 0.0), presentation.image);
        painter.restore();
    }
    if (!state->imageDiagnostic.isEmpty())
    {
        painter.setPen(palette().text().color());
        painter.drawText(rect().adjusted(12, 12, -12, -12), Qt::AlignTop | Qt::TextWordWrap, state->imageDiagnostic);
    }
    if (presentation.image.isNull() && state->controller && !state->controller->GetTargetView())
    {
        painter.setPen(palette().placeholderText().color());
        painter.drawText(rect().adjusted(12, 12, -12, -12), Qt::AlignCenter | Qt::TextWordWrap, QStringLiteral("在浏览器中连接服务，然后双击图层或将图层拖到这里"));
    }
    if (state->dragging && state->zoomGesture)
    {
        painter.setPen(QPen(QColor(47, 118, 171), 1, Qt::DashLine));
        painter.setBrush(QColor(70, 140, 190, 35));
        painter.drawRect(QRectF(state->pressPosition, state->currentPosition).normalized().intersected(GetTargetRect()));
    }
}
void MapWidget::UpdateViewport()
{
    if (state->controller)
    {
        state->controller->SetViewport(size(), devicePixelRatioF());
    }
}
bool MapWidget::event(QEvent* event)
{
    const auto type = event->type();
    const auto handled = QWidget::event(event);
    if (type == QEvent::DevicePixelRatioChange)
    {
        UpdateViewport();
    }
    if (type == QEvent::Leave)
    {
        emit PointerPositionChanged({}, false);
    }
    return handled;
}
void MapWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    UpdateViewport();
}
void MapWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    UpdateViewport();
}
QRectF MapWidget::GetTargetRect() const
{
    const auto target = state->controller ? state->controller->GetTargetView() : nullptr;
    if (!target || !state->controller->CanNavigate())
    {
        return {};
    }
    const auto origin = CenteredOrigin(WidgetPhysicalSize(*this), target->grid.numColumns, target->grid.numRows);
    const auto ratio = devicePixelRatioF();
    return QRectF(origin / ratio, QSizeF(target->grid.numColumns / ratio, target->grid.numRows / ratio));
}
void MapWidget::mousePressEvent(QMouseEvent* event)
{
    if ((event->button() != Qt::LeftButton && event->button() != Qt::MiddleButton) || !state->controller || !InsideWidget(*this, event->position()) || !GetTargetRect().contains(event->position()) || state->controller->GetWorkState() == MapWorkState::Closing)
    {
        event->ignore();
        return;
    }
    state->controller->BeginNavigationGesture();
    state->pressView = *state->controller->GetTargetView();
    state->pressPosition = event->position();
    state->pressDevicePixelRatio = devicePixelRatioF();
    state->dragging = true;
    state->dragMoved = false;
    state->currentPosition = event->position();
    state->dragButton = event->button();
    state->zoomGesture = event->button() == Qt::LeftButton && state->tool != MapNavigationTool::Pan;
    setCursor(state->zoomGesture ? Qt::CrossCursor : Qt::ClosedHandCursor);
    event->accept();
}
void MapWidget::UpdatePan(const QPointF& logicalPosition)
{
    if (!state->dragging || !state->controller)
    {
        return;
    }
    const auto distance = (logicalPosition - state->pressPosition) * state->pressDevicePixelRatio;
    if (distance.isNull() && !state->dragMoved)
    {
        return;
    }
    state->dragMoved = true;
    auto view = state->pressView;
    view.grid.transform[0] -= distance.x() * view.grid.transform[1] + distance.y() * view.grid.transform[2];
    view.grid.transform[3] -= distance.x() * view.grid.transform[4] + distance.y() * view.grid.transform[5];
    detail::MakeGridExpressible(view.grid);
    state->controller->PreviewNavigation(view);
}
void MapWidget::mouseMoveEvent(QMouseEvent* event)
{
    const auto target = state->controller ? state->controller->GetTargetView() : nullptr;
    const auto rectangle = GetTargetRect();
    if (target && rectangle.contains(event->position()))
    {
        const auto point = (event->position() - rectangle.topLeft()) * devicePixelRatioF();
        const auto& grid = target->grid.transform;
        const QPointF coordinates(grid[0] + point.x() * grid[1] + point.y() * grid[2], grid[3] + point.x() * grid[4] + point.y() * grid[5]);
        emit PointerPositionChanged(coordinates, std::isfinite(coordinates.x()) && std::isfinite(coordinates.y()));
    }
    else
    {
        emit PointerPositionChanged({}, false);
    }
    if (!state->dragging || !event->buttons().testFlag(state->dragButton))
    {
        event->ignore();
        return;
    }
    if (state->zoomGesture)
    {
        state->currentPosition = event->position();
        update();
    }
    else
    {
        UpdatePan(event->position());
    }
    event->accept();
}
void MapWidget::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != state->dragButton || !state->dragging || !state->controller)
    {
        event->ignore();
        return;
    }
    if (state->zoomGesture)
    {
        const auto targetRect = GetTargetRect();
        const auto rectangle = QRectF(state->pressPosition, event->position()).normalized().intersected(targetRect);
        state->dragging = false;
        if (rectangle.width() >= 5.0 && rectangle.height() >= 5.0)
        {
            auto view = state->pressView;
            const auto point = (rectangle.center() - targetRect.topLeft()) * state->pressDevicePixelRatio;
            const auto centerX = view.grid.transform[0] + point.x() * view.grid.transform[1] + point.y() * view.grid.transform[2];
            const auto centerY = view.grid.transform[3] + point.x() * view.grid.transform[4] + point.y() * view.grid.transform[5];
            const auto boxFactor = std::max(rectangle.width() / targetRect.width(), rectangle.height() / targetRect.height());
            const auto factor = state->tool == MapNavigationTool::ZoomOut ? 1.0 / boxFactor : boxFactor;
            for (const auto index : {1, 2, 4, 5})
            {
                view.grid.transform[static_cast<std::size_t>(index)] *= factor;
            }
            view.grid.transform[0] = centerX - (view.grid.numColumns * view.grid.transform[1] + view.grid.numRows * view.grid.transform[2]) / 2.0;
            view.grid.transform[3] = centerY - (view.grid.numColumns * view.grid.transform[4] + view.grid.numRows * view.grid.transform[5]) / 2.0;
            detail::MakeGridExpressible(view.grid);
            state->controller->PreviewNavigation(view);
        }
        else
        {
            CenterClick(state->tool == MapNavigationTool::ZoomIn ? 0.5 : 2.0);
        }
    }
    else
    {
        if (event->button() == Qt::LeftButton && !state->dragMoved && event->position() == state->pressPosition)
        {
            CenterClick(1.0);
        }
        else
        {
            UpdatePan(event->position());
        }
    }
    state->dragging = false;
    state->dragButton = Qt::NoButton;
    UpdateCursor();
    state->controller->CommitNavigation();
    event->accept();
    update();
}
void MapWidget::SetNavigationTool(const MapNavigationTool tool)
{
    if (state->dragging && state->controller)
    {
        state->controller->Cancel();
    }
    state->dragging = false;
    state->tool = tool;
    UpdateCursor();
    setFocus();
    update();
}
void MapWidget::UpdateCursor()
{
    setCursor(state->tool == MapNavigationTool::Pan ? Qt::OpenHandCursor : Qt::CrossCursor);
}
void MapWidget::CenterClick(const double factor)
{
    auto view = state->pressView;
    const auto point = (state->pressPosition - GetTargetRect().topLeft()) * state->pressDevicePixelRatio;
    const auto centerX = view.grid.transform[0] + point.x() * view.grid.transform[1] + point.y() * view.grid.transform[2];
    const auto centerY = view.grid.transform[3] + point.x() * view.grid.transform[4] + point.y() * view.grid.transform[5];
    for (const auto index : {1, 2, 4, 5})
    {
        view.grid.transform[static_cast<std::size_t>(index)] *= factor;
    }
    view.grid.transform[0] = centerX - (view.grid.numColumns * view.grid.transform[1] + view.grid.numRows * view.grid.transform[2]) / 2.0;
    view.grid.transform[3] = centerY - (view.grid.numColumns * view.grid.transform[4] + view.grid.numRows * view.grid.transform[5]) / 2.0;
    detail::MakeGridExpressible(view.grid);
    state->controller->PreviewNavigation(view);
}
Status MapWidget::ZoomAt(const double factor, const QPointF& logicalPosition)
{
    if (!state->controller || !state->controller->GetTargetView() || state->controller->GetPhysicalSize().isEmpty())
    {
        return WidgetError(StatusCode::NotReady, "没有可导航的地图视图");
    }
    if (!std::isfinite(factor) || factor <= 0.0)
    {
        return WidgetError(StatusCode::InvalidArgument, "缩放比例无效");
    }
    auto view = *state->controller->GetTargetView();
    const auto rectangle = GetTargetRect();
    const auto point = (logicalPosition - rectangle.topLeft()) * devicePixelRatioF();
    const auto anchorX = view.grid.transform[0] + point.x() * view.grid.transform[1] + point.y() * view.grid.transform[2];
    const auto anchorY = view.grid.transform[3] + point.x() * view.grid.transform[4] + point.y() * view.grid.transform[5];
    for (const auto index : {1, 2, 4, 5})
    {
        view.grid.transform[static_cast<std::size_t>(index)] *= factor;
    }
    view.grid.transform[0] = anchorX - point.x() * view.grid.transform[1] - point.y() * view.grid.transform[2];
    view.grid.transform[3] = anchorY - point.x() * view.grid.transform[4] - point.y() * view.grid.transform[5];
    detail::MakeGridExpressible(view.grid);
    return state->controller->QueueWheelNavigation(view);
}
Status MapWidget::Zoom(const double factor)
{
    const auto result = ZoomAt(factor, GetTargetRect().center());
    return result.IsSuccess() && state->controller ? state->controller->CommitNavigation() : result;
}
void MapWidget::wheelEvent(QWheelEvent* event)
{
    if (state->dragging || !InsideWidget(*this, event->position()) || !GetTargetRect().contains(event->position()))
    {
        event->ignore();
        return;
    }
    const auto delta = event->angleDelta().y() ? event->angleDelta().y() : event->pixelDelta().y();
    if (!delta)
    {
        event->ignore();
        return;
    }
    ZoomAt(std::pow(2.0, -static_cast<double>(delta) / 120.0), event->position());
    event->accept();
}
void MapWidget::SetAddHandler(std::function<Status(const WmsLayerSelection&)> handler)
{
    state->addHandler = std::move(handler);
}
void MapWidget::dragEnterEvent(QDragEnterEvent* event)
{
    if (state->browser && state->controller && state->controller->GetWorkState() != MapWorkState::Closing && !state->controller->GetPhysicalSize().isEmpty() && state->browser->DecodeMimeData(event->mimeData()).IsSuccess())
    {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
    else
    {
        event->ignore();
    }
}
void MapWidget::dragMoveEvent(QDragMoveEvent* event)
{
    if (state->browser && state->controller && state->controller->GetWorkState() != MapWorkState::Closing && state->browser->DecodeMimeData(event->mimeData()).IsSuccess())
    {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
    else
    {
        event->ignore();
    }
}
void MapWidget::dropEvent(QDropEvent* event)
{
    if (!state->browser || !state->controller)
    {
        event->ignore();
        return;
    }
    const auto selection = state->browser->DecodeMimeData(event->mimeData());
    if (!selection.IsSuccess())
    {
        event->ignore();
        return;
    }
    const auto added = state->addHandler ? state->addHandler(*selection.GetValue()) : state->controller->AddLayer(*selection.GetValue());
    if (added.IsSuccess())
    {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
    else
    {
        event->ignore();
    }
}
} // namespace app
} // namespace mapweaver
