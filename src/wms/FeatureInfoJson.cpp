#include "FeatureInfo.h"
#include "../service/ServiceJson.h"

namespace mapweaver
{
namespace detail
{
using namespace servicejson;
namespace
{
bool Feature(const Tree& reader, const Node& node, IdentifyRecord& record)
{
    const auto* const type = reader.Field(node, "type");
    const auto* const geometry = reader.Field(node, "geometry");
    const auto* const properties = reader.Field(node, "properties");
    if (!type || type->kind != Kind::String || type->value != "Feature" || !properties || (properties->kind != Kind::Object && properties->kind != Kind::Null) || !geometry || (geometry->kind != Kind::Object && geometry->kind != Kind::Null))
    {
        return false;
    }
    if (geometry->kind == Kind::Object)
    {
        const auto* const shape = reader.Field(*geometry, "type");
        if (!shape || shape->kind != Kind::String)
        {
            return false;
        }
        const bool collection = shape->value == "GeometryCollection";
        const auto* const definition = reader.Field(*geometry, collection ? "geometries" : "coordinates");
        if (!definition || definition->kind != Kind::Array || (!collection && shape->value != "Point" && shape->value != "MultiPoint" && shape->value != "LineString" && shape->value != "MultiLineString" && shape->value != "Polygon" && shape->value != "MultiPolygon"))
        {
            return false;
        }
    }
    if (const auto* id = reader.Field(node, "id"))
    {
        if (id->kind != Kind::String && id->kind != Kind::Number)
        {
            return false;
        }
        record.id = id->value;
    }
    record.propertiesNull = properties->kind == Kind::Null;
    for (const auto& entry : properties->members)
    {
        const auto& value = reader.nodes[entry.second];
        IdentifyField field;
        field.name = entry.first;
        field.kind = value.kind == Kind::Null ? IdentifyValueKind::Null : value.kind == Kind::Number ? IdentifyValueKind::Number
                                                                      : value.kind == Kind::Boolean  ? IdentifyValueKind::Boolean
                                                                      : value.kind == Kind::String   ? IdentifyValueKind::Text
                                                                                                     : IdentifyValueKind::NestedJson;
        if (field.kind == IdentifyValueKind::NestedJson)
        {
            reader.AppendJson(value, field.value);
        }
        else if (field.kind != IdentifyValueKind::Null)
        {
            field.value = value.value;
        }
        record.fields.push_back(std::move(field));
    }
    return true;
}
}
Status InterpretInfoJson(const std::string& text, IdentifyLayerResult& layer, const WorkContext& context, const BudgetLimits& limits)
{
    Tree reader;
    const auto parsed = reader.Parse(reinterpret_cast<const std::uint8_t*>(text.data()), text.size(), context, limits);
    if (!parsed.IsSuccess())
    {
        return parsed;
    }
    const auto& root = reader.nodes.front();
    const auto* const type = reader.Field(root, "type");
    const bool collection = type && type->kind == Kind::String && type->value == "FeatureCollection";
    const auto* const features = reader.Field(root, "features");
    if (!type || (collection && (!features || features->kind != Kind::Array)))
    {
        layer.content = IdentifyContent::Text;
        return Status::Ok();
    }
    const auto count = collection ? features->children.size() : 1;
    for (std::size_t index = 0; index < count; index++)
    {
        if (context.IsStopRequested())
        {
            return context.GetStopStatus();
        }
        IdentifyRecord record;
        if (!Feature(reader, collection ? reader.nodes[features->children[index]] : root, record))
        {
            layer.records.clear();
            layer.content = IdentifyContent::Text;
            return Status::Ok();
        }
        layer.records.push_back(std::move(record));
    }
    layer.content = layer.records.empty() ? IdentifyContent::Empty : IdentifyContent::Features;
    return Status::Ok();
}
}
}
