#pragma once

#include <mapweaver/CrsDefinition.h>

namespace mapweaver_test
{
/** @brief 自有二维Mercator变体A：非零中央经线/偏移及非单位比例，不借最终名称猜实际callback。 */
inline mapweaver::CrsDefinition MercatorOperationDefinition()
{
    return {mapweaver::CrsDialect::Wkt, R"crs(PROJCRS["Fixture projected",BASEGEOGCRS["WGS 84",DATUM["World Geodetic System 1984",ELLIPSOID["WGS 84",6378137,298.257223563],ID["EPSG",6326]],ANGLEUNIT["degree",0.017453292519943295]],CONVERSION["Fixture Mercator",METHOD["Mercator (variant A)",ID["EPSG",9804]],PARAMETER["Latitude of natural origin",0,ANGLEUNIT["degree",0.017453292519943295],ID["EPSG",8801]],PARAMETER["Longitude of natural origin",11,ANGLEUNIT["degree",0.017453292519943295],ID["EPSG",8802]],PARAMETER["Scale factor at natural origin",0.9996,SCALEUNIT["unity",1],ID["EPSG",8805]],PARAMETER["False easting",3.25,LENGTHUNIT["metre",1],ID["EPSG",8806]],PARAMETER["False northing",-4.5,LENGTHUNIT["metre",1],ID["EPSG",8807]]],CS[Cartesian,2],AXIS["easting",east,ORDER[1]],AXIS["northing",north,ORDER[2]],LENGTHUNIT["metre",1]])crs"};
}
}
