#include "ResourceBundle.h"
#include "Sha256.h"
#include "CrsResourceIdentity.h"
#include "../runtime/RuntimeState.h"

#include <array>
#include <fstream>
#include <locale>
#include <sstream>
#include <utility>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace mapweaver
{
namespace detail
{
namespace
{
std::ifstream OpenInput(const std::string& path)
{
#ifdef _WIN32
    const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.c_str(), -1, nullptr, 0);
    if (count <= 0)
    {
        return std::ifstream();
    }
    std::wstring nativePath(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.c_str(), -1, &nativePath[0], count);
    return std::ifstream(nativePath.c_str(), std::ios::binary);
#else
    return std::ifstream(path, std::ios::binary);
#endif
}
Status ResourceFailure(const StatusCode code)
{
    return Status::Error(code, OperationStage::Processing, "CRS resource bundle is missing or invalid");
}
} // namespace

ResourceBundle::ResourceBundle(AllocationLease lease, std::string databasePath, std::string databaseHash, std::vector<unsigned char> databaseBytes)
    : lease(std::move(lease)), databasePath(std::move(databasePath)), databaseHash(std::move(databaseHash)), databaseBytes(std::move(databaseBytes))
{
}

Result<std::shared_ptr<const ResourceBundle>> ResourceBundle::Open(const ResourceLocations& locations, BudgetLedger ledger, const WorkContext* context)
{
    if (locations.resourceDirectory.empty() || locations.resourceDirectory.size() > 65536 || locations.resourceDirectory.find('\0') != std::string::npos)
    {
        return Result<std::shared_ptr<const ResourceBundle>>::Failure(ResourceFailure(StatusCode::MissingResource));
    }
#ifdef _WIN32
    const auto& directory = locations.resourceDirectory;
    const bool driveAbsolute = directory.size() >= 3 && ((directory[0] >= 'A' && directory[0] <= 'Z') || (directory[0] >= 'a' && directory[0] <= 'z')) && directory[1] == ':' && (directory[2] == '/' || directory[2] == '\\');
    const bool networkAbsolute = directory.size() > 2 && ((directory[0] == '\\' && directory[1] == '\\') || (directory[0] == '/' && directory[1] == '/'));
    if (!driveAbsolute && !networkAbsolute)
#else
    if (locations.resourceDirectory[0] != '/')
#endif
    {
        return Result<std::shared_ptr<const ResourceBundle>>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "An explicit absolute UTF-8 resource directory is required"));
    }
    const auto reservation = ledger.TryReserve(numExpectedDatabaseBytes + 16384 + static_cast<std::uint64_t>(locations.resourceDirectory.size()) * 8);
    if (!reservation.IsSuccess())
    {
        return Result<std::shared_ptr<const ResourceBundle>>::Failure(reservation.GetStatus());
    }
    auto manifest = OpenInput(locations.resourceDirectory + "/crs-resources.txt");
    std::array<char, 1025> manifestBytes{};
    manifest.read(manifestBytes.data(), static_cast<std::streamsize>(manifestBytes.size()));
    const auto count = manifest.gcount();
    if (count <= 0 || count >= static_cast<std::streamsize>(manifestBytes.size()) || !manifest.eof())
    {
        return Result<std::shared_ptr<const ResourceBundle>>::Failure(ResourceFailure(StatusCode::MissingResource));
    }
    std::ostringstream expected;
    expected.imbue(std::locale::classic());
    expected << "mapweaver-crs-resources-v1\nPROJ=9.9.0\nSQLITE=3.54.1\nBYTES=" << numExpectedDatabaseBytes << "\nSHA256=" << expectedDatabaseHash << '\n';
    if (std::string(manifestBytes.data(), static_cast<std::size_t>(count)) != expected.str())
    {
        return Result<std::shared_ptr<const ResourceBundle>>::Failure(ResourceFailure(StatusCode::ResourceIntegrityMismatch));
    }
    const auto databasePath = locations.resourceDirectory + "/proj.db";
    auto database = OpenInput(databasePath);
    if (!database)
    {
        return Result<std::shared_ptr<const ResourceBundle>>::Failure(ResourceFailure(StatusCode::MissingResource));
    }
    Sha256 digest;
    std::array<unsigned char, 4096> buffer{};
    std::vector<unsigned char> databaseBytes;
    databaseBytes.reserve(static_cast<std::size_t>(numExpectedDatabaseBytes));
    std::uint64_t numBytes = 0;
    while (database)
    {
        if (context != nullptr && context->IsStopRequested())
        {
            return Result<std::shared_ptr<const ResourceBundle>>::Failure(context->GetStopStatus());
        }
        database.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
        const auto numRead = static_cast<std::size_t>(database.gcount());
        numBytes += numRead;
        if (numBytes > numExpectedDatabaseBytes)
        {
            return Result<std::shared_ptr<const ResourceBundle>>::Failure(ResourceFailure(StatusCode::ResourceIntegrityMismatch));
        }
        digest.Update(buffer.data(), numRead);
        databaseBytes.insert(databaseBytes.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(numRead));
    }
    if (!database.eof() || numBytes != numExpectedDatabaseBytes || digest.Finish() != expectedDatabaseHash)
    {
        return Result<std::shared_ptr<const ResourceBundle>>::Failure(ResourceFailure(StatusCode::ResourceIntegrityMismatch));
    }
    return Result<std::shared_ptr<const ResourceBundle>>::Success(std::shared_ptr<const ResourceBundle>(new ResourceBundle(*reservation.GetValue(), databasePath, expectedDatabaseHash, std::move(databaseBytes))));
}
const std::string& ResourceBundle::GetDatabasePath() const noexcept
{
    return databasePath;
}
const std::string& ResourceBundle::GetDatabaseHash() const noexcept
{
    return databaseHash;
}
std::uint64_t ResourceBundle::GetNumDatabaseBytes() const noexcept
{
    return databaseBytes.size();
}
const std::vector<unsigned char>& ResourceBundle::GetDatabaseBytes() const noexcept
{
    return databaseBytes;
}
} // namespace detail
} // namespace mapweaver
