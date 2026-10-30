#pragma once

#include "MainWindow.h"
#include "CrsSelectionDialog.h"
#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>
#include <QTableView>
#include <QTimer>
#include <QtTest>

namespace mapweaver_test
{
/** @brief 经正式选择器确认指定authority:code；只供强制离屏测试，等待真实准入而不代写控制器状态。 */
inline bool ChangeCanvasCrs(mapweaver::app::MainWindow& window, const QString& identifier)
{
    bool accepted = false;
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QObject::connect(&watchdog, &QTimer::timeout, &window, [&]
    {
        if (const auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
        {
            dialog->reject();
        }
    });
    QTimer::singleShot(0, &window, [&]
    {
        const auto dialog = qobject_cast<mapweaver::app::CrsSelectionDialog*>(QApplication::activeModalWidget());
        if (!dialog)
        {
            return;
        }
        QObject::connect(dialog, &QDialog::accepted, &window, [&]
        {
            accepted = true;
        });
        const auto search = dialog->findChild<QLineEdit*>(QStringLiteral("crsSearch"));
        const auto table = dialog->findChild<QTableView*>(QStringLiteral("crsTable"));
        const auto buttons = dialog->findChild<QDialogButtonBox*>(QStringLiteral("crsButtons"));
        search->setText(identifier);
        const bool found = QTest::qWaitFor([&]
        {
            return table->model()->rowCount() > 0 && table->model()->index(0, 2).data().toString() == identifier.section(QLatin1Char(':'), -1);
        }, 5000);
        if (!found)
        {
            dialog->reject();
            return;
        }
        table->setCurrentIndex(table->model()->index(0, 0));
        if (!QTest::qWaitFor([&]
        {
            return buttons->button(QDialogButtonBox::Ok)->isEnabled();
        }, 5000))
        {
            dialog->reject();
            return;
        }
        buttons->button(QDialogButtonBox::Ok)->click();
    });
    watchdog.start(12000);
    window.findChild<QAction*>(QStringLiteral("mapCrs"))->trigger();
    watchdog.stop();
    return accepted;
}
}
