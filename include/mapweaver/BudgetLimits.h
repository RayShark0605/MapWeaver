#pragma once

#include <chrono>
#include <cstdint>

namespace mapweaver
{
/**
 * @brief 一个Runtime启动时固定的BDG-BASE预算；字节单位为byte，时间为毫秒。
 * @details 总量包含已预留和仍存活的核心资源，不是进程RSS上限。
 * 必需限额为有限正值；子限额不大于总额。非法配置拒绝，不静默夹紧。
 * A批次不启用业务缓存/存储，下列缓存与磁盘额度不表示相关功能已实现。
 */
struct BudgetLimits
{
    std::uint64_t numTotalBytes = 512ULL * 1024 * 1024; ///< 核心分配和未兑现预留总量。
    std::uint64_t numCacheTargetBytes = 128ULL * 1024 * 1024; ///< 内部缓存引用目标，属于总量子集。
    std::uint32_t numSessions = 16; ///< 存活会话记录上限。
    std::uint32_t numBindings = 64; ///< 存活通知绑定记录上限。
    std::uint32_t numTasks = 64; ///< 全局未收束逻辑任务上限。
    std::uint32_t numSessionTasks = 8; ///< 每会话未收束逻辑任务上限。
    std::uint32_t numWorkNodes = 256; ///< 全局排队、执行及清理中节点上限。
    std::uint32_t numSessionWorkNodes = 64; ///< 每会话节点上限。
    std::uint32_t numTransfers = 16; ///< 全局物理在途传输上限。
    std::uint32_t numSourceTransfers = 4; ///< 每来源桶物理传输上限，不是每会话限额。
    std::uint32_t numCpuSlots = 2; ///< CPU工作槽；内部并行仍须计量。
    std::uint32_t numStorageSlots = 1; ///< 存储写槽，A批次不启用存储工作。
    std::uint64_t numEncodedBodyBytes = 64ULL * 1024 * 1024; ///< HTTP编码表示域。
    std::uint64_t numDecodedBodyBytes = 128ULL * 1024 * 1024; ///< 解HTTP编码正文域。
    std::uint64_t numMetadataBytes = 8ULL * 1024 * 1024; ///< 能力/元数据正文域。
    std::uint64_t numImageBodyBytes = 64ULL * 1024 * 1024; ///< 图像编码正文域。
    std::uint32_t numImageSidePixels = 32768; ///< 单边物理像素上限。
    std::uint64_t numImagePixels = 16777216; ///< 总物理像素上限。
    std::uint64_t numIccBytes = 16ULL * 1024 * 1024; ///< ICC字节上限。
    std::uint32_t numTraversalNodes = 100000; ///< 单次受控结构遍历上限。
    std::uint32_t numTraversalDepth = 64; ///< 结构深度上限。
    std::uint32_t numPlanUnits = 65536; ///< 单逻辑计划累计展开上限。
    std::uint32_t numNotificationTickets = 64; ///< 物理存活票据，含宿主保留的失效票据。
    bool diskCacheEnabled = false; ///< 默认关闭；当前实现拒绝启用未提供的磁盘缓存。
    std::uint64_t numDiskPayloadBytes = 1024ULL * 1024 * 1024; ///< 未来缓存有效载荷额度。
    std::uint64_t numDiskTotalBytes = 2ULL * 1024 * 1024 * 1024; ///< 未来缓存整个命名空间额度。
    std::uint32_t numDiskRecords = 8192; ///< 未来可命中记录上限。
    std::chrono::milliseconds queueTimeout{10000}; ///< 从节点排队起计。
    std::chrono::milliseconds connectTimeout{10000}; ///< 单次连接阶段。
    std::chrono::milliseconds transferTimeout{30000}; ///< 单次传输阶段。
    std::chrono::milliseconds cpuTimeout{20000}; ///< CPU阶段，合作检查而非强杀。
    std::chrono::milliseconds viewDeadline{60000}; ///< 视图接收入场后的逻辑总期限。
    std::chrono::milliseconds identifyDeadline{30000}; ///< 点选逻辑总期限，当前尚无点选后端。
    std::chrono::milliseconds metadataDeadline{30000}; ///< 能力/CRS等元数据逻辑总期限。
    std::uint32_t numAutomaticRetries = 1; ///< 只允许0或1；不自动授权任意请求重放。
    std::chrono::milliseconds retryJitter{500}; ///< 本地抖动上界，可为0。
    std::chrono::milliseconds retryWait{30000}; ///< 自动等待上界。
    std::uint32_t numSessionWorkPerRound = 1; ///< 会话轮转量子。
    std::uint32_t numConsecutiveInteractive = 4; ///< 连续交互派发后照顾最老可执行项。
};
} // namespace mapweaver
