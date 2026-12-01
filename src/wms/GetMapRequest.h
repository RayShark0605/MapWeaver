#pragma once

#include <mapweaver/LayerSource.h>
#include "../crs/DirectGridPlan.h"
#include "../http/HttpRequest.h"

namespace mapweaver
{
namespace detail
{
// 只构造单实例请求；不联网。场景拥有者在启动前注入同一逻辑任务的停止/总期限。
Result<HttpRequest> BuildGetMapRequest(const LayerSource& source, const DirectGridPlan& plan);
/** @brief 用生成原图时的同一请求参数与片内像素构造点选，仅替换操作端点并加入查询字段。 */
Result<HttpRequest> BuildFeatureInfoRequest(const LayerSource& source, const DirectGridPlan& plan, const std::string& format, std::uint32_t column, std::uint32_t row);
} // namespace detail
} // namespace mapweaver
