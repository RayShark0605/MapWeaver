#pragma once

#include <mapweaver/ProxyOptions.h>
#include <QDialog>

class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QWidget;

namespace mapweaver
{
namespace app
{
/**
 * @brief 正式桌面的三模式代理编辑器；只编辑值，不修改系统、Runtime或磁盘。
 * @details 只在GUI线程调用。切换模式保留自定义输入；仅自定义模式要求有效端点。
 * HTTP/SOCKS5地址可粘贴为URL并规范化，认证密码使用密码控件且只供当前会话。
 * 取消保留初始值；Accepted后由窗口调用Runtime应用并独立报告保存结果。
 */
class ProxySettingsDialog final : public QDialog
{
    Q_OBJECT
public:
    explicit ProxySettingsDialog(const ProxyOptions& initialOptions, QWidget* parent = nullptr);
    /** @return 已确认的独立配置副本；未确认/取消时为初始值，可能含会话秘密。 */
    ProxyOptions GetProxyOptions() const;

private:
    void UpdateAcceptance();
    void AcceptInput();
    bool ReadOptions(ProxyOptions& result, QString& diagnostic) const;
    void NormalizePastedAddress();
    ProxyOptions selected;
    QComboBox* mode = nullptr;
    QComboBox* type = nullptr;
    QWidget* customFields = nullptr;
    QLineEdit* host = nullptr;
    QLineEdit* port = nullptr;
    QLineEdit* username = nullptr;
    QLineEdit* password = nullptr;
    QPlainTextEdit* bypassHosts = nullptr;
    QLabel* diagnostic = nullptr;
    QDialogButtonBox* buttons = nullptr;
};
} // namespace app
} // namespace mapweaver
