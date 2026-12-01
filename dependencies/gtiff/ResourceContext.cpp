#include "ResourceContext.h"
#include "Leaf.h"
#include <mutex>
#include <new>

namespace mapweaver
{
namespace detail
{
namespace
{
const char* DenyResource(PJ_CONTEXT*, const char*, void*) noexcept
{
    return "mapweaver-denied-resource";
}
PROJ_FILE_HANDLE* DenyOpen(PJ_CONTEXT*, const char*, PROJ_OPEN_ACCESS, void*) noexcept
{
    return nullptr;
}
std::size_t DenyRead(PJ_CONTEXT*, PROJ_FILE_HANDLE*, void*, std::size_t, void*) noexcept
{
    return 0;
}
std::size_t DenyWrite(PJ_CONTEXT*, PROJ_FILE_HANDLE*, const void*, std::size_t, void*) noexcept
{
    return 0;
}
int DenySeek(PJ_CONTEXT*, PROJ_FILE_HANDLE*, long long, int, void*) noexcept
{
    return 0;
}
unsigned long long DenyTell(PJ_CONTEXT*, PROJ_FILE_HANDLE*, void*) noexcept
{
    return 0;
}
void DenyClose(PJ_CONTEXT*, PROJ_FILE_HANDLE*, void*) noexcept
{
}
int DenyExists(PJ_CONTEXT*, const char*, void*) noexcept
{
    return 0;
}
int DenyMkdir(PJ_CONTEXT*, const char*, void*) noexcept
{
    return 0;
}
int DenyUnlink(PJ_CONTEXT*, const char*, void*) noexcept
{
    return 0;
}
int DenyRename(PJ_CONTEXT*, const char*, const char*, void*) noexcept
{
    return 0;
}
}
GtiffResourceContext::GtiffResourceContext(const std::shared_ptr<const ResourceBundle>& bundle)
{
    if (!bundle)
    {
        return;
    }
    database.reset(new DatabaseVfs(bundle));
    if (!database->IsRegistered())
    {
        return;
    }
    context = proj_context_create();
    if (!context)
    {
        return;
    }
    proj_log_level(context, PJ_LOG_NONE);
    proj_context_set_enable_network(context, 0);
    proj_context_set_file_finder(context, DenyResource, nullptr);
    const PROJ_FILE_API files{1, DenyOpen, DenyRead, DenyWrite, DenySeek, DenyTell, DenyClose, DenyExists, DenyMkdir, DenyUnlink, DenyRename};
    proj_context_set_sqlite3_vfs_name(context, database->GetName());
    const char* const noAuxiliary[] = {nullptr};
    if (!proj_context_set_fileapi(context, &files, nullptr) || !proj_context_set_database_path(context, "mapweaver-proj.db", noAuxiliary, nullptr))
    {
        context = proj_context_destroy(context);
        return;
    }
    static std::once_flag registerDriver;
    std::call_once(registerDriver, MapWeaverGtiffRegisterPrivateDriver);
}
GtiffResourceContext::~GtiffResourceContext()
{
    proj_context_destroy(context);
}
}
}

extern "C" int MapWeaverGtiffInvokeProtected(int (*Run)(void*), void* cookie)
{
    try
    {
        return Run(cookie);
    }
    catch (const std::bad_alloc&)
    {
        return MapWeaverGtiffExceeded;
    }
    catch (...)
    {
        return MapWeaverGtiffInvalidImage;
    }
}
