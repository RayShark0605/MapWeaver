#include "MainWindow.h"
#include "ProxySettingsStore.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QMessageBox>
#include <QStandardPaths>

int main(int numArguments, char* arguments[])
{
    QApplication application(numArguments, arguments);
    QCoreApplication::setOrganizationName(QStringLiteral("MapWeaver"));
    QCoreApplication::setApplicationName(QStringLiteral("MapWeaver"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("MapWeaver 在线地图桌面软件"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption configOption(QStringLiteral("config"), QStringLiteral("明确指定连接目录文件；只有保存操作才创建配置。"), QStringLiteral("file"));
    const QCommandLineOption resourcesOption(QStringLiteral("resources"), QStringLiteral("明确指定固定地图资源目录。"), QStringLiteral("directory"));
    parser.addOption(configOption);
    parser.addOption(resourcesOption);
    parser.process(application);
    const auto configPath = parser.isSet(configOption) ? parser.value(configOption) : QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QStringLiteral("/connections.json");
    const auto resourcePath = parser.isSet(resourcesOption) ? QDir(parser.value(resourcesOption)).absolutePath() : QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("../share/mapweaver"));
    mapweaver::RuntimeOptions options;
    options.coordinateOperationPolicy = mapweaver::CoordinateOperationPolicy::BestAvailable;
    mapweaver::app::ProxySettingsStore proxyStore;
    proxyStore.Load(configPath); // 缺失/损坏使用System；窗口显示诊断，不覆盖原文件。
    options.proxyOptions = proxyStore.GetOptions();
    options.resourceLocations.resourceDirectory = resourcePath.toStdString();
    const auto created = mapweaver::Runtime::Create(options);
    if (!created.IsSuccess())
    {
        QMessageBox::critical(nullptr, QStringLiteral("MapWeaver 无法启动"), QStringLiteral("固定地图资源或核心配置不可用，请检查资源安装或--resources参数。"));
        return 2;
    }
    const auto runtime = *created.GetValue();
    const auto createdSession = runtime->CreateMapSession();
    if (!createdSession.IsSuccess())
    {
        QMessageBox::critical(nullptr, QStringLiteral("MapWeaver 无法启动"), QStringLiteral("无法建立地图会话。"));
        return 3;
    }
    mapweaver::app::MainWindow window(runtime, *createdSession.GetValue(), configPath);
    window.show();
    return application.exec();
}
