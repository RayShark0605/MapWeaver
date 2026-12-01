#include "MapWidget.h"
#include <QKeyEvent>
#include <QApplication>
#include <optional>
#include "MapController.h"
#include "ServiceBrowserModel.h"
#include "ViewGeometry.h"
#include <QColorSpace>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMouseEvent>
#include <QHelpEvent>
#include <QLabel>
#include <QSet>
#include <QToolTip>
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
    QLabel* attribution = nullptr;
    QString attributionText;
    QString imageDiagnostic;
    bool dragging = false;
    bool dragMoved = false;
    Qt::MouseButton identifyButton = Qt::NoButton;
    std::weak_ptr<const FrameSnapshot> pressFrame;
    bool zoomGesture = false;
    bool spacePan = false;
    std::optional<QPointF> pointer;
    Qt::MouseButton dragButton = Qt::NoButton;
    MapNavigationTool tool = MapNavigationTool::Pan;
    QPointF currentPosition;
    QPointF pressPosition;
    ViewSpec pressView;
    double pressDevicePixelRatio = 1.0;
    std::function<Status(const BrowserLayerInput&)> addHandler;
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
    state->attribution = new QLabel(this);
    state->attribution->setObjectName(QStringLiteral("mapAttribution"));
    state->attribution->setAccessibleName(QStringLiteral("地图来源署名"));
    state->attribution->setTextFormat(Qt::PlainText);
    state->attribution->setWordWrap(true);
    state->attribution->setAttribute(Qt::WA_TransparentForMouseEvents);
    state->attribution->setFocusPolicy(Qt::NoFocus);
    state->attribution->setContentsMargins(6, 2, 6, 2);
    state->attribution->setAutoFillBackground(true);
    state->attribution->setBackgroundRole(QPalette::Base);
    state->attribution->setForegroundRole(QPalette::Text);
    state->attribution->hide();
    if (controller)
    {
        connect(controller, &MapController::SceneChanged, this, &MapWidget::SynchronizeAttribution);
        connect(controller, &MapController::StateChanged, this, [this]
                {
                    SynchronizeFrame();
                    update();
                });
        connect(controller, &MapController::NavigationCanceled, this, [this]
                {
                    state->dragging = false;
                    state->spacePan = false;
                    state->dragButton = Qt::NoButton;
                    UpdateCursor();
                    update();
                });
    }
}
MapWidget::~MapWidget() = default;
void MapWidget::SynchronizeAttribution()
{
    const auto scene = state->controller ? state->controller->GetScene() : nullptr;
    QStringList labels;
    QSet<QString> seen;
    if (scene)
    {
        for (const auto& layer : scene->layers)
        {
            const auto spec = layer.isVisible && layer.source ? layer.source->GetXyzSpec() : nullptr;
            if (!spec || spec->attribution.empty())
            {
                continue;
            }
            const auto label = QString::fromStdString(spec->attribution);
            if (!seen.contains(label))
            {
                seen.insert(label);
                labels.push_back(label);
            }
        }
    }
    const auto text = labels.join(QStringLiteral("  ·  "));
    if (state->attributionText == text)
    {
        return;
    }
    state->attributionText = text;
    // Windows UI Automation 对 QLabel 可靠公开 Name，不能只靠可选的 HelpText 传达来源原文。
    state->attribution->setAccessibleName(text.isEmpty() ? QStringLiteral("地图来源署名") : QStringLiteral("地图来源署名：%1").arg(text));
    PositionAttribution();
}
void MapWidget::PositionAttribution()
{
    const int margin = 6;
    const int available = std::min(width() - 2 * margin, std::max(120, static_cast<int>(width() * 0.72)));
    if (state->attributionText.isEmpty() || available <= 12 || height() <= 2 * margin + 4)
    {
        state->attribution->hide();
        return;
    }
    const auto metrics = state->attribution->fontMetrics();
    const int textWidth = available - 12;
    QString visible = state->attributionText.left(4096);
    const int maxTextHeight = std::min(height() - 2 * margin - 4, 3 * metrics.lineSpacing());
    if (visible.size() != state->attributionText.size() || metrics.boundingRect(QRect(0, 0, textWidth, 4096), Qt::TextWordWrap, visible).height() > maxTextHeight)
    {
        visible = metrics.elidedText(visible, Qt::ElideRight, textWidth);
    }
    const int labelWidth = std::min(available, metrics.horizontalAdvance(visible) + 12);
    state->attribution->setText(visible);
    const int labelHeight = std::min(height() - 2 * margin, std::max(metrics.height(), metrics.boundingRect(QRect(0, 0, std::max(1, labelWidth - 12), 4096), Qt::TextWordWrap, visible).height()) + 4);
    auto colors = palette();
    auto base = colors.color(QPalette::Base);
    base.setAlpha(218);
    colors.setColor(QPalette::Base, base);
    state->attribution->setPalette(colors);
    state->attribution->setGeometry(width() - margin - labelWidth, height() - margin - labelHeight, labelWidth, labelHeight);
    state->attribution->show();
    state->attribution->raise();
}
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
    if (type == QEvent::ToolTip && state->attribution && !state->attribution->isHidden())
    {
        const auto help = static_cast<QHelpEvent*>(event);
        if (state->attribution->geometry().contains(help->pos()))
        {
            QToolTip::showText(help->globalPos(), QStringLiteral("<qt>%1</qt>").arg(state->attributionText.toHtmlEscaped()), this, state->attribution->geometry());
            return true;
        }
    }
    if ((type == QEvent::FontChange || type == QEvent::PaletteChange) && state->attribution)
    {
        PositionAttribution();
    }
    if (type == QEvent::FocusOut || type == QEvent::WindowDeactivate || type == QEvent::Hide)
    {
        CancelGesture();
    }
    const auto handled = QWidget::event(event);
    if (type == QEvent::DevicePixelRatioChange)
    {
        UpdateViewport();
    }
    if (type == QEvent::Leave)
    {
        state->pointer.reset();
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
    PositionAttribution();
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
    state->pointer = event->position();
    if (event->button() == Qt::BackButton || event->button() == Qt::ForwardButton || state->spacePan)
    {
        event->accept();
        return;
    }
    if (state->tool == MapNavigationTool::Identify && (event->button() == Qt::LeftButton || event->button() == Qt::RightButton) && state->controller)
    {
        state->identifyButton = event->button();
        state->pressPosition = event->position();
        state->pressFrame = state->frame;
        event->accept();
        return;
    }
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
    state->pointer = event->position();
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
    if (state->spacePan)
    {
        if (!state->dragging)
        {
            BeginSpacePan(event->position());
        }
        else
        {
            UpdatePan(event->position());
        }
        event->accept();
        return;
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
    if (event->button() == Qt::BackButton || event->button() == Qt::ForwardButton)
    {
        if (!state->dragging && !state->spacePan && state->controller)
        {
            state->controller->VisitExtent(event->button() == Qt::BackButton ? -1 : 1);
        }
        event->accept();
        return;
    }
    if (state->identifyButton != Qt::NoButton && event->button() == state->identifyButton)
    {
        state->identifyButton = Qt::NoButton;
        if ((event->position() - state->pressPosition).manhattanLength() < QApplication::startDragDistance())
        {
            const auto presentation = GetPresentation();
            bool invertible = false;
            const auto inverse = presentation.imageToPhysical.inverted(&invertible);
            const auto point = inverse.map(event->position() * devicePixelRatioF());
            const bool valid = InsideWidget(*this, event->position()) && state->pressFrame.lock() == state->frame && presentation.isCurrent && invertible && point.x() >= 0 && point.y() >= 0 && point.x() < presentation.image.width() && point.y() < presentation.image.height();
            emit IdentifyClicked(valid ? static_cast<int>(std::floor(point.x())) : -1, valid ? static_cast<int>(std::floor(point.y())) : -1, event->button() == Qt::RightButton || event->modifiers().testFlag(Qt::ShiftModifier), event->globalPosition().toPoint());
        }
        event->accept();
        return;
    }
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
    CancelGesture();
    state->tool = tool;
    UpdateCursor();
    setFocus();
    update();
}
bool MapWidget::CancelGesture()
{
    state->identifyButton = Qt::NoButton;
    state->pressFrame.reset();
    if (!state->dragging && !state->spacePan)
    {
        return false;
    }
    state->dragging = false;
    state->spacePan = false;
    state->dragButton = Qt::NoButton;
    if (state->controller)
    {
        state->controller->CancelNavigationPreview();
    }
    UpdateCursor();
    update();
    return true;
}
void MapWidget::BeginSpacePan(const QPointF& logicalPosition)
{
    if (!state->controller || !GetTargetRect().contains(logicalPosition))
    {
        return;
    }
    state->controller->BeginNavigationGesture();
    state->pressView = *state->controller->GetTargetView();
    state->pressPosition = logicalPosition;
    state->pressDevicePixelRatio = devicePixelRatioF();
    state->dragButton = Qt::NoButton;
    state->dragging = true;
    state->dragMoved = false;
    state->zoomGesture = false;
    setCursor(Qt::ClosedHandCursor);
}
void MapWidget::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && CancelGesture())
    {
        event->accept();
        return;
    }
    if (event->key() != Qt::Key_Space || event->modifiers() != Qt::NoModifier || !state->controller || !state->controller->CanNavigate())
    {
        QWidget::keyPressEvent(event);
        return;
    }
    if (!event->isAutoRepeat() && !state->dragging && !state->spacePan)
    {
        state->spacePan = true;
        setCursor(Qt::OpenHandCursor);
        if (state->pointer)
        {
            BeginSpacePan(*state->pointer);
        }
    }
    event->accept();
}
void MapWidget::keyReleaseEvent(QKeyEvent* event)
{
    if (event->key() != Qt::Key_Space || !state->spacePan)
    {
        QWidget::keyReleaseEvent(event);
        return;
    }
    if (!event->isAutoRepeat())
    {
        state->spacePan = false;
        state->dragging = false;
        state->dragButton = Qt::NoButton;
        UpdateCursor();
        if (state->controller)
        {
            state->controller->CommitNavigation();
        }
    }
    event->accept();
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
void MapWidget::SetAddHandler(std::function<Status(const BrowserLayerInput&)> handler)
{
    state->addHandler = std::move(handler);
}
void MapWidget::dragEnterEvent(QDragEnterEvent* event)
{
    if (state->browser && state->controller && state->controller->GetWorkState() != MapWorkState::Closing && !state->controller->GetPhysicalSize().isEmpty() && state->browser->DecodeLayerInput(event->mimeData()).IsSuccess())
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
    if (state->browser && state->controller && state->controller->GetWorkState() != MapWorkState::Closing && state->browser->DecodeLayerInput(event->mimeData()).IsSuccess())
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
    const auto selection = state->browser->DecodeLayerInput(event->mimeData());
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
