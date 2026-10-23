#pragma once

#include "ConnectionStore.h"
#include <QSaveFile>

namespace mapweaver
{
namespace app
{
namespace detail
{
/** @brief 内部文件操作接缝；生产使用真实QSaveFile，测试可复现拒写/短写/提交失败。 */
class ConnectionFileOperations
{
public:
    virtual ~ConnectionFileOperations() = default;
    virtual bool Open(QSaveFile& file);
    virtual qint64 Write(QSaveFile& file, const QByteArray& bytes);
    virtual bool Commit(QSaveFile& file);
};

/** @brief 仅应用内部测试使用；不是SDK、配置文件或命令行的绕过开关。 */
class ConnectionStoreAccess
{
public:
    static void SetFileOperations(ConnectionStore& store, std::shared_ptr<ConnectionFileOperations> operations);
};
} // namespace detail
} // namespace app
} // namespace mapweaver
