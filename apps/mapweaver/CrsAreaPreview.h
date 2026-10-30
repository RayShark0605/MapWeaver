#pragma once
#include <mapweaver/CrsCatalog.h>
#include <QWidget>
#include <QTransform>
namespace mapweaver
{
namespace app
{
/** @brief 地球声明适用域的离线示意；不联网，不推导覆盖或变换资格，仅在GUI线程使用。 */
class CrsAreaPreview final : public QWidget
{
  public:
    explicit CrsAreaPreview(QWidget* parent = nullptr);
    void SetArea(const CrsAreaOfUse& area, const QString& celestialBody);
    /** @brief 只读范围原文；引用借用至下次SetArea，单位为经纬度度。 */
    const QString& GetDescription() const noexcept;
    /** @brief 经纬度度坐标到控件逻辑像素的当前预览变换，不是地图画布的CRS变换。 */
    QTransform GetMapTransform() const;
    void ResetView(); ///< 恢复完整世界视图并结束拖动，不修改范围文本或地图画布。

  protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool event(QEvent* event) override;

  private:
    CrsAreaOfUse area;
    QString celestialBody;
    QString notice;
    bool validArea = false;
    bool dragging = false;
    double zoomFactor = 1.0;
    QPointF center;
    QPointF pressPosition;
    QPointF pressCenter;
    QRectF GetMapRect() const;
    bool IsEarth() const;
    void ConstrainCenter();
    void PanTo(const QPointF& position);
    void EndDrag();
};
}
}
