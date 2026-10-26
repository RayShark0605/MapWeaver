#include "warp/OperationMemory.h"
#include "warp/native/OperationText.h"
#include "../support/NumericEdgeInputs.h"
#include <cfenv>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace osgeo
{
namespace proj
{
namespace internal
{
double c_locale_stod(const std::string& text, bool& success);
std::string toString(int value);
std::string toString(double value, int precision);
}
}
}

std::uint64_t GetBits(const double value)
{
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

double FromBits(const std::uint64_t bits)
{
    double value = 0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

int main()
{
    using namespace mapweaver::detail;
    const int originalMode = std::fegetround();
    const BudgetLedger ledger(131072);
    const OperationMemoryDomain domain(ledger);
    const auto baseline = ledger.GetUsedBytes();
    const std::uint64_t edges[] = {0, 0x8000000000000000ULL, 1, 0x8000000000000001ULL, 0x000fffffffffffffULL, 0x0010000000000000ULL, 0x7fefffffffffffffULL, 0xffefffffffffffffULL, 0x3ff0000000000000ULL, 0x3fefffffffffffffULL, 0x3fffffffffffffffULL, 0x7ff0000000000000ULL, 0xfff0000000000000ULL, 0x7ff8000000000000ULL, 0xfff8000000000000ULL, 0x7ff0000000000001ULL, 0xfff0000000000001ULL};
    std::vector<double> values;
    for (const auto bits : edges)
    {
        values.push_back(FromBits(bits));
    }
    std::uint64_t state = 0x2a0761d6478bd642ULL;
    for (std::size_t index = 0; index < 1024; index++)
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        values.push_back(FromBits(state));
    }
    std::vector<std::string> inputs = {" +1.25e+02", "\t-1e-3", " 1e+0 ", " 1e+0\t", " +-1e0", " nan", " inf", " 0x1p+0", " -0.00000000000000", std::string(" 1.0e0\0", 7), " 4.9406564584124654e-324", " 2.4703282292062327e-324", " 1e-999", " 1e309", " 0e-999", " 0x.8", " 0x", " 0x1p", " 0x1.fffffffffffff8p+1023", " 0x1p-1075", " 0x1p-99999"};
    for (const auto value : values)
    {
        char buffer[2048]{};
        const auto converted = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general, 17);
        if (converted.ec != std::errc())
        {
            return 9;
        }
        inputs.push_back(" " + std::string(buffer, converted.ptr));
    }
    inputs.push_back(" " + std::string(2048, '0') + "1.25e2");
    inputs.push_back(" 0." + std::string(1200, '0') + "1e1200");
    inputs.push_back(" 0." + std::string(6000, '0') + "1e6001");
    inputs.push_back(" 1" + std::string(6000, '0') + "e-6000");
    inputs.push_back(" 0x0." + std::string(2000, '0') + "1p8004");
    inputs.push_back(" 0x1" + std::string(2000, '0') + "p-8000");
    inputs.push_back(" 1." + std::string(767, '0') + "1");
    inputs.push_back(" " + std::string(65520, '0') + "1e0");
    inputs.push_back(" 0e99999999999999999999999999999999999999999");
    inputs.push_back(" -0x0p-99999999999999999999999999999999999999999");
    for (const char* const input : numericEdgeInputs)
    {
        inputs.push_back(" " + std::string(input));
        inputs.push_back(" -" + std::string(input));
    }
    for (int exponent = -350; exponent <= -308; exponent++)
    {
        for (const std::string coefficient : {"1", "5", "9", "12345678901234567"})
        {
            for (const std::string sign : {"", "-"})
            {
                inputs.push_back(" " + sign + coefficient + "e" + std::to_string(exponent));
            }
        }
    }
    for (int exponent = -1160; exponent <= -1010; exponent++)
    {
        for (const std::string coefficient : {"1", "8", "f", "10", "10000000000000", "100000000000001", "800000000000001", "ffffffffffffff1"})
        {
            for (const std::string sign : {"", "-"})
            {
                inputs.push_back(" " + sign + "0x" + coefficient + "p" + std::to_string(exponent));
            }
        }
    }
    for (const std::string coefficient : {"1fffffffffffff", "1fffffffffffff1", "1fffffffffffff7", "1fffffffffffff8", "1ffffffffffffff", "20000000000000"})
    {
        for (const std::string sign : {"", "-"})
        {
            inputs.push_back(" " + sign + "0x" + coefficient + "p971");
        }
    }
    for (int exponent = -1085; exponent <= -1070; exponent++)
    {
        for (const std::string coefficient : {"1fffffffffffff", "3fffffffffffff", "7fffffffffffff", "ffffffffffffff", "ffffffffffffff1"})
        {
            for (const std::string sign : {"", "-"})
            {
                inputs.push_back(" " + sign + "0x" + coefficient + "p" + std::to_string(exponent));
            }
        }
    }
    for (const std::string integer : {"0", "1", "2", "3", "17", "4503599627370496", "9007199254740991", "9007199254740992"})
    {
        for (std::size_t numZeros = 0; numZeros < 65; numZeros++)
        {
            for (const char digit : {'1', '5', '9'})
            {
                inputs.push_back(" " + integer + "." + std::string(numZeros, '0') + digit);
                inputs.push_back(" -" + integer + "." + std::string(numZeros, '0') + digit);
            }
        }
    }
    for (const std::string fraction : {"994140625", "998046875", "123046875", "5", "25", "125", "0625", "0009765625"})
    {
        inputs.push_back(" 17592186044416." + fraction);
        inputs.push_back(" -17592186044416." + fraction);
    }
    for (std::size_t index = 0; index < 2048; index++)
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        const auto numDigits = 1 + state % 820;
        const int exponent = static_cast<int>((state >> 16) % 1800) - 900;
        std::string coefficient;
        for (std::size_t digit = 0; digit < numDigits; digit++)
        {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            coefficient += static_cast<char>('0' + state % 10);
        }
        inputs.push_back(" " + coefficient + "e" + std::to_string(exponent));
        inputs.push_back(" -" + coefficient + "e" + std::to_string(exponent));
    }
    for (const std::size_t numZeros : {36, 37, 766, 767, 768, 769, 1200, 2048})
    {
        for (const char lastDigit : {'0', '1', '5', '8', '9'})
        {
            for (const std::string sign : {"", "-"})
            {
                inputs.push_back(" " + sign + "1." + std::string(numZeros, '0') + lastDigit + "1");
                inputs.push_back(" " + sign + "0x1." + std::string(numZeros, '0') + lastDigit + "1p0");
            }
        }
    }
    const char alphabet[] = {'0', '1', '9', '.', '+', '-', 'e', 'E', 'p', 'P', 'x', 'X', ' ', '\t', '\0', static_cast<char>(0x80)};
    std::size_t numCombinations = 1;
    for (std::size_t numCharacters = 0; numCharacters <= 4; numCharacters++)
    {
        for (std::size_t ordinal = 0; ordinal < numCombinations; ordinal++)
        {
            std::string input(numCharacters + 1, ' ');
            std::size_t digits = ordinal;
            for (std::size_t position = 0; position < numCharacters; position++)
            {
                input[position + 1] = alphabet[digits % sizeof(alphabet)];
                digits /= sizeof(alphabet);
            }
            inputs.push_back(input);
        }
        numCombinations *= sizeof(alphabet);
    }
    const int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    const int precisions[] = {-1, 0, 1, 2, 6, 14, 15, 17, 100, 767, 768, 1073, 1074, 1075};
    std::size_t numParsed = 0;
    std::size_t numFormatted = 0;
    std::size_t numReparsed = 0;
    std::size_t numIntegers = 0;
    std::size_t numMismatches = 0;
    for (const int mode : modes)
    {
        if (std::fesetround(mode) != 0)
        {
            return 9;
        }
        for (const auto& input : inputs)
        {
            bool expectedValid = false;
            const double expected = osgeo::proj::internal::c_locale_stod(input, expectedValid);
            double actual = 7;
            bool actualValid = false;
            OperationScope scope(domain.GetProvider(), {});
            const auto status = ParseOperationSlowDouble(input.data(), input.size(), &actual, &actualValid);
            if (status != OperationStatus::Ok || actualValid != expectedValid || GetBits(actual) != GetBits(expected) || ledger.GetUsedBytes() != baseline)
            {
                numMismatches++;
                if (numMismatches <= 16)
                {
                    std::fprintf(stderr, "PARSE_MISMATCH mode=%d index=%zu bytes=%zu expectedValid=%d actualValid=%d expected=%016llx actual=%016llx status=%u input=%s\n", mode, numParsed, input.size(), expectedValid ? 1 : 0, actualValid ? 1 : 0, static_cast<unsigned long long>(GetBits(expected)), static_cast<unsigned long long>(GetBits(actual)), static_cast<unsigned int>(status), input.c_str());
                }
            }
            numParsed++;
        }
        for (const double value : values)
        {
            for (const int precision : precisions)
            {
                const auto expected = osgeo::proj::internal::toString(value, precision);
                char actual[2048]{};
                std::size_t numBytes = 0;
                OperationScope scope(domain.GetProvider(), {});
                const auto status = FormatOperationDouble(value, precision, actual, sizeof(actual), &numBytes);
                if (status != OperationStatus::Ok || expected != actual || numBytes != expected.size() || std::fegetround() != mode || ledger.GetUsedBytes() != baseline)
                {
                    numMismatches++;
                    if (numMismatches <= 16)
                    {
                        std::fprintf(stderr, "FORMAT_MISMATCH mode=%d bits=%016llx precision=%d expected=%s actual=%s status=%u\n", mode, static_cast<unsigned long long>(GetBits(value)), precision, expected.c_str(), actual, static_cast<unsigned int>(status));
                    }
                }
                bool expectedValid = false;
                const double expectedReparsed = osgeo::proj::internal::c_locale_stod(" " + expected, expectedValid);
                const std::string actualInput = " " + std::string(actual);
                double actualReparsed = 7;
                bool actualValid = false;
                const auto reparseStatus = ParseOperationSlowDouble(actualInput.data(), actualInput.size(), &actualReparsed, &actualValid);
                if (reparseStatus != OperationStatus::Ok || expectedValid != actualValid || GetBits(expectedReparsed) != GetBits(actualReparsed) || ledger.GetUsedBytes() != baseline)
                {
                    numMismatches++;
                    if (numMismatches <= 16)
                    {
                        std::fprintf(stderr, "REPARSE_MISMATCH mode=%d bits=%016llx precision=%d expectedValid=%d actualValid=%d expected=%016llx actual=%016llx\n", mode, static_cast<unsigned long long>(GetBits(value)), precision, expectedValid ? 1 : 0, actualValid ? 1 : 0, static_cast<unsigned long long>(GetBits(expectedReparsed)), static_cast<unsigned long long>(GetBits(actualReparsed)));
                    }
                }
                numReparsed++;
                numFormatted++;
            }
        }
        for (const int value : {(std::numeric_limits<int>::min)(), -1001, -1, 0, 1, 1001, (std::numeric_limits<int>::max)()})
        {
            const auto expected = osgeo::proj::internal::toString(value);
            char actual[32]{};
            std::size_t numBytes = 0;
            OperationScope scope(domain.GetProvider(), {});
            if (FormatOperationInteger(value, actual, sizeof(actual), &numBytes) != OperationStatus::Ok || expected != actual || numBytes != expected.size())
            {
                numMismatches++;
                if (numMismatches <= 16)
                {
                    std::fprintf(stderr, "INTEGER_MISMATCH mode=%d value=%d expected=%s actual=%s\n", mode, value, expected.c_str(), actual);
                }
            }
            numIntegers++;
        }
    }
    if (std::fesetround(originalMode) != 0)
    {
        return 9;
    }
    std::printf("RESULT passed=%d parsed=%zu formatted=%zu reparsed=%zu integers=%zu mismatches=%zu qualifier=NotQualified\n", numMismatches == 0 ? 1 : 0, numParsed, numFormatted, numReparsed, numIntegers, numMismatches);
    return numMismatches == 0 ? 0 : 2;
}
