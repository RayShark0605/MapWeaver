#pragma once

#include <mapweaver/FrameMetadata.h>

namespace mapweaver
{
namespace detail
{
struct FrameRecord;
class FrameFactory;
}
/**
 * @brief 可保留只读帧；像素/网格/身份不会因刷新、关闭或其他帧而改变。
 * @details 任意合法线程可并发只读及释放；借用像素依附仍持有的本快照。
 * 最后拥有者前持续计入原Runtime账本；关闭不强收，也不允许旧帧取得新发布资格。
 */
class FrameSnapshot
{
public:
    const FrameMetadata& GetMetadata() const noexcept; ///< 引用借用本快照，不超过持有寿命。
    /** @return 明确生成的标准平面；未生成返回OutputNotGenerated，未知枚举InvalidArgument。 */
    Result<PixelBufferView> GetPixels(PixelFormat pixelFormat) const;
    /** @return 独立白底RGBA8，alpha为255；未生成不会用编码透明平面临时混白。 */
    Result<PixelBufferView> GetWhiteBackgroundPixels() const;

private:
    friend class detail::FrameFactory;
    explicit FrameSnapshot(std::shared_ptr<const detail::FrameRecord> record);
    std::shared_ptr<const detail::FrameRecord> record;
};
} // namespace mapweaver
