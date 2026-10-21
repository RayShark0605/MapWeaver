#pragma once

#include "ResourceBundle.h"
#include <sqlite3.h>

namespace mapweaver
{
namespace detail
{
// 一个后台解析作用域独占注册名；仅公开已经校验的不可变主库，不回落系统VFS。
class DatabaseVfs
{
public:
    explicit DatabaseVfs(std::shared_ptr<const ResourceBundle> bundle);
    ~DatabaseVfs();
    DatabaseVfs(const DatabaseVfs&) = delete;
    DatabaseVfs& operator=(const DatabaseVfs&) = delete;
    const char* GetName() const noexcept;
    bool IsRegistered() const noexcept;

private:
    std::shared_ptr<const ResourceBundle> bundle;
    std::string name;
    sqlite3_vfs vfsInterface{};
    bool isRegistered = false;
};
} // namespace detail
} // namespace mapweaver
