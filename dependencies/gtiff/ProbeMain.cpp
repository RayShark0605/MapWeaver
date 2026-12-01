#include "ProbeRead.h"
#include "ResourceContext.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

bool CheckGtiffCandidate(const std::string& folder, const std::shared_ptr<const mapweaver::detail::ResourceBundle>& bundle, void* currentContext);

namespace
{
using Bytes = std::vector<std::uint8_t>;

Bytes Read(const std::string& filename)
{
    std::ifstream input(filename, std::ios::binary | std::ios::ate);
    if (!input || input.tellg() <= 0 || input.tellg() > 4 * 1024 * 1024)
    {
        return {};
    }
    input.seekg(0);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

bool CheckColors(const MapWeaverGtiffEvidence& observed, const std::string& kind)
{
    if (kind == "palette")
    {
        if (observed.colorRoles[0] != 2 || observed.paletteEntries != 256)
        {
            return false;
        }
        for (unsigned index = 0; index < 256; index++)
        {
            const auto* color = observed.palette[index];
            if (color[0] != (index * 3 + 10) % 256 || color[1] != (index * 5 + 17) % 256 || color[2] != (index * 7 + 21) % 256 || color[3] != 255)
            {
                return false;
            }
        }
        return true;
    }
    if (kind == "gray" || kind == "gray16")
    {
        return observed.colorRoles[0] == 1 && observed.sampleBytes == (kind == "gray16" ? 2 : 1);
    }
    if (observed.colorRoles[0] != 3 || observed.colorRoles[1] != 4 || observed.colorRoles[2] != 5 || (observed.bands == 4 && observed.colorRoles[3] != 6))
    {
        return false;
    }
    return static_cast<bool>(observed.associated) == (kind == "associated");
}

bool CheckPlacement(const MapWeaverGtiffEvidence& observed, const std::string& geo)
{
    if (geo == "none")
    {
        // 旁车含另一种有效坐标系和变换，不能凭空出现。
        return !observed.hasTransform && observed.epsg == 0;
    }
    if (!observed.hasTransform || observed.epsg != 4326 || static_cast<bool>(observed.point) != (geo == "point"))
    {
        return false;
    }
    const std::array<double, 6> grid = geo == "affine"  ? std::array<double, 6>{{120, 0.25, 0.0625, 40, 0.03125, -0.5}}
                                       : geo == "point" ? std::array<double, 6>{{119.875, 0.25, 0, 40.25, 0, -0.5}}
                                                        : std::array<double, 6>{{120, 0.25, 0, 40, 0, -0.5}};
    return std::equal(grid.begin(), grid.end(), observed.transform); // 所选单位均可由二进制浮点精确表示。
}
}

int main(const int count, char* arguments[])
{
    if (count != 3 || !MapWeaverGtiffProbeStart())
    {
        return 2;
    }
    mapweaver::ResourceLocations locations;
    locations.resourceDirectory = arguments[1];
    const auto bundle = mapweaver::detail::ResourceBundle::Open(locations, mapweaver::detail::BudgetLedger(64ULL << 20));
    if (!bundle.IsSuccess())
    {
        return 4;
    }
    const mapweaver::detail::GtiffResourceContext projection(*bundle.GetValue());
    if (!projection.Get())
    {
        return 5;
    }
    const std::string folder(arguments[2]);
    std::ifstream cases(folder + "/cases.txt");
    std::string name, kind, georef;
    int width = 0, height = 0, bands = 0, blockWidth = 0, blockHeight = 0;
    unsigned passed = 0, total = 0;
    while (cases >> name >> width >> height >> bands >> kind >> blockWidth >> blockHeight >> georef)
    {
        const auto input = Read(folder + "/" + name + ".tif");
        Bytes pixels(static_cast<std::size_t>(width) * height * bands * (kind == "gray16" ? 2 : 1));
        MapWeaverGtiffEvidence observed{};
        const bool read = MapWeaverGtiffProbeRead(projection.Get(), input.data(), input.size(), &observed, pixels.data(), pixels.size()) != 0;
        const bool dimensions = observed.width == width && observed.height == height && observed.bands == bands && observed.blockWidth == blockWidth && observed.blockHeight == blockHeight;
        const bool colors = CheckColors(observed, kind);
        const bool placement = CheckPlacement(observed, georef);
        bool correctPixels = false;
        if (kind == "jpeg" && read)
        {
            const std::array<int, 3> left{{186, 61, 39}}, right{{38, 174, 128}};
            correctPixels = true;
            for (int sample = 0; sample < 2; sample++)
            {
                const auto& color = sample ? right : left;
                const auto* at = pixels.data() + (16 * width + (sample ? 51 : 12)) * 3;
                for (unsigned channel = 0; channel < color.size(); channel++)
                {
                    if (std::abs(static_cast<int>(at[channel]) - color[channel]) > 5)
                    {
                        correctPixels = false;
                    }
                }
            }
        }
        else
        {
            correctPixels = pixels == Read(folder + "/" + name + ".raw");
        }
        total++;
        if (read && dimensions && colors && placement && correctPixels && !observed.numWarnings)
        {
            passed++;
        }
        std::cout << name << " read=" << read << " size=" << dimensions << " color=" << colors << " samples=" << correctPixels << " georeference=" << placement << " EPSG=" << observed.epsg
                  << " class=" << kind << " block=" << observed.blockWidth << "x" << observed.blockHeight << " warnings=" << observed.numWarnings << std::endl;
    }
    // 不调用 GDAL 的通用探测器来解释另一个格式。即使请求成功，只要正文不是 GTiff 就失败。
    MapWeaverGtiffEvidence rejected{};
    std::uint8_t target[16]{};
    const std::uint8_t other[] = "P5\n1 1\n255\nA";
    const bool rejectedForeign = !MapWeaverGtiffProbeRead(projection.Get(), other, sizeof(other) - 1, &rejected, target, sizeof(target));
    const bool guards = CheckGtiffCandidate(folder, *bundle.GetValue(), projection.Get());
    MapWeaverGtiffProbeEnd();
    std::cout << "C++14 in-memory GTiff: " << passed << "/" << total << "; non-TIFF rejected=" << rejectedForeign << std::endl;
    return passed == 7 && total == 7 && rejectedForeign && guards ? 0 : 3;
}
