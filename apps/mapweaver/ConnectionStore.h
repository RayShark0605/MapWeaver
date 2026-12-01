#pragma once

#include <mapweaver/WmsConnectionSpec.h>
#include <QByteArray>
#include <QString>
#include <QUuid>
#include <QVector>
#include <memory>
#include <optional>
#include "ConnectionAuthProfile.h"
#include "XyzConnectionProfile.h"

class QLockFile;

namespace mapweaver
{
namespace app
{
namespace detail
{
class ConnectionFileOperations;
class ConnectionStoreAccess;
}

/** @brief 应用目录中的协议类别，不表示相应地图后端已经实现。 */
enum class ConnectionProtocol
{
    Wms,
    Wmts,
    Xyz,
    ArcGisRest
};

/** @brief 拥有连接配置的值；编辑此值不会修改已创建的核心来源。 */
struct ConnectionRecord
{
    QUuid id;
    QString name;
    ConnectionProtocol protocol = ConnectionProtocol::Wms;
    QString url;
    WmsVersion preferredVersion = WmsVersion::V130;
    bool allowHttp = true; ///< 兼容旧目录字段；正式应用始终接受HTTP/HTTPS入口。
    std::vector<CrsAliasBinding> crsAliases;
    int xyzMinZoom = 0; ///< XYZ 预设可请求的最小级别。
    int xyzMaxZoom = 18; ///< XYZ 预设可请求的最大级别；旧连接使用预设缺省值。
    std::optional<ConnectionAuthProfile> authProfile; ///< 不包含密码/密钥；无此项为匿名。
    std::optional<XyzConnectionProfile> xyzProfile; ///< 缺省沿用旧 3857 配置；不存在时不在连接文件写入额外字段。
    int defaultServiceDpi = 0; ///< 0 使用协议缺省；正数仅作 WMS GeoServer 或 ArcGIS MapServer 新图层的制图 DPI。
    std::vector<std::string> signedImageTargetRoots; ///< 仅保存 ArcGIS 当次签名图像的附加非秘密目标范围，不保存签名引用。

    /** @brief 在调用者已确认WMS类别后复制为核心输入，不联网或验证后端可用性。 */
    WmsConnectionSpec ToWmsConnection() const;
    CrsDefinition GetXyzCrsDefinition() const;
    XyzSourceSpec ToXyzSource(std::shared_ptr<const CrsSnapshot> crs, std::shared_ptr<ConnectionAuthentication> identity = {}) const;
};

enum class StoreCode
{
    Ok,
    InvalidInput,
    NotFound,
    IoError,
    FileTooLarge,
    CorruptData,
    UnsupportedSchema,
    Conflict,
    ReadOnly
};

/** @brief 成功编辑不等于落盘；persisted仅在成功载入有效已有文件或保存成功时为true。 */
struct StoreResult
{
    StoreCode code = StoreCode::Ok;
    QString diagnostic;
    bool persisted = false;

    bool IsSuccess() const noexcept;
};

/**
 * @brief 官方应用的UTF-8 JSON目录，只在所属GUI线程调用，不属于CoreSdk接口。
 * @details Load只读取指定文件；缺文件不创建配置或父目录。Save才明确创建并原子替换。
 * 长期写锁与加载基线防止合作写者冲突；损坏/未知结构禁止覆盖，内存临时编辑仍可保留。
 * XYZ模板保持原文，存储不执行模板展开或证明其后端可用；使用时仍须对应协议准入。
 * 返回的记录引用到下次修改或析构为止有效，不得并发访问；诊断不回显地址或私人路径。
 */
class ConnectionStore
{
public:
    ConnectionStore();
    ~ConnectionStore();
    ConnectionStore(const ConnectionStore&) = delete;
    ConnectionStore& operator=(const ConnectionStore&) = delete;

    /** @brief 读取明确路径；相对路径相对当前工作目录解析，未知/损坏不部分替换旧内存。 */
    StoreResult Load(const QString& path);
    /** @brief 明确保存；成功同时返回IsSuccess和persisted，失败保留dirty和原文件。 */
    StoreResult Save();
    const QVector<ConnectionRecord>& GetConnections() const noexcept; ///< 引用在下次修改前有效。
    bool IsDirty() const noexcept; ///< 是否存在尚未成功保存的内存编辑；不是文件存在标志。
    /** @brief 只读检查全类别名称冲突；按身份排除自身，保留旧目录中未改名的既有记录。 */
    StoreResult ValidateConnectionName(const ConnectionRecord& connection) const;
    /** @brief 只修改内存，拒绝不合法值、重复身份及全类别同名；成功结果的persisted仍为false。 */
    StoreResult AddConnection(const ConnectionRecord& connection);
    /** @brief 按随机身份替换内存值，不改核心已加载来源或隐式写盘。 */
    StoreResult UpdateConnection(const ConnectionRecord& connection);
    /** @brief 仅移除目录内存记录；未知身份失败，不撤销核心已持有来源。 */
    StoreResult RemoveConnection(const QUuid& id);

private:
    friend class detail::ConnectionStoreAccess;
    QString path;
    QVector<ConnectionRecord> connections;
    QByteArray baselineHash;
    bool baselineExists = false;
    bool dirty = false;
    StoreCode blockedSave = StoreCode::ReadOnly;
    std::unique_ptr<QLockFile> lock;
    std::shared_ptr<detail::ConnectionFileOperations> fileOperations;
};

/** @brief WMS/WMTS共用根0，XYZ根1，ArcGIS REST根2；非法枚举返回-1。 */
int GetConnectionRoot(ConnectionProtocol protocol) noexcept;
QString GetConnectionProtocolName(ConnectionProtocol protocol);
} // namespace app
} // namespace mapweaver
