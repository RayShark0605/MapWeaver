#include "ArcGisProvider.h"

namespace mapweaver
{
namespace detail
{
namespace
{
using namespace servicejson;
IdentifyField Attribute(const Tree& tree, const std::string& name, const Node& node)
{
    IdentifyField result;
    result.name = name;
    result.kind = node.kind == Kind::Null ? IdentifyValueKind::Null : node.kind == Kind::String ? IdentifyValueKind::Text : node.kind == Kind::Boolean ? IdentifyValueKind::Boolean : node.kind == Kind::Number ? IdentifyValueKind::Number : IdentifyValueKind::NestedJson;
    if (result.kind == IdentifyValueKind::NestedJson)
    {
        tree.AppendJson(node, result.value);
    }
    else if (result.kind != IdentifyValueKind::Null)
    {
        result.value = node.value;
    }
    return result;
}
void Attributes(const Tree& tree, const Node& node, IdentifyRecord& record)
{
    for (const auto& property : node.members)
    {
        const auto& value = tree.nodes[property.second];
        record.fields.push_back(Attribute(tree, property.first, value));
        if ((property.first == "OBJECTID" || property.first == "ObjectID") && record.id.empty() && (value.kind == Kind::Number || value.kind == Kind::String))
        {
            record.id = value.value;
        }
    }
}
}
Status ArcGisProvider::ReadIdentify(const HttpResponse& response, IdentifyLayerResult& layer, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    using namespace servicejson;
    Tree tree;
    const auto status = ArcReadJson(response, tree, ledger, context, limits);
    if (!status.IsSuccess())
    {
        return status;
    }
    const auto& root = tree.nodes.front();
    const auto bad = [] { return ArcGisError(StatusCode::UnexpectedResponse, "ArcGIS 点选返回的结构与服务类型不符"); };
    if (layer.source->GetArcGisSelection()->source->GetKind() == ArcGisResourceKind::MapServer)
    {
        const auto* results = tree.Array(root, "results");
        if (!results)
        {
            return bad();
        }
        for (const auto index : results->children)
        {
            if (context.IsStopRequested())
            {
                return context.GetStopStatus();
            }
            const auto& item = tree.nodes[index];
            const auto* attributes = tree.Object(item, "attributes");
            std::int64_t id;
            if (!attributes || !tree.Integer(item, "layerId", id) || id < 0)
            {
                return bad();
            }
            IdentifyRecord record;
            for (const auto key : {"layerId", "layerName", "displayFieldName", "value"})
            {
                if (const auto* field = tree.Field(item, key))
                {
                    record.fields.push_back(Attribute(tree, std::string("MapServer.") + key, *field));
                }
            }
            Attributes(tree, *attributes, record);
            layer.records.push_back(std::move(record));
        }
    }
    else
    {
        const auto* value = tree.Field(root, "value");
        const auto* props = tree.Object(root, "properties");
        if (!value && !(props && tree.Field(*props, "Values")))
        {
            return bad();
        }
        IdentifyRecord pixel;
        if (value)
        {
            pixel.fields.push_back(Attribute(tree, "value", *value));
        }
        if (props)
        {
            Attributes(tree, *props, pixel);
        }
        if (const auto* location = tree.Field(root, "location"))
        {
            pixel.fields.push_back(Attribute(tree, "location", *location));
        }
        layer.records.push_back(std::move(pixel));
        const auto* catalog = tree.Field(root, "catalogItems");
        if (catalog && catalog->kind != Kind::Null)
        {
            const auto* features = tree.Array(*catalog, "features");
            if (!features)
            {
                return bad();
            }
            for (const auto index : features->children)
            {
                if (context.IsStopRequested())
                {
                    return context.GetStopStatus();
                }
                const auto* attributes = tree.Object(tree.nodes[index], "attributes");
                if (!attributes)
                {
                    return bad();
                }
                IdentifyRecord entry;
                Attributes(tree, *attributes, entry);
                layer.records.push_back(std::move(entry));
            }
        }
    }
    layer.content = layer.records.empty() ? IdentifyContent::Empty : IdentifyContent::Features;
    return Status::Ok();
}
}
}
