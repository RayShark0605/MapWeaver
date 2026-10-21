#include "Sha256.h"

namespace mapweaver
{
namespace detail
{
namespace
{
std::uint32_t RotateRight(const std::uint32_t value, const unsigned count) noexcept
{
    return (value >> count) | (value << (32 - count));
}
const std::array<std::uint32_t, 64> roundConstants{{0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
                                                    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
                                                    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
                                                    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
                                                    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
                                                    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
                                                    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
                                                    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2}};
} // namespace

void Sha256::Transform() noexcept
{
    std::array<std::uint32_t, 64> words{};
    for (std::size_t index = 0; index < 16; index++)
    {
        const auto offset = index * 4;
        words[index] = (static_cast<std::uint32_t>(buffer[offset]) << 24) | (static_cast<std::uint32_t>(buffer[offset + 1]) << 16) | (static_cast<std::uint32_t>(buffer[offset + 2]) << 8) | buffer[offset + 3];
    }
    for (std::size_t index = 16; index < words.size(); index++)
    {
        const auto first = RotateRight(words[index - 15], 7) ^ RotateRight(words[index - 15], 18) ^ (words[index - 15] >> 3);
        const auto second = RotateRight(words[index - 2], 17) ^ RotateRight(words[index - 2], 19) ^ (words[index - 2] >> 10);
        words[index] = words[index - 16] + first + words[index - 7] + second;
    }
    auto working = state;
    for (std::size_t index = 0; index < words.size(); index++)
    {
        const auto sigma = RotateRight(working[4], 6) ^ RotateRight(working[4], 11) ^ RotateRight(working[4], 25);
        const auto choose = (working[4] & working[5]) ^ (~working[4] & working[6]);
        const auto first = working[7] + sigma + choose + roundConstants[index] + words[index];
        const auto upperSigma = RotateRight(working[0], 2) ^ RotateRight(working[0], 13) ^ RotateRight(working[0], 22);
        const auto majority = (working[0] & working[1]) ^ (working[0] & working[2]) ^ (working[1] & working[2]);
        for (std::size_t position = 7; position > 0; position--)
        {
            working[position] = working[position - 1];
        }
        working[4] += first;
        working[0] = first + upperSigma + majority;
    }
    for (std::size_t index = 0; index < state.size(); index++)
    {
        state[index] += working[index];
    }
}

void Sha256::Update(const unsigned char* bytes, const std::size_t numBytes) noexcept
{
    numInputBytes += numBytes;
    for (std::size_t index = 0; index < numBytes; index++)
    {
        buffer[numBuffered++] = bytes[index];
        if (numBuffered == buffer.size())
        {
            Transform();
            numBuffered = 0;
        }
    }
}

std::string Sha256::Finish()
{
    const auto numBits = numInputBytes * 8;
    const unsigned char marker = 0x80;
    const unsigned char zero = 0;
    Update(&marker, 1);
    while (numBuffered != 56)
    {
        Update(&zero, 1);
    }
    std::array<unsigned char, 8> length{};
    for (std::size_t index = 0; index < length.size(); index++)
    {
        length[index] = static_cast<unsigned char>(numBits >> (56 - index * 8));
    }
    Update(length.data(), length.size());
    const char digits[] = "0123456789abcdef";
    std::string result(64, '0');
    for (std::size_t index = 0; index < 32; index++)
    {
        const auto byte = static_cast<unsigned char>(state[index / 4] >> (24 - (index % 4) * 8));
        result[index * 2] = digits[byte >> 4];
        result[index * 2 + 1] = digits[byte & 15];
    }
    return result;
}
} // namespace detail
} // namespace mapweaver
