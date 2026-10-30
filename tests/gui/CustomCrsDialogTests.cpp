#include "HeadlessTestMain.h"
#include "CustomCrsDialog.h"
#include "CustomCrsLibrary.h"
#include "MapController.h"
#include "GuiFixture.h"
#include <QComboBox>
#include <QAbstractButton>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <mapweaver/CrsMetadataSnapshot.h>
using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;
namespace
{
const CrsDefinition localDefinition{CrsDialect::Wkt, "ENGCRS[\"Local plane\",EDATUM[\"Local frame\"],CS[Cartesian,2],AXIS[\"east\",east,ORDER[1]],AXIS[\"north\",north,ORDER[2]],LENGTHUNIT[\"metre\",1]]"};
std::shared_ptr<const CrsSnapshot> InspectLocal(GuiFixture& fixture)
{
    const auto started = fixture.session->InspectCrs(localDefinition);
    if (!started.IsSuccess())
    {
        return {};
    }
    const auto task = *started.GetValue();
    if (!QTest::qWaitFor([&]
                         {
                             return task->GetOutcome().IsSuccess();
                         },
                         5000))
    {
        return {};
    }
    const auto metadata = task->GetOutcome().GetValue()->GetCrsMetadata();
    if (!metadata.IsSuccess())
    {
        return {};
    }
    const auto result = (*metadata.GetValue())->GetResolvedCrs();
    return result.IsSuccess() ? *result.GetValue() : nullptr;
}
void EnterDefinition(CustomCrsDialog& dialog, const QString& name, const CrsDefinition& definition)
{
    dialog.findChild<QLineEdit*>(QStringLiteral("customCrsName"))->setText(name);
    const auto dialect = dialog.findChild<QComboBox*>(QStringLiteral("customCrsDialect"));
    dialect->setCurrentIndex(dialect->findData(static_cast<int>(definition.dialect)));
    dialog.findChild<QPlainTextEdit*>(QStringLiteral("customCrsDefinition"))->setPlainText(QString::fromStdString(definition.text));
    dialog.findChild<QPushButton*>(QStringLiteral("customCrsValidate"))->click();
}
}
class CustomCrsDialogTests final : public QObject
{
    Q_OBJECT
  private slots:
    void SwitchingAndNewKeepUnsavedAndConflictedDrafts()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        const auto config = directory.filePath(QStringLiteral("connections.json"));
        CustomCrsLibrary library(fixture.session);
        QVERIFY(library.Load(config).IsSuccess());
        const CustomCrsRecord first{QUuid::createUuid(), QUuid::createUuid(), QStringLiteral("A"), {CrsDialect::Authority, "EPSG:3857"}};
        const CustomCrsRecord second{QUuid::createUuid(), QUuid::createUuid(), QStringLiteral("B"), {CrsDialect::Authority, "EPSG:4326"}};
        QVERIFY(library.Save({first, second}).IsSuccess());
        CustomCrsDialog dialog(&library);
        const auto list = dialog.findChild<QListWidget*>(QStringLiteral("customCrsList"));
        const auto name = dialog.findChild<QLineEdit*>(QStringLiteral("customCrsName"));
        const auto definition = dialog.findChild<QPlainTextEdit*>(QStringLiteral("customCrsDefinition"));
        list->setCurrentRow(0);
        EnterDefinition(dialog, QStringLiteral("A 未保存"), {CrsDialect::Authority, "EPSG:32650"});
        list->setCurrentRow(1);
        list->setCurrentRow(0);
        QCOMPARE(name->text(), QStringLiteral("A 未保存"));
        QCOMPARE(definition->toPlainText(), QStringLiteral("EPSG:32650"));
        dialog.findChild<QPushButton*>(QStringLiteral("customCrsValidate"))->click();
        const auto save = dialog.findChild<QPushButton*>(QStringLiteral("customCrsSave"));
        QTRY_VERIFY_WITH_TIMEOUT(save->isEnabled(), 5000);
        QFile external(CustomCrsStore::GetPathForConnectionConfig(config));
        QVERIFY(external.open(QIODevice::ReadOnly));
        const auto original = external.readAll();
        external.close();
        QVERIFY(external.open(QIODevice::WriteOnly));
        const auto changed = original + " ";
        QCOMPARE(external.write(changed), changed.size());
        external.close();
        save->click();
        QCOMPARE(library.GetRecords()[0].name, QStringLiteral("A"));
        list->setCurrentRow(1);
        list->setCurrentRow(0);
        QCOMPARE(name->text(), QStringLiteral("A 未保存"));
        QCOMPARE(definition->toPlainText(), QStringLiteral("EPSG:32650"));
        dialog.findChild<QPushButton*>(QStringLiteral("customCrsNew"))->click();
        name->setText(QStringLiteral("尚未保存的新条目"));
        definition->setPlainText(QString::fromStdString(localDefinition.text));
        dialog.findChild<QPushButton*>(QStringLiteral("customCrsNew"))->click();
        bool restored = false;
        for (int row = 0; row < list->count(); row++)
        {
            if (list->item(row)->text().contains(QStringLiteral("尚未保存的新条目")))
            {
                list->setCurrentRow(row);
                restored = true;
                break;
            }
        }
        QVERIFY(restored);
        QCOMPARE(name->text(), QStringLiteral("尚未保存的新条目"));
        QCOMPARE(definition->toPlainText(), QString::fromStdString(localDefinition.text));
        dialog.reject();
        QVERIFY(external.open(QIODevice::ReadOnly));
        QCOMPARE(external.readAll(), changed);
        QVERIFY(fixture.Close());
    }
    void EditingOrDeletingEntryKeepsLoadedSources()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        QVERIFY(library.Load(directory.filePath(QStringLiteral("connections.json"))).IsSuccess());
        CustomCrsDialog dialog(&library);
        EnterDefinition(dialog, QStringLiteral("活动目标"), {CrsDialect::Authority, "EPSG:3857"});
        const auto save = dialog.findChild<QPushButton*>(QStringLiteral("customCrsSave"));
        QTRY_VERIFY_WITH_TIMEOUT(save->isEnabled(), 5000);
        save->click();
        const auto original = library.GetRecords()[0];
        const auto target = library.FindResolved(original);
        QVERIFY(target);
        MapController controller(fixture.runtime, fixture.session);
        controller.SetViewport(QSize(80, 60), 1.0);
        QVERIFY(controller.RequestCanvasCrs(target).IsSuccess());
        QTRY_COMPARE_WITH_TIMEOUT(controller.GetCanvasCrs(), target, 5000);
        const auto source = fixture.Discover(QStringLiteral("/scene/red/capabilities"));
        QVERIFY(source);
        QVERIFY(controller.AddLayer(GuiFixture::Select(source)).IsSuccess());
        QTRY_VERIFY_WITH_TIMEOUT(controller.IsFrameCurrent(), 5000);
        const auto instance = controller.GetScene()->layers[0].source;
        EnterDefinition(dialog, QStringLiteral("已编辑"), {CrsDialect::Authority, "EPSG:4326"});
        QTRY_VERIFY_WITH_TIMEOUT(save->isEnabled(), 5000);
        save->click();
        QVERIFY(library.GetRecords()[0].revision != original.revision);
        QCOMPARE(controller.GetCanvasCrs(), target);
        QCOMPARE(controller.GetScene()->layers[0].source, instance);
        dialog.findChild<QPushButton*>(QStringLiteral("customCrsCopy"))->click();
        QVERIFY(!save->isEnabled());
        dialog.findChild<QPushButton*>(QStringLiteral("customCrsValidate"))->click();
        QTRY_VERIFY_WITH_TIMEOUT(save->isEnabled(), 5000);
        save->click();
        QCOMPARE(library.GetRecords().size(), 2);
        QVERIFY(library.GetRecords()[1].id != original.id);
        QTimer::singleShot(0, &dialog, [&dialog]
                           {
                               const auto question = dialog.findChild<QMessageBox*>();
                               if (question)
                               {
                                   question->button(QMessageBox::Yes)->click();
                               }
                           });
        dialog.findChild<QPushButton*>(QStringLiteral("customCrsDelete"))->click();
        QCOMPARE(library.GetRecords().size(), 1);
        QCOMPARE(controller.GetCanvasCrs(), target);
        QCOMPARE(controller.GetScene()->layers[0].source, instance);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void SameEntryRevisionReusesActualSnapshot()
    {
        GuiFixture fixture;
        CustomCrsLibrary library(fixture.session);
        CustomCrsRecord record{QUuid::createUuid(), QUuid::createUuid(), QStringLiteral("工程坐标"), localDefinition};
        const auto resolved = InspectLocal(fixture);
        QVERIFY(resolved);
        library.RememberResolved(record, resolved);
        QCOMPARE(library.FindResolved(record), resolved);
        record.name = QStringLiteral("只改名字");
        QCOMPARE(library.FindResolved(record), resolved);
        record.revision = QUuid::createUuid();
        QVERIFY(!library.FindResolved(record));
    }
    void EqualIndependentEngineeringDefinitionsStayDistinct()
    {
        GuiFixture fixture;
        CustomCrsLibrary library(fixture.session);
        const CustomCrsRecord first{QUuid::createUuid(), QUuid::createUuid(), QStringLiteral("A"), localDefinition};
        auto second = first;
        second.id = QUuid::createUuid();
        second.revision = QUuid::createUuid();
        const auto firstCrs = InspectLocal(fixture);
        const auto secondCrs = InspectLocal(fixture);
        QVERIFY(firstCrs && secondCrs);
        library.RememberResolved(first, firstCrs);
        library.RememberResolved(second, secondCrs);
        QVERIFY(library.FindResolved(first) != library.FindResolved(second));
        QCOMPARE(library.FindResolved(first), firstCrs);
    }
    void ExplicitSavePersistsButCancelAndLateValidationDoNot()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        CustomCrsLibrary library(fixture.session);
        QVERIFY(library.Load(directory.filePath(QStringLiteral("connections.json"))).IsSuccess());
        CustomCrsDialog dialog(&library);
        EnterDefinition(dialog, QStringLiteral("自定义墨卡托"), {CrsDialect::Authority, "EPSG:3857"});
        const auto save = dialog.findChild<QPushButton*>(QStringLiteral("customCrsSave"));
        QTRY_VERIFY_WITH_TIMEOUT(save->isEnabled(), 5000);
        save->click();
        QCOMPARE(library.GetRecords().size(), 1);
        const auto record = library.GetRecords()[0];
        const auto active = library.FindResolved(record);
        QVERIFY(active);
        dialog.findChild<QLineEdit*>(QStringLiteral("customCrsName"))->setText(QStringLiteral("改名"));
        save->click();
        QCOMPARE(library.GetRecords()[0].revision, record.revision);
        QCOMPARE(library.FindResolved(library.GetRecords()[0]), active);
        EnterDefinition(dialog, QStringLiteral("不能迟到保存"), {CrsDialect::Authority, "EPSG:4326"});
        dialog.reject();
        QTest::qWait(150);
        QCOMPARE(library.GetRecords()[0].name, QStringLiteral("改名"));
        CustomCrsStore reopened;
        QVERIFY(reopened.Load(directory.filePath(QStringLiteral("connections.json"))).IsSuccess());
        QCOMPARE(reopened.GetRecords()[0].name, QStringLiteral("改名"));
        QCOMPARE(active->GetDefinition().text, std::string("EPSG:3857"));
        QVERIFY(fixture.Close());
    }
    void InvalidDefinitionAndSaveConflictKeepDraftAndActiveSnapshot()
    {
        GuiFixture fixture;
        QTemporaryDir directory;
        const auto config = directory.filePath(QStringLiteral("connections.json"));
        CustomCrsLibrary library(fixture.session);
        QVERIFY(library.Load(config).IsSuccess());
        CustomCrsDialog dialog(&library);
        EnterDefinition(dialog, QStringLiteral("坏定义"), {CrsDialect::Authority, "EPSG:invalid"});
        const auto save = dialog.findChild<QPushButton*>(QStringLiteral("customCrsSave"));
        QTest::qWait(200);
        QVERIFY(!save->isEnabled());
        EnterDefinition(dialog, QStringLiteral("保留草稿"), {CrsDialect::Authority, "EPSG:3857"});
        QTRY_VERIFY_WITH_TIMEOUT(save->isEnabled(), 5000);
        QFile external(CustomCrsStore::GetPathForConnectionConfig(config));
        QVERIFY(external.open(QIODevice::WriteOnly));
        external.write("external");
        external.close();
        save->click();
        QVERIFY(library.GetRecords().isEmpty());
        QCOMPARE(dialog.findChild<QLineEdit*>(QStringLiteral("customCrsName"))->text(), QStringLiteral("保留草稿"));
        QVERIFY(!dialog.findChild<QLabel*>(QStringLiteral("customCrsStatus"))->text().isEmpty());
        dialog.reject();
        QVERIFY(fixture.Close());
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(CustomCrsDialogTests)
#include "CustomCrsDialogTests.moc"
