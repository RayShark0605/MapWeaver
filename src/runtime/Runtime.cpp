#include <mapweaver/Runtime.h>
#include "RuntimeState.h"

namespace mapweaver
{
Runtime::Runtime(std::shared_ptr<detail::RuntimeState> state)
    : state(std::move(state))
{
}
Runtime::~Runtime()
{
    state->Close();
}
Result<std::shared_ptr<Runtime>> Runtime::Create(const RuntimeOptions& options)
{
    const auto created = detail::RuntimeState::Create(options);
    if (!created.IsSuccess())
    {
        return Result<std::shared_ptr<Runtime>>::Failure(created.GetStatus());
    }
    try
    {
        return Result<std::shared_ptr<Runtime>>::Success(std::shared_ptr<Runtime>(new Runtime(*created.GetValue())));
    }
    catch (...)
    {
        (*created.GetValue())->Close();
        throw;
    }
}
Result<std::shared_ptr<MapSession>> Runtime::CreateMapSession()
{
    return state->CreateMapSession();
}
Status Runtime::SetProxyOptions(const ProxyOptions& options)
{
    return state->SetProxyOptions(options);
}
ProxyOptions Runtime::GetProxyOptions() const
{
    return state->GetProxyOptions();
}
std::shared_ptr<CloseHandle> Runtime::Close()
{
    return state->Close();
}
Result<std::shared_ptr<const LayerSource>> Runtime::CreateLayerSource(const WmsLayerSelection& selection)
{
    return state->CreateLayerSource(selection);
}
} // namespace mapweaver
