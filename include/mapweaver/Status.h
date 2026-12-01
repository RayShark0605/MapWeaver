#pragma once

#include <string>

namespace mapweaver
{
/** @brief 业务状态码；成功与无效参数不是空值或布尔值的别名。 */
enum class StatusCode
{
    Ok,
    InvalidArgument,
    NotReady,
    Closed,
    NoScene,
    QueueFull,
    ResourceExhausted,
    IdentityExhausted,
    UnsupportedInput,
    Canceled,
    DeadlineExceeded,
    WrongResultKind,
    NotificationRejected,
    NotificationContextInactive,
    NotificationDiscarded,
    NotificationInlineExecution,
    NotificationHandlerException,
    InternalError,
    InvalidCrs, ///< 未能解释为本批支持的合法CRS，或标准CRS标识与定义冲突。
    MissingResource, ///< 所需固定资源未提供、缺失或无法合法打开。
    ResourceIntegrityMismatch, ///< 资源长度/内容身份或数据库身份不符。
    MissingCoordinateComponent, ///< 缺少必需维度/历元，不自动补值或降维。
    UnprovenCrsRelation, ///< 不能证明参考/轴映射关系，不冒充已知需要warp。
    RequiresClientWarp, ///< 已知参考或目标网格不能走无重采样直通路径。
    OutsideDomain, ///< 坐标超出当前能够明确验证的数学域。
    TransportError, ///< 有界HTTP传输失败，不包含原始URL/正文或私密路径。
    TlsValidationFailed, ///< 严格TLS连接或链/主机名验证失败，不自动降级或重试。
    HttpError, ///< HTTP非成功结果；不以协议正文假装网络成功。
    RedirectRejected, ///< 重定向不满足逐跳规则、循环或超过五跳。
    InvalidCapabilities, ///< XML或WMS能力结构损坏、矛盾或歧义，不形成成功快照。
    ServiceException, ///< 服务返回协议异常；公开诊断不包含原始异常文本。
    UnexpectedResponse, ///< 收到HTML或非预期正文，不把登录页面当能力。
    InvalidImage, ///< 图像组织、校验、样本或实际尺寸损坏，不形成正常像素结果。
    OutputNotGenerated, ///< 本快照没有生成请求的像素配置档，不临时重算或返回空成功。
    PartialResult, ///< 新帧含合法内容及独立来源失败；不等价于完整成功。
    NoCoordinateOperation, ///< 无满足所选参考/资源策略的可用坐标操作。
    UnprovenGeometry, ///< 不能建立本次可用的映射/网格，不当作自然透明。
    AccuracyNotAchieved, ///< 数值积分或映射未达到本次声明的精度，不发布近似成功。
    ProxyResolutionFailed, ///< 系统代理配置/自动解析失败，不伪装为成功直连。
    ProxyAuthenticationFailed, ///< 代理认证被拒绝，不作为源站认证失败。
    ProxyConnectionFailed, ///< 无法建立所选代理连接，不静默回退直连。
    OriginAuthenticationFailed, ///< 源站凭据未被接受；与代理认证分开。
    CredentialTargetRejected, ///< 不在该身份授权的目标/请求角色内；未向此目标发送秘密。
    CredentialRevoked, ///< 该连接身份已撤销；不会恢复为匿名成功或自动复用另一身份。
    CredentialExpired ///< 签发方给出的资源令牌有效期已过，不向资源发送过期身份。
};

/** @brief 状态发生的操作阶段；None表示没有错误阶段。 */
enum class OperationStage
{
    None,
    Validation,
    Admission,
    Processing,
    Notification,
    Shutdown
};

/**
 * @brief 可独立复制、移动的状态值，不借用调用者字符串。
 * @details 多个线程可以并发只读；同一对象的修改和销毁由调用者同步。
 * 诊断文本必须由产生方预先限长并脱敏，不能传入秘密或原始网络正文；
 * 本类型不猜测任意文本是否含有秘密，也不发起网络、回调或后台工作。
 */
class Status
{
public:
    /** @brief 创建无错误状态；阶段为None，诊断为空。 */
    static Status Ok() noexcept;

    /**
     * @brief 创建失败状态，拥有传入诊断的副本或移动后的内容。
     * @param statusCode 失败码；误传Ok会形成InvalidArgument，不产生伪成功。
     * @param operationStage 产生错误的实际阶段。
     * @param diagnostic 已限长、已脱敏的UTF-8诊断；可为空。
     * @return 不成功的状态值；标准字符串分配失败可以抛出std::bad_alloc。
     */
    static Status Error(StatusCode statusCode, OperationStage operationStage, std::string diagnostic);

    /** @return 只有状态码为Ok时为true，不代表异步工作或呈现已完成。 */
    bool IsSuccess() const noexcept;
    /** @return 本状态的业务码。 */
    StatusCode GetCode() const noexcept;
    /** @return 本状态记录的操作阶段。 */
    OperationStage GetStage() const noexcept;
    /** @return 借用本状态拥有的诊断；引用有效期不超过本对象。 */
    const std::string& GetDiagnostic() const noexcept;

private:
    Status(StatusCode statusCode, OperationStage operationStage, std::string diagnostic) noexcept;

    StatusCode statusCode;
    OperationStage operationStage;
    std::string diagnostic;
};
} // namespace mapweaver
