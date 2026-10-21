#include "DatabaseVfs.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <limits>

namespace mapweaver
{
namespace detail
{
namespace
{
struct MemoryFile
{
    sqlite3_file file;
    const std::vector<unsigned char>* bytes;
};
int CloseFile(sqlite3_file*) noexcept
{
    return SQLITE_OK;
}
int ReadFile(sqlite3_file* file, void* destination, const int count, const sqlite3_int64 offset) noexcept
{
    if (count < 0 || offset < 0)
    {
        return SQLITE_IOERR_READ;
    }
    const auto& bytes = *reinterpret_cast<MemoryFile*>(file)->bytes;
    const auto start = static_cast<std::uint64_t>(offset);
    const auto available = start < bytes.size() ? bytes.size() - static_cast<std::size_t>(start) : 0;
    const auto numRead = std::min(available, static_cast<std::size_t>(count));
    if (numRead > 0)
    {
        std::memcpy(destination, bytes.data() + static_cast<std::size_t>(start), numRead);
    }
    if (numRead < static_cast<std::size_t>(count))
    {
        std::memset(static_cast<unsigned char*>(destination) + numRead, 0, static_cast<std::size_t>(count) - numRead);
        return SQLITE_IOERR_SHORT_READ;
    }
    return SQLITE_OK;
}
int WriteFile(sqlite3_file*, const void*, int, sqlite3_int64) noexcept
{
    return SQLITE_READONLY;
}
int TruncateFile(sqlite3_file*, sqlite3_int64) noexcept
{
    return SQLITE_READONLY;
}
int SyncFile(sqlite3_file*, int) noexcept
{
    return SQLITE_OK;
}
int FileSize(sqlite3_file* file, sqlite3_int64* size) noexcept
{
    *size = static_cast<sqlite3_int64>(reinterpret_cast<MemoryFile*>(file)->bytes->size());
    return SQLITE_OK;
}
int LockFile(sqlite3_file*, int) noexcept
{
    return SQLITE_OK;
}
int CheckReserved(sqlite3_file*, int* locked) noexcept
{
    *locked = 0;
    return SQLITE_OK;
}
int FileControl(sqlite3_file*, int, void*) noexcept
{
    return SQLITE_NOTFOUND;
}
int SectorSize(sqlite3_file*) noexcept
{
    return 4096;
}
int DeviceCharacteristics(sqlite3_file*) noexcept
{
    return SQLITE_IOCAP_IMMUTABLE;
}
const sqlite3_io_methods methods{1, CloseFile, ReadFile, WriteFile, TruncateFile, SyncFile, FileSize, LockFile, LockFile, CheckReserved, FileControl, SectorSize, DeviceCharacteristics, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
int OpenFile(sqlite3_vfs* vfsInterface, const char* path, sqlite3_file* file, const int flags, int* outputFlags) noexcept
{
    file->pMethods = nullptr;
    if (path == nullptr || std::strcmp(path, "mapweaver-proj.db") != 0 || (flags & SQLITE_OPEN_READONLY) == 0 || (flags & (SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_DELETEONCLOSE)) != 0)
    {
        return SQLITE_CANTOPEN;
    }
    auto* memoryFile = reinterpret_cast<MemoryFile*>(file);
    memoryFile->bytes = &static_cast<const ResourceBundle*>(vfsInterface->pAppData)->GetDatabaseBytes();
    file->pMethods = &methods;
    if (outputFlags != nullptr)
    {
        *outputFlags = SQLITE_OPEN_READONLY;
    }
    return SQLITE_OK;
}
int DeleteFile(sqlite3_vfs*, const char*, int) noexcept
{
    return SQLITE_READONLY;
}
int AccessFile(sqlite3_vfs*, const char* path, const int flags, int* exists) noexcept
{
    *exists = path != nullptr && std::strcmp(path, "mapweaver-proj.db") == 0 && flags != SQLITE_ACCESS_READWRITE;
    return SQLITE_OK;
}
int FullPath(sqlite3_vfs*, const char* path, const int capacity, char* output) noexcept
{
    if (path == nullptr || std::strcmp(path, "mapweaver-proj.db") != 0 || capacity <= static_cast<int>(std::strlen(path)))
    {
        return SQLITE_CANTOPEN;
    }
    std::memcpy(output, path, std::strlen(path) + 1);
    return SQLITE_OK;
}
int Randomness(sqlite3_vfs*, const int count, char* output) noexcept
{
    // 只读固定数据库不使用随机性作安全边界；不回调宿主默认VFS。
    if (count > 0)
    {
        std::memset(output, 0, static_cast<std::size_t>(count));
    }
    return count;
}
int Sleep(sqlite3_vfs*, int) noexcept
{
    return 0;
}
int CurrentTime(sqlite3_vfs*, double* result) noexcept
{
    const auto elapsed = std::chrono::system_clock::now().time_since_epoch();
    *result = std::chrono::duration<double>(elapsed).count() / 86400.0 + 2440587.5;
    return SQLITE_OK;
}
std::atomic<std::uint64_t> lastVfsId{0};
} // namespace

DatabaseVfs::DatabaseVfs(std::shared_ptr<const ResourceBundle> bundle)
    : bundle(std::move(bundle))
{
    auto identity = lastVfsId.load();
    while (identity != std::numeric_limits<std::uint64_t>::max() && !lastVfsId.compare_exchange_weak(identity, identity + 1))
    {
    }
    if (identity == std::numeric_limits<std::uint64_t>::max())
    {
        return;
    }
    name = "mapweaver-proj-" + std::to_string(identity);
    vfsInterface.iVersion = 1;
    vfsInterface.szOsFile = sizeof(MemoryFile);
    vfsInterface.mxPathname = 128;
    vfsInterface.zName = name.c_str();
    vfsInterface.pAppData = const_cast<ResourceBundle*>(this->bundle.get());
    vfsInterface.xOpen = OpenFile;
    vfsInterface.xDelete = DeleteFile;
    vfsInterface.xAccess = AccessFile;
    vfsInterface.xFullPathname = FullPath;
    vfsInterface.xRandomness = Randomness;
    vfsInterface.xSleep = Sleep;
    vfsInterface.xCurrentTime = CurrentTime;
    isRegistered = sqlite3_vfs_register(&vfsInterface, 0) == SQLITE_OK;
}
DatabaseVfs::~DatabaseVfs()
{
    if (isRegistered)
    {
        sqlite3_vfs_unregister(&vfsInterface);
    }
}
const char* DatabaseVfs::GetName() const noexcept
{
    return name.c_str();
}
bool DatabaseVfs::IsRegistered() const noexcept
{
    return isRegistered;
}
} // namespace detail
} // namespace mapweaver
