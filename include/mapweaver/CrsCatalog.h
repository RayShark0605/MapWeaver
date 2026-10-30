#pragma once
#include <memory>
#include <string>
#include <vector>
namespace mapweaver
{
namespace detail
{
class CrsResolver;
struct CrsCatalogRecord;
}
/** @brief 目录类别，不表示当前来源到该CRS有可用变换。 */
enum class CrsCatalogKind
{
    Geographic2D,
    Projected,
    Engineering,
    Other
};
/** @brief CRS声明的地理适用域，经纬度单位为度；西大于东表示跨反经线。 */
struct CrsAreaOfUse
{
    bool hasBounds = false;
    std::string name;
    double westLongitudeDegrees = 0.0;
    double southLatitudeDegrees = 0.0;
    double eastLongitudeDegrees = 0.0;
    double northLatitudeDegrees = 0.0;
};
/** @brief 固定数据库的一条轻量目录值；不包含所有WKT，也不授予场景准入。 */
struct CrsCatalogEntry
{
    std::string identifier;
    std::string authority;
    std::string code;
    std::string name;
    std::string typeName;
    std::string celestialBodyName;
    CrsCatalogKind kind = CrsCatalogKind::Other;
    bool deprecated = false;
    CrsAreaOfUse areaOfUse;
};
/** @brief authority为空时枚举全部权威的水平候选；已弃用项默认不列出。 */
struct CrsCatalogQuery
{
    std::string authority;
    bool includeDeprecated = false;
};
/** @brief 拥有轻量目录的不可变快照，可跨线程读取及在Runtime关闭后保留，持续计量至最后释放。 */
class CrsCatalogSnapshot
{
  public:
    const std::vector<CrsCatalogEntry>& GetEntries() const noexcept;
    const std::string& GetDatabaseHash() const noexcept;

  private:
    friend class detail::CrsResolver;
    explicit CrsCatalogSnapshot(std::shared_ptr<const detail::CrsCatalogRecord> record);
    std::shared_ptr<const detail::CrsCatalogRecord> record;
};
}
