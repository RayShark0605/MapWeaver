#pragma once

#include <mapweaver/WmsLayerSelection.h>

namespace mapweaver
{
namespace detail
{
struct LayerSourceRecord;
}
/**
 * @brief 验证完整选择后形成的不可变来源实例；同一组合可有不同实例身份。
 * @details 所有引用借用本对象，原快照/CRS由实例共同持有。任意合法线程可读/释放；
 * 关闭后保留不授权联网。地图目标变化或能力重新发现不改变原请求CRS/样式/地址。
 */
class LayerSource
{
public:
    std::uint64_t GetInstanceId() const noexcept;
    const WmsLayerSelection& GetSelection() const noexcept;
    const std::shared_ptr<const CrsSnapshot>& GetCrs() const noexcept;

private:
    friend class detail::WmsSourceFactory;
    explicit LayerSource(std::shared_ptr<const detail::LayerSourceRecord> record);
    std::shared_ptr<const detail::LayerSourceRecord> record;
};
} // namespace mapweaver
