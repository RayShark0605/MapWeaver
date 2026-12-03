#include "HttpRequest.h"
#include "ConnectionAuth.h"
#include "../resources/Sha256.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <limits>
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
Status ResourceError(const StatusCode code)
{
    return Status::Error(code, OperationStage::Processing, "Explicit network trust resources are missing or invalid");
}
std::ifstream OpenResource(const std::string& path)
{
#ifdef _WIN32
    const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.c_str(), -1, nullptr, 0);
    if (count <= 0)
    {
        return std::ifstream();
    }
    std::wstring native(static_cast<std::size_t>(count), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.c_str(), -1, &native[0], count) != count)
    {
        return std::ifstream();
    }
    return std::ifstream(native.c_str(), std::ios::binary);
#else
    return std::ifstream(path, std::ios::binary);
#endif
}
} // namespace

HttpTrustStore::HttpTrustStore(AllocationLease lease, std::string pem)
    : lease(std::move(lease)), pem(std::move(pem))
{
}
const std::string& HttpTrustStore::GetPem() const noexcept
{
    return pem;
}
Result<std::shared_ptr<const HttpTrustStore>> HttpTrustStore::Open(const ResourceLocations& locations, BudgetLedger ledger)
{
    const auto& directory = locations.resourceDirectory;
    if (directory.empty() || directory.size() > 65536 || directory.find('\0') != std::string::npos)
    {
        return Result<std::shared_ptr<const HttpTrustStore>>::Failure(ResourceError(StatusCode::MissingResource));
    }
#ifdef _WIN32
    const bool absolute = directory.size() >= 3 && (((directory[0] >= 'A' && directory[0] <= 'Z') || (directory[0] >= 'a' && directory[0] <= 'z')) && directory[1] == ':' && (directory[2] == '/' || directory[2] == '\\'));
    const bool network = directory.size() > 2 && ((directory[0] == '\\' && directory[1] == '\\') || (directory[0] == '/' && directory[1] == '/'));
    if (!absolute && !network)
#else
    if (directory[0] != '/')
#endif
    {
        return Result<std::shared_ptr<const HttpTrustStore>>::Failure(ResourceError(StatusCode::InvalidArgument));
    }
    const auto metadataReservation = ledger.TryReserve(directory.size() * 8 + 32768);
    if (!metadataReservation.IsSuccess())
    {
        return Result<std::shared_ptr<const HttpTrustStore>>::Failure(metadataReservation.GetStatus());
    }
    auto manifest = OpenResource(directory + "/network-resources.txt");
    std::array<char, 513> manifestBytes{};
    manifest.read(manifestBytes.data(), static_cast<std::streamsize>(manifestBytes.size()));
    const auto count = manifest.gcount();
    if (count <= 0 || count >= static_cast<std::streamsize>(manifestBytes.size()) || !manifest.eof())
    {
        return Result<std::shared_ptr<const HttpTrustStore>>::Failure(ResourceError(StatusCode::MissingResource));
    }
    const std::string text(manifestBytes.data(), static_cast<std::size_t>(count));
    const std::string prefix = "mapweaver-network-resources-v1\nCA_BYTES=";
    const auto split = text.find("\nCA_SHA256=", prefix.size());
    if (text.compare(0, prefix.size(), prefix) != 0 || split == std::string::npos)
    {
        return Result<std::shared_ptr<const HttpTrustStore>>::Failure(ResourceError(StatusCode::ResourceIntegrityMismatch));
    }
    std::size_t numBytes = 0;
    for (auto index = prefix.size(); index < split; index++)
    {
        const auto digit = text[index];
        if (digit < '0' || digit > '9' || numBytes > 1048576 / 10)
        {
            return Result<std::shared_ptr<const HttpTrustStore>>::Failure(ResourceError(StatusCode::ResourceIntegrityMismatch));
        }
        numBytes = numBytes * 10 + digit - '0';
    }
    const auto hash = text.substr(split + 11);
    if (numBytes == 0 || numBytes > 1048576 || hash.size() != 65 || hash.back() != '\n' || hash.substr(0, 64).find_first_not_of("0123456789abcdef") != std::string::npos)
    {
        return Result<std::shared_ptr<const HttpTrustStore>>::Failure(ResourceError(StatusCode::ResourceIntegrityMismatch));
    }
    const auto reservation = ledger.TryReserve(numBytes * 2 + 4096);
    if (!reservation.IsSuccess())
    {
        return Result<std::shared_ptr<const HttpTrustStore>>::Failure(reservation.GetStatus());
    }
    auto file = OpenResource(directory + "/ca.pem");
    if (!file)
    {
        return Result<std::shared_ptr<const HttpTrustStore>>::Failure(ResourceError(StatusCode::MissingResource));
    }
    std::string pem(numBytes, '\0');
    file.read(&pem[0], static_cast<std::streamsize>(numBytes));
    char extra = 0;
    const bool exact = file.gcount() == static_cast<std::streamsize>(numBytes) && !file.read(&extra, 1) && file.eof();
    Sha256 digest;
    digest.Update(reinterpret_cast<const unsigned char*>(pem.data()), pem.size());
    if (!exact || pem.find('\0') != std::string::npos || digest.Finish() != hash.substr(0, 64))
    {
        return Result<std::shared_ptr<const HttpTrustStore>>::Failure(ResourceError(StatusCode::ResourceIntegrityMismatch));
    }
    return Result<std::shared_ptr<const HttpTrustStore>>::Success(std::shared_ptr<const HttpTrustStore>(new HttpTrustStore(*reservation.GetValue(), std::move(pem))));
}

SensitiveHttpForm::~SensitiveHttpForm()
{
    ClearSecret(encoded);
}
static void WipeBody(unsigned char* data, const std::size_t size) noexcept
{
    volatile unsigned char* bytes = data;
    for (std::size_t index = 0; index < size; index++)
    {
        bytes[index] = 0;
    }
}
HttpBody::HttpBody(BudgetLedger ledger, AllocationLease recordLease, const bool sensitive)
    : ledger(std::move(ledger)), recordLease(std::move(recordLease)), sensitive(sensitive)
{
}
HttpBody::~HttpBody()
{
    if (sensitive)
    {
        WipeBody(storage.get(), numBytes);
    }
}
Status HttpBody::Append(const unsigned char* bytes, const std::size_t count, const std::uint64_t limit, bool* exceededBodyLimit)
{
    const bool exceedsLimit = numBytes > limit || count > limit - numBytes;
    if (exceededBodyLimit)
    {
        *exceededBodyLimit = exceedsLimit;
    }
    if (exceedsLimit)
    {
        return Status::Error(StatusCode::ResourceExhausted, OperationStage::Processing, "Decoded HTTP body exceeds its explicit limit");
    }
    const auto required = numBytes + count;
    if (required > capacity)
    {
        const auto nextCapacity = static_cast<std::size_t>(std::min<std::uint64_t>(limit, std::max<std::uint64_t>(required, capacity == 0 ? 4096 : static_cast<std::uint64_t>(capacity) * 2)));
        const auto reserved = ledger.TryReserve(nextCapacity);
        if (!reserved.IsSuccess())
        {
            return reserved.GetStatus();
        }
        std::unique_ptr<unsigned char[]> next(new unsigned char[nextCapacity]);
        if (numBytes != 0)
        {
            std::memcpy(next.get(), storage.get(), numBytes);
        }
        storage.swap(next);
        if (sensitive)
        {
            WipeBody(next.get(), numBytes);
        }
        next.reset();
        storageLease = *reserved.GetValue();
        capacity = nextCapacity;
    }
    if (count != 0)
    {
        std::memcpy(storage.get() + numBytes, bytes, count);
    }
    numBytes = required;
    return Status::Ok();
}
const unsigned char* HttpBody::GetData() const noexcept
{
    return storage.get();
}
std::size_t HttpBody::GetNumBytes() const noexcept
{
    return numBytes;
}
} // namespace detail
} // namespace mapweaver
