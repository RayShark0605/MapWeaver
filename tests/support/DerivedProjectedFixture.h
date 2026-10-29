#pragma once

#include <mapweaver/CrsDefinition.h>
#include <string>
#include <utility>

namespace mapweaver_test
{
/** @brief 自有二维派生投影夹具；可分别改变底座与仿射偏移，不借名称或整CRS权威声明。 */
inline mapweaver::CrsDefinition DerivedProjectedDefinition(const std::string& baseLongitude = "3", const std::string& offsetX = "3")
{
    std::string text = R"crs(DERIVEDPROJCRS["Fixture affine projected CRS",
BASEPROJCRS["WGS 84 / UTM zone 31N",BASEGEOGCRS["WGS 84",DATUM["World Geodetic System 1984",ELLIPSOID["WGS 84",6378137,298.257223563,LENGTHUNIT["metre",1]],ID["EPSG",6326]],PRIMEM["Greenwich",0,ANGLEUNIT["degree",0.017453292519943295]]],
CONVERSION["UTM zone 31N",METHOD["Transverse Mercator",ID["EPSG",9807]],PARAMETER["Latitude of natural origin",0,ANGLEUNIT["degree",0.017453292519943295],ID["EPSG",8801]],PARAMETER["Longitude of natural origin",__BASE_LONGITUDE__,ANGLEUNIT["degree",0.017453292519943295],ID["EPSG",8802]],PARAMETER["Scale factor at natural origin",0.9996,SCALEUNIT["unity",1],ID["EPSG",8805]],PARAMETER["False easting",500000,LENGTHUNIT["metre",1],ID["EPSG",8806]],PARAMETER["False northing",0,LENGTHUNIT["metre",1],ID["EPSG",8807]]]],
DERIVINGCONVERSION["Fixture affine",METHOD["Affine parametric transformation",ID["EPSG",9624]],PARAMETER["A0",__OFFSET_X__,LENGTHUNIT["metre",1],ID["EPSG",8623]],PARAMETER["A1",2,SCALEUNIT["coefficient",1],ID["EPSG",8624]],PARAMETER["A2",0.5,SCALEUNIT["coefficient",1],ID["EPSG",8625]],PARAMETER["B0",-4,LENGTHUNIT["metre",1],ID["EPSG",8639]],PARAMETER["B1",0,SCALEUNIT["coefficient",1],ID["EPSG",8640]],PARAMETER["B2",4,SCALEUNIT["coefficient",1],ID["EPSG",8641]]],
CS[Cartesian,2],AXIS["easting",east,ORDER[1],LENGTHUNIT["metre",1]],AXIS["northing",north,ORDER[2],LENGTHUNIT["metre",1]]])crs";
    const std::string longitudeMarker = "__BASE_LONGITUDE__";
    const std::string offsetMarker = "__OFFSET_X__";
    text.replace(text.find(longitudeMarker), longitudeMarker.size(), baseLongitude);
    text.replace(text.find(offsetMarker), offsetMarker.size(), offsetX);
    return {mapweaver::CrsDialect::Wkt, std::move(text)};
}
}
