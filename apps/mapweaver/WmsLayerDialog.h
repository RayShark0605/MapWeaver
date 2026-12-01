#pragma once

#include <mapweaver/WmsLayerSelection.h>
#include <QDialog>

class QComboBox;
class QSpinBox;

namespace mapweaver
{
namespace app
{
/** @brief 用户主动设置WMS参数后添加；持有能力快照，不联网或修改已加载来源。 */
class WmsLayerDialog final : public QDialog
{
public:
    explicit WmsLayerDialog(const WmsLayerSelection& initial, QWidget* parent = nullptr);
    WmsLayerSelection GetSelection() const;
    static bool NeedsDimensionChoice(const WmsLayerSelection& selection);

private:
    WmsLayerSelection initial;
    QComboBox* styles = nullptr;
    QComboBox* formats = nullptr;
    QComboBox* crs = nullptr;
    QSpinBox* geoServerDpi = nullptr;
    std::vector<QComboBox*> dimensionValues;
};
}
}
