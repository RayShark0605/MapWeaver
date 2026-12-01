#include "CustomCrsDialog.h"
#include "WorkbenchChrome.h"
#include <mapweaver/CrsMetadataSnapshot.h>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
namespace mapweaver
{
namespace app
{
CustomCrsDialog::CustomCrsDialog(CustomCrsLibrary* inputLibrary, QWidget* parent)
    : QDialog(parent), library(inputLibrary)
{
    setWindowTitle(QStringLiteral("自定义坐标系"));
    resize(880, 580);
    const auto page = CreateWorkbenchDialogPage(this, UiIcon::Crs, QStringLiteral("自定义坐标系库"));
    const auto layout = page.body;
    const auto help = new QLabel(QStringLiteral("切换条目会保留草稿；关闭时仅舍弃未保存的修改。"), this);
    help->setWordWrap(true);
    layout->addWidget(help);
    const auto splitter = new QSplitter(this);
    const auto libraryPanel = new QWidget(splitter);
    const auto libraryLayout = new QVBoxLayout(libraryPanel);
    libraryLayout->setContentsMargins(0, 0, 2, 0);
    list = new QListWidget(libraryPanel);
    list->setAccessibleName(QStringLiteral("库中坐标系"));
    libraryLayout->addWidget(list, 1);
    list->setObjectName(QStringLiteral("customCrsList"));
    const auto editor = new QWidget(splitter);
    const auto editorLayout = new QVBoxLayout(editor);
    const auto form = new QFormLayout();
    ConfigureWorkbenchForm(form);
    name = new QLineEdit(editor);
    name->setObjectName(QStringLiteral("customCrsName"));
    name->setMaxLength(65536);
    dialect = new QComboBox(editor);
    dialect->setObjectName(QStringLiteral("customCrsDialect"));
    dialect->addItem(QStringLiteral("权威标识"), static_cast<int>(CrsDialect::Authority));
    dialect->addItem(QStringLiteral("WKT2 / WKT1 / Esri WKT"), static_cast<int>(CrsDialect::Wkt));
    dialect->addItem(QStringLiteral("PROJJSON"), static_cast<int>(CrsDialect::ProjJson));
    dialect->addItem(QStringLiteral("PROJ CRS定义"), static_cast<int>(CrsDialect::Proj));
    form->addRow(QStringLiteral("名称"), name);
    form->addRow(QStringLiteral("定义形式"), dialect);
    editorLayout->addLayout(form);
    definition = new QPlainTextEdit(editor);
    definition->setObjectName(QStringLiteral("customCrsDefinition"));
    definition->setPlaceholderText(QStringLiteral("完整坐标系定义；UTF-8最多64KiB。工程参考不会与同名或同文本的其他条目自动关联。"));
    definition->setTabChangesFocus(true);
    editorLayout->addWidget(definition, 1);
    status = new QLabel(editor);
    status->setObjectName(QStringLiteral("customCrsStatus"));
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    editorLayout->addWidget(status);
    const auto commands = new QHBoxLayout();
    const auto validate = new QPushButton(QStringLiteral("校验定义"), editor);
    validate->setObjectName(QStringLiteral("customCrsValidate"));
    save = new QPushButton(QStringLiteral("保存条目"), editor);
    save->setObjectName(QStringLiteral("customCrsSave"));
    commands->addWidget(validate);
    commands->addWidget(save);
    editorLayout->addLayout(commands);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({230, 620});
    layout->addWidget(splitter, 1);
    const auto bottom = new QHBoxLayout();
    const auto add = new QPushButton(QStringLiteral("新增"), this);
    add->setObjectName(QStringLiteral("customCrsNew"));
    const auto copy = new QPushButton(QStringLiteral("复制"), this);
    copy->setObjectName(QStringLiteral("customCrsCopy"));
    const auto remove = new QPushButton(QStringLiteral("删除…"), this);
    remove->setObjectName(QStringLiteral("customCrsDelete"));
    bottom->addWidget(add);
    bottom->addWidget(copy);
    bottom->addWidget(remove);
    bottom->addStretch();
    libraryLayout->addLayout(bottom);
    const auto close = new QDialogButtonBox(QDialogButtonBox::Close, this);
    close->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
    page.footer->addWidget(close);
    timer = new QTimer(this);
    timer->setInterval(20);
    connect(timer, &QTimer::timeout, this, &CustomCrsDialog::PollValidation);
    connect(validate, &QPushButton::clicked, this, &CustomCrsDialog::ValidateDraft);
    connect(save, &QPushButton::clicked, this, &CustomCrsDialog::SaveDraft);
    connect(name, &QLineEdit::textChanged, this, &CustomCrsDialog::UpdateSave);
    connect(definition, &QPlainTextEdit::textChanged, this, &CustomCrsDialog::DefinitionChanged);
    connect(dialect, &QComboBox::currentIndexChanged, this, &CustomCrsDialog::DefinitionChanged);
    connect(add, &QPushButton::clicked, this, &CustomCrsDialog::NewDraft);
    connect(copy, &QPushButton::clicked, this, [this]
            {
                auto copy = draft;
                copy.id = QUuid::createUuid();
                copy.revision = QUuid::createUuid();
                copy.name = name->text() + QStringLiteral("（副本）");
                copy.definition = ReadDefinition();
                SetDraft(copy);
            });
    connect(remove, &QPushButton::clicked, this, &CustomCrsDialog::DeleteEntry);
    connect(close, &QDialogButtonBox::rejected, this, &CustomCrsDialog::reject);
    connect(list, &QListWidget::currentRowChanged, this, [this](const int row)
            {
                const auto item = list->item(row);
                if (!item)
                {
                    return;
                }
                const auto id = item->data(Qt::UserRole).toUuid();
                if (library)
                {
                    for (const auto& record : library->GetRecords())
                    {
                        if (record.id == id)
                        {
                            SetDraft(record);
                            return;
                        }
                    }
                }
                for (const auto& pending : pendingDrafts)
                {
                    if (pending.original.id == id)
                    {
                        SetDraft(pending.original);
                        return;
                    }
                }
            });
    RefreshList();
    NewDraft();
}
CustomCrsDialog::~CustomCrsDialog()
{
    CancelValidation();
}
void CustomCrsDialog::reject()
{
    CancelValidation();
    QDialog::reject();
}
void CustomCrsDialog::RefreshList(const QUuid& selected)
{
    const QSignalBlocker blocker(list);
    list->clear();
    const auto add = [&](const CustomCrsRecord& record, const QString& suffix)
    {
        const auto item = new QListWidgetItem((record.name.trimmed().isEmpty() ? QStringLiteral("未命名草稿") : record.name) + suffix, list);
        item->setData(Qt::UserRole, record.id);
        if (record.id == selected)
        {
            list->setCurrentItem(item);
        }
    };
    if (library)
    {
        for (const auto& record : library->GetRecords())
        {
            const auto pending = std::find_if(pendingDrafts.begin(), pendingDrafts.end(), [&](const PendingDraft& value)
                                              {
                                                  return value.original.id == record.id;
                                              });
            const bool dirty = pending != pendingDrafts.end() && (pending->edited.name != record.name || pending->edited.definition.dialect != record.definition.dialect || pending->edited.definition.text != record.definition.text);
            add(dirty ? pending->edited : record, dirty ? QStringLiteral("（未保存）") : QString());
        }
    }
    for (const auto& pending : pendingDrafts)
    {
        const bool saved = library && std::any_of(library->GetRecords().begin(), library->GetRecords().end(), [&](const CustomCrsRecord& record)
                                                  {
                                                      return record.id == pending.original.id;
                                                  });
        if (!saved)
        {
            add(pending.edited, QStringLiteral("（未保存草稿）"));
        }
    }
}
void CustomCrsDialog::CacheCurrentDraft()
{
    if (draft.id.isNull())
    {
        return;
    }
    auto edited = draft;
    edited.name = name->text();
    edited.definition = ReadDefinition();
    if (edited.name.isEmpty() && edited.definition.text.empty())
    {
        return;
    }
    PendingDraft cached{draft, std::move(edited), resolved, task ? QStringLiteral("校验已停止；草稿保留，请重新校验。") : status->text()};
    for (auto& pending : pendingDrafts)
    {
        if (pending.original.id == draft.id)
        {
            pending = std::move(cached);
            return;
        }
    }
    pendingDrafts.push_back(std::move(cached));
}
void CustomCrsDialog::SetDraft(CustomCrsRecord record)
{
    CacheCurrentDraft();
    CancelValidation();
    const auto pending = std::find_if(pendingDrafts.begin(), pendingDrafts.end(), [&](const PendingDraft& value)
                                      {
                                          return value.original.id == record.id && value.original.revision == record.revision;
                                      });
    const auto edited = pending != pendingDrafts.end() ? pending->edited : record;
    draft = pending != pendingDrafts.end() ? pending->original : record;
    const QSignalBlocker blockName(name);
    const QSignalBlocker blockDefinition(definition);
    const QSignalBlocker blockDialect(dialect);
    name->setText(edited.name);
    dialect->setCurrentIndex(dialect->findData(static_cast<int>(edited.definition.dialect)));
    definition->setPlainText(QString::fromStdString(edited.definition.text));
    resolved = pending != pendingDrafts.end() ? pending->resolved : library ? library->FindResolved(record)
                                                                            : nullptr;
    status->setText(pending != pendingDrafts.end() ? pending->diagnostic : resolved ? QStringLiteral("已校验；当前Runtime复用同条目/定义修订的实际快照。")
                                                                                    : QStringLiteral("请校验完整定义后保存。"));
    RefreshList(record.id);
    UpdateSave();
}
void CustomCrsDialog::NewDraft()
{
    SetDraft({QUuid::createUuid(), QUuid::createUuid(), {}, {CrsDialect::Wkt, {}}});
    const QSignalBlocker blocker(list);
    list->setCurrentRow(-1);
}
CrsDefinition CustomCrsDialog::ReadDefinition() const
{
    return {static_cast<CrsDialect>(dialect->currentData().toInt()), definition->toPlainText().toUtf8().toStdString()};
}
void CustomCrsDialog::DefinitionChanged()
{
    CancelValidation();
    resolved.reset();
    status->setText(QStringLiteral("定义已改变，请重新校验。"));
    UpdateSave();
}
void CustomCrsDialog::UpdateSave()
{
    auto record = draft;
    record.name = name->text();
    record.definition = ReadDefinition();
    save->setEnabled(library && resolved && !task && CustomCrsStore::ValidateRecords({record}).IsSuccess());
}
void CustomCrsDialog::CancelValidation()
{
    timer->stop();
    if (task)
    {
        task->Cancel();
        task.reset();
    }
}
void CustomCrsDialog::ValidateDraft()
{
    CancelValidation();
    resolved.reset();
    if (!library || !library->GetSession())
    {
        UpdateSave();
        return;
    }
    const auto started = library->GetSession()->InspectCrs(ReadDefinition());
    if (!started.IsSuccess())
    {
        status->setText(QString::fromStdString(started.GetStatus().GetDiagnostic()));
    }
    else
    {
        task = *started.GetValue();
        status->setText(QStringLiteral("正在由核心校验定义…"));
        timer->start();
    }
    UpdateSave();
}
void CustomCrsDialog::PollValidation()
{
    if (!task)
    {
        return;
    }
    const auto outcome = task->GetOutcome();
    if (!outcome.IsSuccess())
    {
        return;
    }
    task.reset();
    timer->stop();
    const auto metadata = outcome.GetValue()->GetCrsMetadata();
    const auto interpreted = metadata.IsSuccess() ? (*metadata.GetValue())->GetResolvedCrs() : Result<std::shared_ptr<const CrsSnapshot>>::Failure(metadata.GetStatus());
    if (interpreted.IsSuccess())
    {
        resolved = *interpreted.GetValue();
        status->setText(QStringLiteral("定义校验通过。%1\n保存不会改变当前画布或已加载图层。").arg(QString::fromStdString((*metadata.GetValue())->GetName())));
    }
    else
    {
        status->setText(QString::fromStdString(interpreted.GetStatus().GetDiagnostic()));
    }
    UpdateSave();
}
void CustomCrsDialog::SaveDraft()
{
    if (!save->isEnabled() || !library || !resolved)
    {
        return;
    }
    auto candidate = draft;
    candidate.name = name->text();
    candidate.definition = ReadDefinition();
    if (candidate.definition.dialect != draft.definition.dialect || candidate.definition.text != draft.definition.text)
    {
        candidate.revision = QUuid::createUuid();
    }
    auto records = library->GetRecords();
    bool replaced = false;
    for (auto& record : records)
    {
        if (record.id == candidate.id)
        {
            record = candidate;
            replaced = true;
            break;
        }
    }
    if (!replaced)
    {
        records.push_back(candidate);
    }
    const auto result = library->Save(records);
    if (!result.IsSuccess())
    {
        status->setText(result.diagnostic);
        return;
    }
    library->RememberResolved(candidate, resolved);
    pendingDrafts.erase(std::remove_if(pendingDrafts.begin(), pendingDrafts.end(), [&](const PendingDraft& pending)
                                       {
                                           return pending.original.id == candidate.id;
                                       }),
                        pendingDrafts.end());
    draft = candidate;
    RefreshList(candidate.id);
    status->setText(QStringLiteral("条目已保存；关闭管理器或取消坐标系选择不会撤销此次保存。"));
}
void CustomCrsDialog::DeleteEntry()
{
    if (!library)
    {
        return;
    }
    auto records = library->GetRecords();
    for (int index = 0; index < records.size(); index++)
    {
        if (records[index].id != draft.id)
        {
            continue;
        }
        if (QMessageBox::question(this, QStringLiteral("删除自定义坐标系"), QStringLiteral("确定从库中删除此条目？当前画布和已加载图层仍保留原定义。"), QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        {
            return;
        }
        records.removeAt(index);
        const auto result = library->Save(records);
        if (!result.IsSuccess())
        {
            status->setText(result.diagnostic);
            return;
        }
        const auto deletedId = draft.id;
        pendingDrafts.erase(std::remove_if(pendingDrafts.begin(), pendingDrafts.end(), [&](const PendingDraft& pending)
                                           {
                                               return pending.original.id == deletedId;
                                           }),
                            pendingDrafts.end());
        draft = CustomCrsRecord();
        RefreshList();
        NewDraft();
        status->setText(QStringLiteral("条目已删除；已加载内容不受影响。"));
        return;
    }
    const auto deletedId = draft.id;
    pendingDrafts.erase(std::remove_if(pendingDrafts.begin(), pendingDrafts.end(), [&](const PendingDraft& pending)
                                       {
                                           return pending.original.id == deletedId;
                                       }),
                        pendingDrafts.end());
    draft = CustomCrsRecord();
    NewDraft();
}
}
}
