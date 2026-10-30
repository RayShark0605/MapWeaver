#include "HeadlessTestMain.h"
#include "MapViewDialog.h"
#include "MapController.h"
#include "GuiFixture.h"
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>

using namespace mapweaver;
using namespace mapweaver::app;
using mapweaver_test::GuiFixture;

namespace
{
void FillExtent(MapViewDialog& dialog, const QStringList& values)
{
    const QStringList names{QStringLiteral("viewMinX"), QStringLiteral("viewMinY"), QStringLiteral("viewMaxX"), QStringLiteral("viewMaxY")};
    for (int index = 0; index < names.size(); index++)
    {
        dialog.findChild<QLineEdit*>(names[index])->setText(values[index]);
    }
}
QPushButton* ApplyButton(MapViewDialog& dialog)
{
    return dialog.findChild<QDialogButtonBox*>(QStringLiteral("viewButtons"))->button(QDialogButtonBox::Ok);
}
} // namespace
class MapViewDialogTests final : public QObject
{
    Q_OBJECT
private slots:
    void ExplicitCrsAndExtentAreValidatedByCore()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        MapViewDialog dialog(&controller, fixture.session, nullptr);
        const auto definition = dialog.findChild<QPlainTextEdit*>(QStringLiteral("targetCrsDefinition"));
        const auto resolve = dialog.findChild<QPushButton*>(QStringLiteral("resolveTargetCrs"));
        QVERIFY(definition && resolve);
        QVERIFY(!ApplyButton(dialog)->isEnabled());
        definition->setPlainText(QStringLiteral("EPSG:32650"));
        FillExtent(dialog, {QStringLiteral("500000"), QStringLiteral("3200000"), QStringLiteral("500240"), QStringLiteral("3200120")});
        resolve->click();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return ApplyButton(dialog)->isEnabled();
                                },
                                5000));
        QVERIFY(!controller.GetScene()); // 解析/编辑本身不提交地图场景。
        ApplyButton(dialog)->click();
        QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
        const auto view = dialog.GetView();
        QVERIFY(view.IsSuccess());
        QCOMPARE(view.GetValue()->crs->GetKind(), CrsKind::Projected);
        QCOMPARE(view.GetValue()->crs->GetAxes().size(), std::size_t(2));
        QVERIFY(controller.ApplyView(*view.GetValue()).IsSuccess());
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return controller.GetWorkState() == MapWorkState::Empty;
                                },
                                5000));
        QCOMPARE(fixture.Requests().size(), qsizetype(0));
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void ChangedDefinitionCannotAdoptLatePreviousCrs()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        MapViewDialog dialog(&controller, fixture.session, nullptr);
        const auto definition = dialog.findChild<QPlainTextEdit*>(QStringLiteral("targetCrsDefinition"));
        const auto resolve = dialog.findChild<QPushButton*>(QStringLiteral("resolveTargetCrs"));
        const auto status = dialog.findChild<QLabel*>(QStringLiteral("crsValidationStatus"));
        definition->setPlainText(QStringLiteral("EPSG:4326"));
        FillExtent(dialog, {QStringLiteral("10"), QStringLiteral("20"), QStringLiteral("70"), QStringLiteral("50")});
        resolve->click();
        definition->setPlainText(QStringLiteral("EPSG:0"));
        FillExtent(dialog, {QStringLiteral("10"), QStringLiteral("20"), QStringLiteral("70"), QStringLiteral("50")});
        resolve->click();
        QVERIFY(QTest::qWaitFor([&]
                                {
                                    return status->text().contains(QStringLiteral("失败"));
                                },
                                5000));
        QVERIFY(!ApplyButton(dialog)->isEnabled());
        QVERIFY(!dialog.GetView().IsSuccess());
        QVERIFY(!controller.GetScene());
        definition->setPlainText(QString(40000, QChar(0x4e2d)));
        resolve->click();
        QVERIFY(!ApplyButton(dialog)->isEnabled());
        QCOMPARE(definition->toPlainText().size(), qsizetype(40000)); // 拒绝超额UTF-8定义，不静默截断。
        QVERIFY(status->text().contains(QStringLiteral("64KiB")));
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
    void MissingNonfiniteAndReversedExtentCannotBeAccepted()
    {
        GuiFixture fixture;
        QVERIFY(fixture.session);
        MapController controller(fixture.runtime, fixture.session);
        QVERIFY(controller.SetViewport(QSize(240, 120), 1.0).IsSuccess());
        const auto crs = fixture.Resolve("EPSG:32650");
        QVERIFY(crs);
        MapViewDialog dialog(&controller, fixture.session, crs);
        QVERIFY(!ApplyButton(dialog)->isEnabled());
        FillExtent(dialog, {QStringLiteral("nan"), QStringLiteral("0"), QStringLiteral("20"), QStringLiteral("10")});
        QVERIFY(!ApplyButton(dialog)->isEnabled());
        FillExtent(dialog, {QStringLiteral("20"), QStringLiteral("0"), QStringLiteral("10"), QStringLiteral("10")});
        QVERIFY(!ApplyButton(dialog)->isEnabled());
        FillExtent(dialog, {QStringLiteral("500000"), QStringLiteral("3200000"), QStringLiteral("500240"), QStringLiteral("3200120")});
        QVERIFY(ApplyButton(dialog)->isEnabled());
        ApplyButton(dialog)->click();
        QVERIFY(dialog.GetView().IsSuccess());
        QCOMPARE(dialog.GetView().GetValue()->crs, crs);
        controller.PrepareClose();
        QVERIFY(fixture.Close());
    }
};
MAPWEAVER_HEADLESS_TEST_MAIN(MapViewDialogTests)
#include "MapViewDialogTests.moc"
