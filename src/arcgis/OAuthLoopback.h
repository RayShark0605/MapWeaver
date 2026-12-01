#pragma once

#include <mapweaver/Result.h>
#include <cstdint>
#include <string>

namespace mapweaver
{
namespace detail
{
/** @brief SDK 私有的单事务 HTTP 回环监听器。不解析外部主机、不接管宿主监听器、不打开浏览器。
 * @details 创建时绑定；宿主得到的 redirect 使用实际端口。控制域串行 Poll/Close，不占用 CPU 工作线程阻塞等待。
 * 成功或有效的授权错误后关闭；其他地址、错误 state 或无关浏览器连接不能产生 code。 */
class OAuthLoopback final
{
public:
    static Result<std::shared_ptr<OAuthLoopback>> Open(const std::string& host, std::uint16_t port, bool allowEphemeral, const std::string& callbackPath);
    OAuthLoopback(const OAuthLoopback&) = delete;
    OAuthLoopback& operator=(const OAuthLoopback&) = delete;
    ~OAuthLoopback();
    const std::string& GetRedirectUri() const noexcept;
    /** @return 成功为本次唯一 code；NotReady 表示尚无有效回调。调用方独立处理事务的总期限和取消。 */
    Result<std::string> Poll(const std::string& expectedState, const std::string& expectedIssuer);
    void Close() noexcept;
private:
    struct State;
    explicit OAuthLoopback(std::unique_ptr<State> state);
    std::unique_ptr<State> state;
};
}
}
