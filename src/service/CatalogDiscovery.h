#pragma once

#include "../runtime/RuntimeState.h"
#include "../http/HttpRequest.h"

namespace mapweaver
{
namespace detail
{
/** @brief 沿同一逻辑任务取一次真实响应，解析返回 CPU 域；不延长期限，不在网络回调中解析。 */
WorkResult FetchThen(TaskOutcomeKind kind, HttpRequest request, std::function<WorkResult(const Result<HttpResponse>&, const WorkContext&)> consume);
}
}
