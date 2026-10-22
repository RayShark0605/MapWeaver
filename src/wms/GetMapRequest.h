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
} // namespace detail
} // namespace mapweaver
