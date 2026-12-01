#include "ConnectionStore.h"
#include "ConnectionStoreIo.h"
#include "ProtectedCredentialStore.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace mapweaver;
using namespace mapweaver::app;

namespace
{
ConnectionRecord Record(const QString& name = QStringLiteral("示例服务"))
{
    ConnectionRecord record;
    record.id = QUuid::createUuid();
    record.name = name;
    record.url = QStringLiteral("https://maps.example.invalid/wms?dataset=roads");
    return record;
}
QByteArray Read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
bool Write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
class ShortWrite final : public mapweaver::app::detail::ConnectionFileOperations
{
public:
    qint64 Write(QSaveFile& file, const QByteArray& bytes) override
    {
        return file.write(bytes.constData(), bytes.size() / 2);
    }
};
class RefuseOpen final : public mapweaver::app::detail::ConnectionFileOperations
{
public:
    bool Open(QSaveFile&) override
    {
        return false;
    }
};
class FailedCommit final : public mapweaver::app::detail::ConnectionFileOperations
{
public:
    bool Commit(QSaveFile& file) override
    {
        file.cancelWriting();
        return false;
    }
};
} // namespace

class ConnectionStoreTests final : public QObject
{
    Q_OBJECT
private slots:
    void RememberIsOptInBoundAndNeverPlaintext()
    {
        QTemporaryDir workspace;
        QVERIFY(workspace.isValid());
        const auto config = workspace.filePath(QStringLiteral("isolated/connections.json"));
        ProtectedCredentialStore vault(config);
        const auto id = QUuid::createUuid();
        const auto other = QUuid::createUuid();
        const QByteArray binding("fixture-WMS-grant");
        const QByteArray secret = QByteArray(3000, 'S') + QByteArrayLiteral(" controlled example");
        const auto dir = config + QStringLiteral(".credentials");
        const auto path = QDir(dir).filePath(id.toString(QUuid::WithoutBraces) + QStringLiteral(".bin"));
        QVERIFY(!vault.Recall(id, binding).IsSuccess());
        QVERIFY(vault.Forget(id).IsSuccess());
        QVERIFY(!QFileInfo::exists(dir));
        if (!ProtectedCredentialStore::IsSupported())
        {
            QVERIFY(!vault.Remember(id, binding, secret).IsSuccess());
            QVERIFY(!QFileInfo::exists(dir));
            return;
        }
        QVERIFY(vault.Remember(id, binding, secret).IsSuccess());
        const auto encrypted = Read(path);
        QVERIFY(!encrypted.isEmpty());
        QVERIFY(!encrypted.contains(secret));
        QVERIFY(!encrypted.contains(QByteArray("controlled example")));
        QVERIFY(!QFileInfo::exists(config));
        ProtectedCredentialStore reopened(config);
        const auto correct = reopened.Recall(id, binding);
        QVERIFY(correct.IsSuccess());
        QVERIFY(*correct.GetValue() == secret);
        QVERIFY(!reopened.Recall(id, QByteArrayLiteral("different target")).IsSuccess());
        const auto otherPath = QDir(dir).filePath(other.toString(QUuid::WithoutBraces) + QStringLiteral(".bin"));
        QVERIFY(Write(otherPath, encrypted));
        QVERIFY(!reopened.Recall(other, binding).IsSuccess());
        auto corrupt = encrypted;
        corrupt[corrupt.size() / 2] ^= 1;
        QVERIFY(Write(path, corrupt));
        QVERIFY(!reopened.Recall(id, binding).IsSuccess());
        QCOMPARE(Read(path), corrupt);
        QVERIFY(reopened.Forget(id).IsSuccess());
        QVERIFY(!QFileInfo::exists(path));
        QVERIFY(QFileInfo::exists(otherPath));
        QVERIFY(reopened.Forget(other).IsSuccess());
    }
    void ConnectionRoundTripAndLimits()
    {
        QTemporaryDir directory(QDir::tempPath() + QStringLiteral("/mapweaver-目录 space-XXXXXX"));
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("连接.json"));
        auto record = Record();
        record.allowHttp = true;
        record.preferredVersion = WmsVersion::V111;
        record.crsAliases.push_back({"LOCAL:test", {CrsDialect::Wkt, "ENGCRS[\"fixture\"]"}});
        {
            ConnectionStore store;
            QVERIFY(store.Load(path).IsSuccess());
            QVERIFY(!store.IsDirty());
            QVERIFY(!QFile::exists(path));
            const auto added = store.AddConnection(record);
            QVERIFY(added.IsSuccess());
            QVERIFY(!added.persisted);
            QVERIFY(store.IsDirty());
            QVERIFY(!QFile::exists(path));
            QVERIFY(store.Save().persisted);
            QVERIFY(!store.IsDirty());
            const auto document = QJsonDocument::fromJson(Read(path));
            QCOMPARE(document.object().value(QStringLiteral("schemaVersion")).toInt(), 1);
        }
        ConnectionStore reopened;
        QVERIFY(reopened.Load(path).IsSuccess());
        QCOMPARE(reopened.GetConnections().size(), 1);
        const auto restored = reopened.GetConnections().front();
        QCOMPARE(restored.id, record.id);
        QCOMPARE(restored.name, record.name);
        QCOMPARE(restored.url, record.url);
        QVERIFY(restored.allowHttp);
        QVERIFY(restored.preferredVersion == WmsVersion::V111);
        QCOMPARE(restored.crsAliases.front().identifier, std::string("LOCAL:test"));
        auto duplicate = Record(record.name);
        QVERIFY(!reopened.AddConnection(duplicate).IsSuccess());
        duplicate.protocol = ConnectionProtocol::Wmts;
        QVERIFY(!reopened.AddConnection(duplicate).IsSuccess());
        duplicate.protocol = ConnectionProtocol::Xyz;
        duplicate.url = QStringLiteral("https://tiles.example.invalid/{z}/{x}/{y}.png");
        QVERIFY(!reopened.AddConnection(duplicate).IsSuccess());
        duplicate.name = QStringLiteral("瓦片示例服务");
        QVERIFY(reopened.AddConnection(duplicate).IsSuccess());
        QVERIFY(reopened.GetConnections().back().url == duplicate.url);
        QVERIFY(reopened.Save().persisted);
        QVERIFY(reopened.Load(path).IsSuccess());
        QVERIFY(reopened.GetConnections().back().url == duplicate.url);
        auto controlCharacter = Record(QStringLiteral("control character"));
        controlCharacter.protocol = ConnectionProtocol::Xyz;
        controlCharacter.url = duplicate.url + QLatin1Char('\n');
        QVERIFY(!reopened.AddConnection(controlCharacter).IsSuccess());
        auto empty = Record(QStringLiteral("  "));
        QVERIFY(!reopened.AddConnection(empty).IsSuccess());
        auto oversized = Record(QStringLiteral("large definition"));
        oversized.crsAliases.push_back({"LOCAL:large", {CrsDialect::Wkt, std::string(65536, 'x')}});
        QVERIFY(reopened.AddConnection(oversized).IsSuccess());
        oversized.crsAliases[0].definition.text.push_back('x');
        QVERIFY(!reopened.UpdateConnection(oversized).IsSuccess());
        QVERIFY(reopened.RemoveConnection(oversized.id).IsSuccess());
        auto invalidUtf8 = Record(QStringLiteral("invalid UTF-8"));
        invalidUtf8.crsAliases.push_back({std::string(1, static_cast<char>(0xff)), {CrsDialect::Wkt, "fixture"}});
        QVERIFY(!reopened.AddConnection(invalidUtf8).IsSuccess());
        while (reopened.GetConnections().size() < 1024)
        {
            QVERIFY(reopened.AddConnection(Record(QString::number(reopened.GetConnections().size()))).IsSuccess());
        }
        QVERIFY(!reopened.AddConnection(Record(QStringLiteral("too many"))).IsSuccess());
        QVERIFY(reopened.IsDirty());
    }
    void GlobalNamesRejectNewCollisionsButLoadLegacyCatalog()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        const auto original = Record(QStringLiteral("共有名称"));
        {
            ConnectionStore store;
            QVERIFY(store.Load(path).IsSuccess());
            QVERIFY(store.AddConnection(original).IsSuccess());
            QVERIFY(store.Save().persisted);
        }
        auto document = QJsonDocument::fromJson(Read(path)).object();
        auto entries = document.value(QStringLiteral("connections")).toArray();
        auto legacy = entries[0].toObject();
        legacy.insert(QStringLiteral("id"), QUuid::createUuid().toString(QUuid::WithoutBraces));
        legacy.insert(QStringLiteral("protocol"), QStringLiteral("xyz"));
        legacy.insert(QStringLiteral("url"), QStringLiteral("https://tiles.example.invalid/{z}/{x}/{y}.png"));
        entries.append(legacy);
        document.insert(QStringLiteral("connections"), entries);
        QVERIFY(Write(path, QJsonDocument(document).toJson()));
        ConnectionStore store;
        QVERIFY(store.Load(path).IsSuccess());
        QCOMPARE(store.GetConnections().size(), 2);
        for (const auto protocol : {ConnectionProtocol::Wms, ConnectionProtocol::Wmts, ConnectionProtocol::Xyz, ConnectionProtocol::ArcGisRest})
        {
            auto duplicate = Record(QStringLiteral(" 共有名称 "));
            duplicate.protocol = protocol;
            QVERIFY(!store.AddConnection(duplicate).IsSuccess());
            QCOMPARE(store.GetConnections().size(), 2);
            QVERIFY(!store.IsDirty());
        }
        auto edited = store.GetConnections()[0];
        edited.url += QStringLiteral("&revision=2");
        QVERIFY(store.UpdateConnection(edited).IsSuccess());
        auto unique = Record(QStringLiteral("独立名称"));
        QVERIFY(store.AddConnection(unique).IsSuccess());
        unique.name = QStringLiteral("共有名称");
        QVERIFY(!store.UpdateConnection(unique).IsSuccess());
        QCOMPARE(store.GetConnections().back().name, QStringLiteral("独立名称"));
        edited.name = QStringLiteral("共有名称已改名");
        QVERIFY(store.UpdateConnection(edited).IsSuccess());
        QVERIFY(store.Save().persisted);
    }
    void CorruptUnknownShortWriteAndConcurrentWriter()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        auto record = Record();
        ConnectionStore first;
        QVERIFY(first.Load(path).IsSuccess());
        QVERIFY(first.AddConnection(record).IsSuccess());
        QVERIFY(first.Save().persisted);
        const auto original = Read(path);
        ConnectionStore second;
        QVERIFY(second.Load(path).code == StoreCode::Conflict);
        QCOMPARE(second.GetConnections().size(), 1);
        QVERIFY(!second.Save().persisted);
        QCOMPARE(Read(path), original);
        record.name = QStringLiteral("修改后");
        QVERIFY(first.UpdateConnection(record).IsSuccess());
        mapweaver::app::detail::ConnectionStoreAccess::SetFileOperations(first, std::make_shared<ShortWrite>());
        QVERIFY(!first.Save().IsSuccess());
        QVERIFY(first.IsDirty());
        QCOMPARE(Read(path), original);
        mapweaver::app::detail::ConnectionStoreAccess::SetFileOperations(first, std::make_shared<RefuseOpen>());
        QVERIFY(!first.Save().IsSuccess());
        QVERIFY(first.IsDirty());
        QCOMPARE(Read(path), original);
        mapweaver::app::detail::ConnectionStoreAccess::SetFileOperations(first, std::make_shared<FailedCommit>());
        QVERIFY(!first.Save().IsSuccess());
        QVERIFY(first.IsDirty());
        QCOMPARE(Read(path), original);
        mapweaver::app::detail::ConnectionStoreAccess::SetFileOperations(first, {});
        QVERIFY(first.Save().persisted);
        QVERIFY(!first.IsDirty());
        auto externallyChanged = QJsonDocument::fromJson(Read(path)).object();
        externallyChanged.insert(QStringLiteral("schemaVersion"), 99);
        const auto unknown = QJsonDocument(externallyChanged).toJson();
        QVERIFY(Write(path, unknown));
        QVERIFY(first.UpdateConnection(record).IsSuccess());
        QVERIFY(first.Save().code == StoreCode::Conflict);
        QVERIFY(first.IsDirty());
        QCOMPARE(Read(path), unknown);
        const auto unknownPath = directory.filePath(QStringLiteral("unknown.json"));
        QVERIFY(Write(unknownPath, unknown));
        ConnectionStore unsupported;
        QVERIFY(unsupported.Load(unknownPath).code == StoreCode::UnsupportedSchema);
        QVERIFY(!unsupported.Save().persisted);
        QCOMPARE(Read(unknownPath), unknown);
        const auto brokenPath = directory.filePath(QStringLiteral("broken.json"));
        QVERIFY(Write(brokenPath, QByteArray("{broken")));
        ConnectionStore broken;
        QVERIFY(!broken.Load(brokenPath).IsSuccess());
        QVERIFY(!broken.Save().persisted);
        QCOMPARE(Read(brokenPath), QByteArray("{broken"));
        const auto largePath = directory.filePath(QStringLiteral("large.json"));
        QVERIFY(Write(largePath, QByteArray(8 * 1024 * 1024 + 1, ' ')));
        ConnectionStore large;
        QVERIFY(large.Load(largePath).code == StoreCode::FileTooLarge);
        QVERIFY(!large.Save().persisted);
    }
    void TemporaryConfigOnly()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto subdirectory = directory.filePath(QStringLiteral("not-created"));
        const auto path = subdirectory + QStringLiteral("/connections.json");
        {
            ConnectionStore store;
            QVERIFY(store.Load(path).IsSuccess());
            QVERIFY(store.AddConnection(Record()).IsSuccess());
            QVERIFY(!QFile::exists(subdirectory));
            QVERIFY(store.Save().persisted);
            QVERIFY(QFile::exists(path));
        }
        ConnectionStore reopened;
        QVERIFY(reopened.Load(path).IsSuccess());
        QCOMPARE(reopened.GetConnections().size(), 1);
        const auto original = Read(path);
        for (const auto& url : {QStringLiteral("https://user:password@example.invalid/wms"), QStringLiteral("https://example.invalid/wms?token=fixture"), QStringLiteral("https://example.invalid/wms?x=1;access_token=fixture")})
        {
            auto secret = Record(QStringLiteral("rejected"));
            secret.url = url;
            QVERIFY(!reopened.AddConnection(secret).IsSuccess());
            QCOMPARE(Read(path), original);
        }
    }
    void UnsupportedStructureAndLockReleaseNeverOverwrite()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        QByteArray original;
        {
            ConnectionStore store;
            QVERIFY(store.Load(path).IsSuccess());
            QVERIFY(store.AddConnection(Record()).IsSuccess());
            QVERIFY(store.Save().persisted);
            original = Read(path);
        }
        auto object = QJsonDocument::fromJson(original).object();
        object.insert(QStringLiteral("unknownRequiredStructure"), true);
        const auto changed = QJsonDocument(object).toJson();
        QVERIFY(Write(path, changed));
        {
            ConnectionStore store;
            QVERIFY(store.Load(path).code == StoreCode::UnsupportedSchema);
            QVERIFY(store.AddConnection(Record(QStringLiteral("temporary"))).IsSuccess());
            QVERIFY(store.IsDirty());
            QVERIFY(!store.Save().persisted);
            QCOMPARE(Read(path), changed);
        }
        QVERIFY(Write(path, original));
        ConnectionStore restored;
        QVERIFY(restored.Load(path).IsSuccess());
        QCOMPARE(restored.GetConnections().size(), 1);
        QVERIFY(restored.Save().persisted);
        QVERIFY(restored.Load(path).IsSuccess());
    }
    void EncodedFileLimitDoesNotPartiallyAdmitConnections()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("bounded.json"));
        ConnectionStore store;
        QVERIFY(store.Load(path).IsSuccess());
        int numAccepted = 0;
        int numRefused = 0;
        for (int index = 0; index < 32; index++)
        {
            auto record = Record(QString::number(index));
            for (int alias = 0; alias < 4; alias++)
            {
                record.crsAliases.push_back({"LOCAL:" + std::to_string(alias), {CrsDialect::Wkt, std::string(65536, 'x')}});
            }
            const auto result = store.AddConnection(record);
            if (result.IsSuccess())
            {
                numAccepted++;
            }
            else
            {
                QVERIFY(result.code == StoreCode::FileTooLarge);
                numRefused++;
            }
        }
        QCOMPARE(numAccepted, 31);
        QCOMPARE(numRefused, 1);
        QCOMPARE(store.GetConnections().size(), 31);
        QVERIFY(store.Save().persisted);
        QVERIFY(QFileInfo(path).size() <= 8 * 1024 * 1024);
    }
};

QTEST_GUILESS_MAIN(ConnectionStoreTests)
#include "ConnectionStoreTests.moc"
