#include "MainWindow.h"
#include "ConnectionDialog.h"
#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QFile>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTableWidget>
#include <QTimer>
#include <QtTest>

using namespace mapweaver;
using namespace mapweaver::app;

class WindowShellTests final : public QObject
{
    Q_OBJECT
private slots:
    void DialogDoesNotTruncateExistingLegalFields()
    {
        ConnectionRecord record;
        record.id = QUuid::createUuid();
        record.name = QString(40000, QLatin1Char('n'));
        record.url = QStringLiteral("https://maps.example.invalid/wms?value=") + QString(40000, QLatin1Char('a'));
        record.crsAliases.push_back({"LOCAL:" + std::string(40000, 'a'), {CrsDialect::Wkt, "fixture"}});
        ConnectionDialog dialog(record);
        const auto name = dialog.findChild<QLineEdit*>(QStringLiteral("connectionName"));
        const auto url = dialog.findChild<QLineEdit*>(QStringLiteral("connectionUrl"));
        QCOMPARE(name->text().size(), record.name.size());
        QCOMPARE(url->text().size(), record.url.size());
        QVERIFY(name->text() == record.name);
        QVERIFY(url->text() == record.url);
        const auto editedName = record.name + QLatin1Char('x');
        name->setText(editedName);
        QCOMPARE(name->text().size(), editedName.size());
        const auto table = dialog.findChild<QTableWidget*>(QStringLiteral("connectionAliases"));
        const auto identifier = static_cast<QLineEdit*>(table->cellWidget(0, 0));
        QCOMPARE(identifier->text().size(), static_cast<qsizetype>(record.crsAliases.front().identifier.size()));
        dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
        QVERIFY(dialog.GetConnection().name == editedName);
        QVERIFY(dialog.GetConnection().url == record.url);
        QVERIFY(dialog.GetConnection().crsAliases.front().identifier == record.crsAliases.front().identifier);
    }
    void WindowConnectionEditsNeedExplicitSaveAndCloseIsAsync()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("connections.json"));
        RuntimeOptions options;
        options.resourceLocations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
        const auto created = Runtime::Create(options);
        QVERIFY(created.IsSuccess());
        const auto runtime = *created.GetValue();
        const auto createdSession = runtime->CreateMapSession();
        QVERIFY(createdSession.IsSuccess());
        MainWindow window(runtime, *createdSession.GetValue(), path);
        QTest::failOnWarning("QWidget::setWindowModified: The window title does not contain a '[*]' placeholder");
        window.show();
        QVERIFY(!QFile::exists(path));
        bool accepted = false;
        QTimer::singleShot(0, &window, [&]
        {
            const auto dialog = qobject_cast<ConnectionDialog*>(QApplication::activeModalWidget());
            if (dialog == nullptr)
            {
                return;
            }
            dialog->findChild<QLineEdit*>(QStringLiteral("connectionName"))->setText(QStringLiteral("fixture"));
            dialog->findChild<QLineEdit*>(QStringLiteral("connectionUrl"))->setText(QStringLiteral("https://maps.example.invalid/wms"));
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            accepted = dialog->result() == QDialog::Accepted;
        });
        window.findChild<QAction*>(QStringLiteral("newConnection"))->trigger();
        QVERIFY(accepted);
        QVERIFY(window.isWindowModified());
        QVERIFY(!QFile::exists(path));
        window.findChild<QAction*>(QStringLiteral("saveConnections"))->trigger();
        QVERIFY(QFile::exists(path));
        QVERIFY(!window.isWindowModified());
        window.close();
        const auto close = runtime->Close();
        QTRY_VERIFY_WITH_TIMEOUT(close->GetState().IsQuiescent(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 5000);
    }
};

QTEST_MAIN(WindowShellTests)
#include "WindowShellTests.moc"
