#pragma once

#include "warp/OperationBridge.h"

namespace mapweaver
{
namespace detail
{
/**
 * @brief 已由C++14资源层验证的固定数据库借用，不是接受任意SQLite文件的公开入口。
 * @details 字节不可变且identity为完整64字节ASCII摘要。owner/retain/release为自有稳定、
 * 不抛出且不申请的持有协议；最后release前owner须有效，不传原生或标准库拥有对象。
 */
struct OperationDatabaseInput
{
    const std::uint8_t* bytes;
    std::size_t numBytes;
    const char* identity;
    std::size_t numIdentityBytes;
    void* owner;
    void (*retain)(void* owner);
    void (*release)(void* owner);
};

/** @brief 具名只读主库文件观察；这些计数不代替全部SQLite堆/CRT或预算退额证明。 */
struct OperationDatabaseObservation
{
    std::uint64_t numOpenedFiles;
    std::uint64_t numClosedFiles;
    std::uint64_t numReadCalls;
};
}
}

extern "C"
{
/**
 * @brief 在当前OperationScope内显式取得SQLite代、只读VFS和独立连接；失败输出为空。
 * @details 仅供私有组件/后续原生上下文。无活动Scope不初始化；不配置宿主SQLite。
 * 独立SQLite目录不是完整PROJ目录或B后端准入，不能绕过上层任务/发布门控。
 */
mapweaver::detail::OperationStatus MapWeaverOperationCreateSqliteDatabase(const mapweaver::detail::OperationDatabaseInput* input, void** databaseOut, mapweaver::detail::OperationError* error) noexcept;

/**
 * @brief 终结本连接语句并真实关闭、注销VFS和释放资源，最后才退出代。
 * @details 调用前本连接无并发工作/外部BLOB或backup拥有者；清理不要求Scope或停止许可。
 * 返回失败时保留拥有者供诊断/重试，不假装完成释放；成功后原opaque指针失效。
 */
mapweaver::detail::OperationStatus MapWeaverOperationDestroySqliteDatabase(void* database, mapweaver::detail::OperationDatabaseObservation* observation) noexcept;

/** @brief 私有同编译域借用连接；调用者持有database，不移交销毁权或公开SQLite类型。 */
void* MapWeaverOperationBorrowSqliteHandle(void* database) noexcept;
}
