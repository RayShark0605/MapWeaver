#include "GuiFixture.h"
#include "HeadlessTestMain.h"
#include "WmtsLayerDialog.h"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QTimer>

using namespace mapweaver;
using namespace mapweaver::app;
using namespace mapweaver_test;

class WmtsTemplateDialogTests final : public QObject
{
    Q_OBJECT
  private:
    WmtsLayerSelection BaseChoice(GuiFixture& fixture, const QString& name)
    {
        WmtsLayerSelection choice;
        WmtsConnectionSpec connection;
        connection.url = fixture.Url(QStringLiteral("/wmts-template-fixture/") + name + QStringLiteral(".xml?SERVICE=WMTS")).toStdString();
        const auto result = fixture.session->DiscoverWmts(connection);
        if (!result.IsSuccess())
        {
            return choice;
        }
        const auto task = *result.GetValue();
        if (!QTest::qWaitFor([&] { return task->GetOutcome().IsSuccess(); }, 6000))
        {
            return choice;
        }
        const auto catalog = task->GetOutcome().GetValue()->GetWmtsSource();
        if (catalog.IsSuccess())
        {
            choice.source = *catalog.GetValue();
            choice.layer = "chart";
            choice.style = "default";
            choice.matrixSet = "grid";
            choice.format = "image/png";
        }
        return choice;
    }

  private slots:
    void DefaultAndExplicitTemplateChoices()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        auto both = BaseChoice(fixture, QStringLiteral("both"));
        QVERIFY(both.source);
        // 出图有 KVP 时直接返回，且根本不触发模态事件循环。
        bool unexpectedDialog = false;
        QTimer unexpected;
        unexpected.setSingleShot(true);
        QObject::connect(&unexpected, &QTimer::timeout, [&]
        {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            {
                unexpectedDialog = true;
                dialog->reject();
            }
        });
        unexpected.start(0);
        QVERIFY(ChooseWmtsLayer(both, nullptr, false));
        unexpected.stop();
        QVERIFY(!unexpectedDialog);
        QCOMPARE(both.tileTemplateId, std::uint64_t(0));
        std::uint64_t tileId = 0, infoId = 0;
        bool distinctLabels = false, noWireUrl = false, independent = false;
        QTimer::singleShot(0, [&]
        {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog)
            {
                return;
            }
            const auto tile = dialog->findChild<QComboBox*>(QStringLiteral("wmtsTileTemplate"));
            const auto info = dialog->findChild<QComboBox*>(QStringLiteral("wmtsInfoTemplate0"));
            if (tile && info && tile->count() == 3 && info->count() == 3)
            {
                distinctLabels = tile->itemText(1) != tile->itemText(2) && info->itemText(1) != info->itemText(2);
                noWireUrl = !tile->itemText(2).contains(QStringLiteral("/wmts-template-fixture/")) && !info->itemText(1).contains(QStringLiteral("://"));
                tile->setCurrentIndex(2);
                independent = info->currentData().toULongLong() == 0;
                info->setCurrentIndex(1);
                tileId = tile->currentData().toULongLong();
                infoId = info->currentData().toULongLong();
                dialog->accept();
            }
            else
            {
                dialog->reject();
            }
        });
        QVERIFY(ChooseWmtsLayer(both, nullptr, true));
        QVERIFY(tileId && infoId && distinctLabels && noWireUrl && independent);
        QCOMPARE(both.tileTemplateId, tileId);
        QCOMPARE(both.featureInfoTemplateIds.size(), std::size_t(1));
        QCOMPARE(both.featureInfoTemplateIds.front().first, std::string("application/json"));
        QCOMPARE(both.featureInfoTemplateIds.front().second, infoId);
        QVERIFY(both.binding == WmtsTileBinding::Automatic);

        auto rest = BaseChoice(fixture, QStringLiteral("rest"));
        QVERIFY(rest.source);
        bool initiallyDisabled = false, unchosenInfoIsOptional = false;
        QTimer::singleShot(0, [&]
        {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog)
            {
                return;
            }
            const auto tile = dialog->findChild<QComboBox*>(QStringLiteral("wmtsTileTemplate"));
            const auto info = dialog->findChild<QComboBox*>(QStringLiteral("wmtsInfoTemplate0"));
            const auto buttons = dialog->findChild<QDialogButtonBox*>();
            if (tile && info && buttons && tile->count() == 3 && info->count() == 3)
            {
                const auto ok = buttons->button(QDialogButtonBox::Ok);
                initiallyDisabled = !ok->isEnabled() && !tile->currentData().isValid();
                tile->setCurrentIndex(2);
                unchosenInfoIsOptional = ok->isEnabled() && info->currentData().toULongLong() == 0;
            }
            dialog->reject();
        });
        QVERIFY(!ChooseWmtsLayer(rest, nullptr, false));
        QVERIFY(initiallyDisabled && unchosenInfoIsOptional);
        QCOMPARE(rest.tileTemplateId, std::uint64_t(0));
        QVERIFY(rest.featureInfoTemplateIds.empty());
        QCOMPARE(fixture.RequestCount(QStringLiteral("/wmts-template-fixture/kvp")), std::uint32_t(0));
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(WmtsTemplateDialogTests)
#include "WmtsTemplateDialogTests.moc"
