#pragma once
#include <mapweaver/CrsCatalog.h>
#include <mapweaver/CrsSnapshot.h>
namespace mapweaver
{
namespace detail
{
struct CrsMetadataRecord;
}
/**
 * @brief 完整定义与显示元数据，不隐式授予当前二维画布资格。
 * @details getter引用借用此快照；跨线程及关闭后可读，最后释放前持续计量。
 * GetResolvedCrs单独给出正式解释结果；三维等可显示定义但不可被当作二维来源。
 */
class CrsMetadataSnapshot
{
  public:
    const CrsDefinition& GetDefinition() const noexcept;
    const std::string& GetName() const noexcept;
    const std::string& GetAuthorityIdentifier() const noexcept;
    const std::string& GetTypeName() const noexcept;
    const std::string& GetCelestialBodyName() const noexcept;
    const std::string& GetDatumName() const noexcept;
    const std::string& GetEllipsoidName() const noexcept;
    const std::string& GetProjectionMethodName() const noexcept;
    const std::string& GetCanonicalWkt() const noexcept;
    const std::string& GetDatabaseHash() const noexcept;
    const std::vector<CrsAxis>& GetAxes() const noexcept;
    const CrsAreaOfUse& GetAreaOfUse() const noexcept;
    Result<std::shared_ptr<const CrsSnapshot>> GetResolvedCrs() const;

  private:
    friend class detail::CrsResolver;
    explicit CrsMetadataSnapshot(std::shared_ptr<const detail::CrsMetadataRecord> record);
    std::shared_ptr<const detail::CrsMetadataRecord> record;
};
}
