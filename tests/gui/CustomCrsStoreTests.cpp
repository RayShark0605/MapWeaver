#include "CustomCrsStore.h"
#include "CustomCrsStoreIo.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QTemporaryDir>
#include <QtTest>
using namespace mapweaver;
using namespace mapweaver::app;
namespace
{
CustomCrsRecord Entry()
{
    return {QUuid::createUuid(), QUuid::createUuid(), QStringLiteral("本地测试定义"), {CrsDialect::Authority, "EPSG:3857"}};
}
QByteArray ReadCustom(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
bool WriteCustom(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
class ShortCustomWrite final : public mapweaver::app::detail::ConnectionFileOperations
{
  public:
    qint64 Write(QSaveFile& file, const QByteArray& bytes) override
    {
        return file.write(bytes.constData(), bytes.size() / 2);
    }
};
}
class CustomCrsStoreTests final : public QObject
{
    Q_OBJECT
  private slots:
    void NamedEntriesRoundTripAndRevisionIsExplicit()
    {
        QTemporaryDir directory;
        const auto config = directory.filePath(QStringLiteral("connections.json"));
        CustomCrsStore store;
        QVERIFY(store.Load(config).IsSuccess());
        QVERIFY(!QFile::exists(CustomCrsStore::GetPathForConnectionConfig(config)));
        auto entry = Entry();
        QVERIFY(store.Save({entry}).persisted);
        entry.name = QStringLiteral("改名不改定义身份");
        QVERIFY(store.Save({entry}).IsSuccess());
        CustomCrsStore reopened;
        QVERIFY(reopened.Load(config).persisted);
        QCOMPARE(reopened.GetRecords().size(), 1);
        QCOMPARE(reopened.GetRecords()[0].id, entry.id);
        QCOMPARE(reopened.GetRecords()[0].revision, entry.revision);
        QCOMPARE(reopened.GetRecords()[0].name, entry.name);
        QCOMPARE(reopened.GetRecords()[0].definition.text, entry.definition.text);
        QVERIFY(reopened.Save({}).persisted);
        QVERIFY(reopened.GetRecords().isEmpty());
    }
    void BoundedRecordsAndUtf8AreNeverTruncated()
    {
        QTemporaryDir directory;
        CustomCrsStore store;
        QVERIFY(store.Load(directory.filePath(QStringLiteral("connections.json"))).IsSuccess());
        auto entry = Entry();
        entry.name = QString(65536, QLatin1Char('n'));
        entry.definition.text = std::string(65536, 'x');
        QVERIFY(store.Save({entry}).IsSuccess());
        entry.name += QLatin1Char('n');
        QCOMPARE(store.Save({entry}).code, StoreCode::InvalidInput);
        entry = Entry();
        entry.definition.text = std::string("bad\xff", 4);
        QCOMPARE(store.Save({entry}).code, StoreCode::InvalidInput);
        QVector<CustomCrsRecord> entries;
        for (int index = 0; index < 1025; index++)
        {
            entries.push_back(Entry());
        }
        QCOMPARE(store.Save(entries).code, StoreCode::InvalidInput);
    }
    void CorruptUnknownAndOversizeFilesAreNeverOverwritten()
    {
        QTemporaryDir directory;
        const auto config = directory.filePath(QStringLiteral("connections.json"));
        const auto path = CustomCrsStore::GetPathForConnectionConfig(config);
        for (const auto& bytes : {QByteArray("not json"), QByteArray("{\"schemaVersion\":99,\"records\":[]}"), QByteArray(8 * 1024 * 1024 + 1, 'x')})
        {
            QVERIFY(WriteCustom(path, bytes));
            CustomCrsStore store;
            QVERIFY(!store.Load(config).IsSuccess());
            QVERIFY(!store.Save({Entry()}).IsSuccess());
            QCOMPARE(ReadCustom(path), bytes);
        }
    }
    void LockExternalEditAndShortWritePreservePublishedDirectory()
    {
        QTemporaryDir directory;
        const auto config = directory.filePath(QStringLiteral("connections.json"));
        const auto path = CustomCrsStore::GetPathForConnectionConfig(config);
        CustomCrsStore store;
        QVERIFY(store.Load(config).IsSuccess());
        const auto original = Entry();
        QVERIFY(store.Save({original}).IsSuccess());
        const auto bytes = ReadCustom(path);
        QLockFile lock(path + QStringLiteral(".lock"));
        QVERIFY(lock.tryLock(0));
        QCOMPARE(store.Save({Entry()}).code, StoreCode::Conflict);
        lock.unlock();
        mapweaver::app::detail::CustomCrsStoreAccess::SetFileOperations(store, std::make_shared<ShortCustomWrite>());
        QCOMPARE(store.Save({Entry()}).code, StoreCode::IoError);
        QCOMPARE(store.GetRecords()[0].id, original.id);
        QCOMPARE(ReadCustom(path), bytes);
        mapweaver::app::detail::CustomCrsStoreAccess::SetFileOperations(store, {});
        QVERIFY(WriteCustom(path, bytes + " "));
        QCOMPARE(store.Save({Entry()}).code, StoreCode::Conflict);
        QCOMPARE(ReadCustom(path), bytes + " ");
        QCOMPARE(store.GetRecords()[0].id, original.id);
    }
};
QTEST_GUILESS_MAIN(CustomCrsStoreTests)
#include "CustomCrsStoreTests.moc"
