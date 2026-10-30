#pragma once

#include <cstdint>

namespace mapweaver
{
/** @brief 能力解释的诊断等级；成功快照可以同时含有警告。 */
enum class WmsDiagnosticSeverity
{
    Information,
    Warning
};
/** @brief 稳定的诊断类别，不携带服务正文、地址或联系信息。 */
enum class WmsDiagnosticCode
{
    NonStandardServiceName,
    MissingTitle,
    InvalidBounds,
    ChildStyleOverride,
    DuplicateStyle,
    ConflictingStyle,
    InvalidLayerMetadata,
    InvalidInheritedMetadata,
    SafeVendorDoctype,
    RegisteredEsriCrsAlias ///< 服务误用EPSG前缀，按固定数据库中同编号ESRI定义解释，保留请求标识。
};
/** @brief 核心已经采取的处理；不能由UI自行据此恢复不可用选择。 */
enum class WmsDiagnosticAction
{
    PreservedWithWarning,
    DisplayLabelFallback,
    IgnoredField,
    UsedChildDeclaration,
    MergedEquivalent,
    DisabledCandidate
};
/** @brief 发生诊断的元数据字段类别。 */
enum class WmsDiagnosticField
{
    ServiceName,
    Title,
    Name,
    Style,
    Crs,
    Bounds,
    Dimension,
    RequestConstraint,
    Doctype
};
/**
 * @brief 可复制的结构化处理记录；仅依赖标准C++类型。
 * @details layerId为0表示来源级，其余只在所属来源内有效。相同节点、类别、
 * 字段与动作可合并为numOccurrences次；记录不包含自由原文。其存储随所属快照计量。
 */
struct WmsDiagnostic
{
    WmsDiagnosticSeverity severity = WmsDiagnosticSeverity::Warning;
    WmsDiagnosticCode code = WmsDiagnosticCode::InvalidLayerMetadata;
    WmsDiagnosticAction action = WmsDiagnosticAction::DisabledCandidate;
    std::uint64_t layerId = 0;
    WmsDiagnosticField field = WmsDiagnosticField::Name;
    std::uint64_t numOccurrences = 1;
};
} // namespace mapweaver
