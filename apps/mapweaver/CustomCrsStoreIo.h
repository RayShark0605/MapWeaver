#pragma once
#include "CustomCrsStore.h"
#include "ConnectionStoreIo.h"
namespace mapweaver
{
namespace app
{
namespace detail
{
/** @brief 私有测试接缝复用实际QSaveFile操作；不属于SDK或产品可配置通道。 */
class CustomCrsStoreAccess
{
  public:
    static void SetFileOperations(CustomCrsStore& store, std::shared_ptr<ConnectionFileOperations> operations);
};
}
}
}
