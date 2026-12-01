#pragma once

#include <QApplication>
#include <QDir>
#include <QFontDatabase>
#include <QtTest>
#include <vector>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace mapweaver_test
{
/**
 * @brief 测试专用离屏启动参数，在 QApplication 构造前固定平台并禁止原生对话框。
 * @details 最后追加的平台参数覆盖外部环境及较早的命令行选项；插件缺失直接启动失败，
 * 不提供 windows 等桌面平台回退。仅改变当前测试进程，不修改系统环境或正式应用。
 * 参数存储必须覆盖 QApplication 和后续 qExec 的整个使用期间。
 */
class HeadlessArguments
{
public:
    HeadlessArguments(const int numArguments, char* arguments[])
    {
        qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
        if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR"))
        {
            qputenv("QT_QPA_FONTDIR", QDir(qEnvironmentVariable("SystemRoot")).filePath(QStringLiteral("Fonts")).toUtf8());
        }
#endif
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
        values.reserve(static_cast<std::size_t>(numArguments) + 2);
        for (int index = 0; index < numArguments; index++)
        {
            values.emplace_back(arguments[index]);
        }
        values.emplace_back("-platform");
        values.emplace_back("offscreen");
        for (auto& value : values)
        {
            pointers.push_back(value.data());
        }
        count = static_cast<int>(pointers.size());
        pointers.push_back(nullptr);
    }
    int count = 0;
    std::vector<char*> pointers;

private:
    std::vector<QByteArray> values;
};

/** @brief 为离屏控件截图注册系统已有的可缩放字体，避免通用平台选中位图字体；不改产品或系统字体。 */
inline void ConfigureHeadlessFonts(QApplication& application)
{
#ifdef Q_OS_WIN
    // 通用offscreen字体匹配可能选到Windows位图/符号字体；只在测试进程显式注册
    // 系统已有的可缩放字体，不安装/复制字体，不改变正式应用或系统的字体设置。
    const auto fonts = QDir(QDir(qEnvironmentVariable("SystemRoot")).filePath(QStringLiteral("Fonts")));
    const int interfaceFont = QFontDatabase::addApplicationFont(fonts.filePath(QStringLiteral("segoeui.ttf")));
    if (interfaceFont >= 0)
    {
        application.setFont(QFont(QFontDatabase::applicationFontFamilies(interfaceFont).first(), 9));
    }
    const int chineseFont = QFontDatabase::addApplicationFont(fonts.filePath(QStringLiteral("msyh.ttc")));
    if (chineseFont >= 0)
    {
        const auto families = QFontDatabase::applicationFontFamilies(chineseFont);
        QFontDatabase::setApplicationFallbackFontFamilies(QChar::Script_Han, families);
    }
    const int fixedFont = QFontDatabase::addApplicationFont(fonts.filePath(QStringLiteral("consola.ttf")));
    if (fixedFont >= 0)
    {
        QFont::insertSubstitution(QFontDatabase::systemFont(QFontDatabase::FixedFont).family(), QFontDatabase::applicationFontFamilies(fixedFont).first());
    }
#else
    Q_UNUSED(application);
#endif
}
/** @brief 运行真实 QtTest 对象；平台不符时直接失败，不执行任何窗口操作。 */
template <typename TestObject>
int RunHeadlessTest(const int numArguments, char* arguments[])
{
    HeadlessArguments headless(numArguments, arguments);
    QApplication application(headless.count, headless.pointers.data());
    ConfigureHeadlessFonts(application);
    if (QGuiApplication::platformName() != QStringLiteral("offscreen"))
    {
        return 2;
    }
    TestObject test;
    return QTest::qExec(&test, headless.count, headless.pointers.data());
}
} // namespace mapweaver_test

#define MAPWEAVER_HEADLESS_TEST_MAIN(TestObject) \
    int main(int numArguments, char* arguments[]) \
    { \
        return mapweaver_test::RunHeadlessTest<TestObject>(numArguments, arguments); \
    }
