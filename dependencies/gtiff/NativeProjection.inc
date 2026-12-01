#include "mapweaver_native_projection.h"
#include <new>

namespace
{
struct GtiffProjectionBinding
{
    PJ_CONTEXT* context;
    OSRProjTLSCache* cache;
};
thread_local const GtiffProjectionBinding* gtiffProjectionBinding = nullptr;

class GtiffProjectionGuard final
{
public:
    explicit GtiffProjectionGuard(const GtiffProjectionBinding& binding) : previous(gtiffProjectionBinding)
    {
        gtiffProjectionBinding = &binding;
    }
    ~GtiffProjectionGuard()
    {
        gtiffProjectionBinding = previous;
    }
    GtiffProjectionGuard(const GtiffProjectionGuard&) = delete;
    GtiffProjectionGuard& operator=(const GtiffProjectionGuard&) = delete;

private:
    const GtiffProjectionBinding* previous;
};
}

extern "C" int MapWeaverPrivateGtiffWithProjection(void* approvedProjContext, int (*Run)(void*), void* cookie)
{
    if (!approvedProjContext || !Run) { return -2; }
    try
    {
        auto* const context = static_cast<PJ_CONTEXT*>(approvedProjContext);
        OSRProjTLSCache cache(context);
        const GtiffProjectionBinding binding{context, &cache};
        const GtiffProjectionGuard guard(binding);
        return Run(cookie);
    }
    catch (const std::bad_alloc&) { return -1; }
    catch (...) { return -2; }
}
