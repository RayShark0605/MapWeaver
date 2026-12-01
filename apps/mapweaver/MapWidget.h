#pragma once

#include "BrowserLayerInput.h"
#include <QImage>
#include <QTransform>
#include <QWidget>
#include <functional>

namespace mapweaver
{
namespace app
{
class MapController;
class ServiceBrowserModel;
/** @brief 与QGIS常用导航一致：左键按所选工具操作，中键始终临时平移。 */
enum class MapNavigationTool
{
    Pan,
    ZoomIn,
    ZoomOut,
    Identify
};
/** @brief 画布的实际绘制输入；矩阵把原图物理像素映到控件物理像素，不是核心新帧。 */
struct MapPresentation
{
    QImage image; ///< 浅复制保持真正的核心帧拥有者，不能反写其只读原始像素。
    QTransform imageToPhysical;
    bool isCurrent = false;
    bool isNavigationPreview = false;
    bool isDragging = false;
};
/**
 * @brief 正式CPU地图画布，只画核心独立白底平面及已批准的完整旧帧导航预览。
 * @details 不联网、不解码、不重新合成图层。逻辑鼠标坐标先映到实际物理矩形；
 * 正式图像1:1，非导航resize/DPR期间旧图只居中留白/裁出；临时变换始终从原完整帧计算。
 * 所有方法及所借控制器/模型在GUI线程使用；关闭由窗口保持事件循环直到核心真实收束。
 */
class MapWidget final : public QWidget
{
    Q_OBJECT
public:
    MapWidget(MapController* controller, ServiceBrowserModel* browser = nullptr, QWidget* parent = nullptr);
    ~MapWidget() override;
    MapPresentation GetPresentation() const;
    Status Zoom(double factor); ///< 以实际地图矩形中心缩放，factor小于1表示放大。
    void SetNavigationTool(MapNavigationTool tool); ///< 只切换输入工具，不隐式提交地图请求。
    bool CancelGesture(); ///< 中止本控件手势并回到已接受视野；返回是否接管本次取消，不终止地图或服务任务。
    /** @brief 安装窗口统一加入入口；回调只在GUI线程执行，其捕获须由宿主保持到画布销毁。 */
    void SetAddHandler(std::function<Status(const BrowserLayerInput&)> handler);

signals:
    /** @brief 当前原帧的物理像素；留白或旧图传 -1，扩展点击仅临时打开命中选择。 */
    void IdentifyClicked(int column, int row, bool choose, const QPoint& globalPosition);
    void PointerPositionChanged(const QPointF& position, bool valid); ///< 地图显示轴/原单位；留白和离开画布时valid为false。

protected:
    bool event(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    struct Private;
    std::unique_ptr<Private> state;
    void SynchronizeFrame();
    void SynchronizeAttribution();
    void PositionAttribution();
    void UpdateViewport();
    QRectF GetTargetRect() const;
    Status ZoomAt(double factor, const QPointF& logicalPosition);
    void CenterClick(double factor); ///< 以按下时的地理位置居中；保持逻辑/物理像素比和原始视图快照。
    void UpdatePan(const QPointF& logicalPosition);
    void BeginSpacePan(const QPointF& logicalPosition);
    void UpdateCursor();
};
} // namespace app
} // namespace mapweaver
