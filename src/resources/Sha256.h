#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace mapweaver
{
namespace detail
{
// 项目自有流式SHA-256；不读文件、不分配与输入长度成比例的缓冲。
class Sha256
{
public:
    void Update(const unsigned char* bytes, std::size_t numBytes) noexcept;
    std::string Finish();

private:
    void Transform() noexcept;
    std::array<std::uint32_t, 8> state{{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}};
    std::array<unsigned char, 64> buffer{};
    std::uint64_t numInputBytes = 0;
    std::size_t numBuffered = 0;
};
} // namespace detail
} // namespace mapweaver
