#include "TemplateSection.h"

#include "src/model/Role.h"
#include "src/network/TemplateFetcher.h"
#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/pages/server/PermissionNames.h"
#include "src/ui/CurrentPageStack.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QVBoxLayout>

using namespace synapsys::model;
namespace templates = synapsys::templates;
namespace tmpl = synapsys::model::tmpl;

namespace {
    /** @brief The steps, as pages of the stack. */
    enum Step { Source = 0, Preview = 1, Done = 2 };

    /** @brief How many channel names a note lists before "and N more". */
    constexpr int kNamesListed = 5;

    /** @brief How wide a channel's kind menu is: room for the longest kind's name. */
    constexpr int kKindWidth = 132;

    /**
     * @brief Lets a name give way when its row is narrow, shown whole on hover.
     *
     * A label asks for its whole text, so one long role name would otherwise
     * push its card, and the section, past the window's edge.
     */
    void shrinkable(QLabel* label, const QString& whole) {
        // A minimum of its own replaces the label's, which is its whole text.
        label->setMinimumWidth(40);
        // A tooltip shows anything that looks like markup as markup: escaped, it is only text.
        label->setToolTip(synapsys::ui::plainToolTip(whole));
    }

    /** @brief The kinds a channel may be given, in the order Create channel offers them. */
    QVector<ChannelType> offeredKinds() {
        QVector<ChannelType> out;
        for (ChannelType t : allChannelTypes())
            if (canCreateChannelType(t)) out << t;
        return out;
    }

    /** @return A kind's name, as the Create channel dialog says it. */
    QString kindName(ChannelType t) {
        const char* key = "label.typeText";
        switch (t) {
            case ChannelType::Announcements: key = "label.typeAnnouncements"; break;
            case ChannelType::Forum:         key = "label.typeForum";         break;
            case ChannelType::List:          key = "label.typeList";          break;
            case ChannelType::Docs:          key = "label.typeDocs";          break;
            case ChannelType::Media:         key = "label.typeMedia";         break;
            case ChannelType::Calendar:      key = "label.typeCalendar";      break;
            case ChannelType::Scheduling:    key = "label.typeScheduling";    break;
            case ChannelType::Rules:         key = "label.typeRules";         break;
            case ChannelType::Voice:         key = "label.typeVoice";         break;
            case ChannelType::Streaming:     key = "label.typeStreaming";     break;
            case ChannelType::Text:          break;
        }
        return QCoreApplication::translate("CreateChannelDialog", key);
    }

    /**
     * @brief A card with a heading and a hint over what is added to its layout.
     * @return The card; its layout is a QVBoxLayout.
     */
    QFrame* card(QLabel*& heading, QLabel*& hint, QWidget* parent) {
        auto* frame = new QFrame(parent);
        frame->setObjectName("templateCard");
        auto* v = new QVBoxLayout(frame);
        v->setContentsMargins(16, 14, 16, 14);
        v->setSpacing(4);

        heading = new QLabel(frame);
        heading->setObjectName("sectionHeader");
        v->addWidget(heading);

        hint = new QLabel(frame);
        hint->setObjectName("memberNote");
        hint->setWordWrap(true);
        v->addWidget(hint);
        v->addSpacing(6);
        return frame;
    }

    /** @brief Removes and deletes everything in a layout. */
    void clearLayout(QLayout* layout) {
        while (QLayoutItem* item = layout->takeAt(0)) {
            if (QWidget* w = item->widget()) w->deleteLater();
            else if (QLayout* inner = item->layout()) clearLayout(inner);
            delete item;
        }
    }

    /** @return Names joined, the first few only, with how many more. */
    QString someNames(const QStringList& names) {
        if (names.size() <= kNamesListed) return names.join(QStringLiteral(", "));
        // Filled in at once, so a name that looks like %2 stays as it is.
        return TemplateSection::tr("label.templateNoteMore")
            .arg(names.mid(0, kNamesListed).join(QStringLiteral(", ")), QString::number(names.size() - kNamesListed));
    }
}

TemplateSection::TemplateSection(synapsys::session::ClientSession* session, QStandardItemModel* channels, QWidget* parent)
    : QWidget(parent), session_(session), channels_(channels) {
    setObjectName("templateSection");

    // Before the steps: the text box's handlers reach it.
    fetcher_ = new synapsys::network::TemplateFetcher(this);
    connect(fetcher_, &synapsys::network::TemplateFetcher::fetched, this, [this](const QByteArray& json) {
        lookupOver();

        // Shown as it came, for the owner to see what was fetched.
        filling_ = true;
        paste_->setPlainText(QString::fromUtf8(json));
        filling_ = false;
        fileName_ = tr("label.templateFromCode").arg(lookedUp_);
        readBytes(json);
    });
    connect(fetcher_, &synapsys::network::TemplateFetcher::failed, this,
            [this](synapsys::network::TemplateFetcher::Failure why, int wait) {
        using Failure = synapsys::network::TemplateFetcher::Failure;
        lookupOver();

        switch (why) {
            case Failure::NotFound:    readError_->setText(tr("label.templateErrorNotFound")); break;
            case Failure::TooLarge:    readError_->setText(tr("label.templateErrorTooLarge")); break;
            case Failure::Unreachable: readError_->setText(tr("label.templateErrorUnreachable")); break;
            case Failure::Busy:
                readError_->setText(wait > 0 ? tr("label.templateErrorBusy").arg(wait) : tr("label.templateErrorBusySoon"));
                break;
        }
        readError_->show();
    });

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);

    // As large as the step it shows.
    steps_ = new synapsys::ui::CurrentPageStack(this);
    steps_->setObjectName("templateSteps");
    steps_->addWidget(buildSource());
    steps_->addWidget(buildPreview());
    steps_->addWidget(buildDone());
    v->addWidget(steps_);

    retranslate();
}

// --- The three steps ------------------------------------------------------------------

QWidget* TemplateSection::buildSource() {
    auto* page = new QWidget(this);
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(16);

    sourceIntro_ = new QLabel(page);
    sourceIntro_->setObjectName("memberNote");
    sourceIntro_->setWordWrap(true);
    v->addWidget(sourceIntro_);

    // The JSON: from a file, or pasted.
    QFrame* json = card(jsonHeading_, jsonHint_, page);
    auto* jsonLayout = static_cast<QVBoxLayout*>(json->layout());

    auto* openRow = new QHBoxLayout;
    openRow->setSpacing(12);
    open_ = new QPushButton(json);
    open_->setCursor(Qt::PointingHandCursor);
    orPaste_ = new QLabel(json);
    orPaste_->setObjectName("memberNote");
    openRow->addWidget(open_);
    openRow->addWidget(orPaste_);
    openRow->addStretch(1);
    jsonLayout->addLayout(openRow);

    paste_ = new QPlainTextEdit(json);
    paste_->setObjectName("templatePaste");
    paste_->setLineWrapMode(QPlainTextEdit::NoWrap);
    paste_->setTabChangesFocus(true);
    paste_->setFixedHeight(150);
    jsonLayout->addSpacing(4);
    jsonLayout->addWidget(paste_);
    v->addWidget(json);

    connect(open_, &QPushButton::clicked, this, &TemplateSection::openFile);
    connect(paste_, &QPlainTextEdit::textChanged, this, [this] {
        // Typed over, it is no longer the file that was opened, nor what is being looked up.
        if (!filling_) {
            fileName_.clear();
            if (fetcher_->busy()) {
                fetcher_->cancel();
                lookupOver();
            }
        }
        read_->setEnabled(!paste_->document()->isEmpty() && !fetcher_->busy());
        readError_->hide();
    });

    // Add, or replace.
    QLabel* unusedHint = nullptr;
    QFrame* how = card(howHeading_, unusedHint, page);
    unusedHint->hide();
    auto* howLayout = static_cast<QVBoxLayout*>(how->layout());

    auto* group = new QButtonGroup(how);
    add_ = new QRadioButton(how);
    add_->setChecked(true);
    addHint_ = new QLabel(how);
    addHint_->setObjectName("memberNote");
    addHint_->setWordWrap(true);
    addHint_->setContentsMargins(26, 0, 0, 6);

    replace_ = new QRadioButton(how);
    replace_->setEnabled(false);
    replaceHint_ = new QLabel(how);
    replaceHint_->setObjectName("memberNote");
    replaceHint_->setWordWrap(true);
    replaceHint_->setContentsMargins(26, 0, 0, 0);

    group->addButton(add_);
    group->addButton(replace_);
    howLayout->addWidget(add_);
    howLayout->addWidget(addHint_);
    howLayout->addWidget(replace_);
    howLayout->addWidget(replaceHint_);
    v->addWidget(how);

    readError_ = synapsys::ui::plainLabel(new QLabel(page));
    readError_->setObjectName("templateError");
    readError_->setWordWrap(true);
    readError_->hide();
    v->addWidget(readError_);

    auto* actions = new QHBoxLayout;
    read_ = new QPushButton(page);
    read_->setProperty("class", "primary");
    read_->setCursor(Qt::PointingHandCursor);
    read_->setEnabled(false);
    actions->addStretch(1);
    actions->addWidget(read_);
    v->addLayout(actions);

    connect(read_, &QPushButton::clicked, this, &TemplateSection::readTemplate);

    // The other way: this server, saved as a template of SynapSYS's own.
    QFrame* save = card(exportHeading_, exportHint_, page);
    auto* saveLayout = static_cast<QVBoxLayout*>(save->layout());
    auto* saveRow = new QHBoxLayout;
    saveRow->setSpacing(12);
    export_ = new QPushButton(save);
    export_->setCursor(Qt::PointingHandCursor);
    exportStatus_ = synapsys::ui::plainLabel(new QLabel(save));
    exportStatus_->setObjectName("memberNote");
    exportStatus_->setWordWrap(true);
    saveRow->addWidget(export_);
    saveRow->addWidget(exportStatus_, 1);
    saveLayout->addLayout(saveRow);
    v->addSpacing(8);
    v->addWidget(save);
    v->addStretch(1);

    connect(export_, &QPushButton::clicked, this, &TemplateSection::saveTemplate);
    return page;
}

QWidget* TemplateSection::buildPreview() {
    auto* page = new QWidget(this);
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(12);

    auto* header = new QHBoxLayout;
    header->setSpacing(12);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(3);
    previewTitle_ = synapsys::ui::plainLabel(new QLabel(page));
    previewTitle_->setObjectName("templateTitle");
    previewSummary_ = synapsys::ui::plainLabel(new QLabel(page));
    previewSummary_->setObjectName("memberNote");
    previewSummary_->setWordWrap(true);
    titles->addWidget(previewTitle_);
    titles->addWidget(previewSummary_);
    another_ = new QPushButton(page);
    another_->setCursor(Qt::PointingHandCursor);
    header->addLayout(titles, 1);
    header->addWidget(another_, 0, Qt::AlignTop);
    v->addLayout(header);

    connect(another_, &QPushButton::clicked, this, [this] { steps_->setCurrentIndex(Source); });

    auto* columns = new QHBoxLayout;
    columns->setSpacing(10);

    // The channels, a row each under its category.
    QFrame* channels = card(channelsHeading_, channelsHint_, page);
    channelRows_ = new QVBoxLayout;
    channelRows_->setSpacing(2);
    static_cast<QVBoxLayout*>(channels->layout())->addLayout(channelRows_);
    static_cast<QVBoxLayout*>(channels->layout())->addStretch(1);
    columns->addWidget(channels, 5);

    auto* right = new QVBoxLayout;
    right->setSpacing(10);

    QFrame* roles = card(rolesHeading_, rolesHint_, page);
    auto* rolesLayout = static_cast<QVBoxLayout*>(roles->layout());
    roleRows_ = new QVBoxLayout;
    roleRows_->setSpacing(2);
    rolesLayout->addLayout(roleRows_);

    auto* line = new QFrame(roles);
    line->setObjectName("templateRule");
    line->setFixedHeight(1);
    rolesLayout->addSpacing(6);
    rolesLayout->addWidget(line);
    rolesLayout->addSpacing(6);

    everyone_ = new QCheckBox(roles);
    everyoneHint_ = synapsys::ui::plainLabel(new QLabel(roles));
    everyoneHint_->setObjectName("memberNote");
    everyoneHint_->setWordWrap(true);
    everyoneHint_->setContentsMargins(26, 0, 0, 0);
    rolesLayout->addWidget(everyone_);
    rolesLayout->addWidget(everyoneHint_);

    dividers_ = new QCheckBox(roles);
    dividers_->setChecked(true);
    rolesLayout->addWidget(dividers_);
    right->addWidget(roles);

    connect(everyone_, &QCheckBox::toggled, this, &TemplateSection::refresh);
    connect(dividers_, &QCheckBox::toggled, this, &TemplateSection::refresh);

    QLabel* unusedHint = nullptr;
    QFrame* notes = card(notesHeading_, unusedHint, page);
    unusedHint->hide();
    notes_ = new QVBoxLayout;
    notes_->setSpacing(7);
    static_cast<QVBoxLayout*>(notes->layout())->addLayout(notes_);
    right->addWidget(notes);
    right->addStretch(1);

    columns->addLayout(right, 4);
    v->addLayout(columns);

    importError_ = synapsys::ui::plainLabel(new QLabel(page));
    importError_->setObjectName("templateError");
    importError_->setWordWrap(true);
    importError_->hide();
    v->addWidget(importError_);

    auto* footer = new QHBoxLayout;
    footer->setSpacing(10);
    footer_ = new QLabel(page);
    footer_->setObjectName("templateFooter");
    footer_->setWordWrap(true);
    cancel_ = new QPushButton(page);
    cancel_->setCursor(Qt::PointingHandCursor);
    import_ = new QPushButton(page);
    import_->setProperty("class", "primary");
    import_->setCursor(Qt::PointingHandCursor);
    footer->addWidget(footer_, 1);
    footer->addWidget(cancel_);
    footer->addWidget(import_);
    v->addLayout(footer);

    connect(cancel_, &QPushButton::clicked, this, &TemplateSection::reset);
    connect(import_, &QPushButton::clicked, this, &TemplateSection::startImport);
    return page;
}

QWidget* TemplateSection::buildDone() {
    auto* page = new QWidget(this);
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(16);

    auto* header = new QHBoxLayout;
    header->setSpacing(14);
    auto* mark = new QLabel(QStringLiteral("✓"), page);
    mark->setObjectName("templateDoneMark");
    mark->setAlignment(Qt::AlignCenter);
    mark->setFixedSize(40, 40);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(3);
    doneTitle_ = synapsys::ui::plainLabel(new QLabel(page));
    doneTitle_->setObjectName("templateTitle");
    doneText_ = new QLabel(page);
    doneText_->setObjectName("memberNote");
    doneText_->setWordWrap(true);
    titles->addWidget(doneTitle_);
    titles->addWidget(doneText_);
    header->addWidget(mark, 0, Qt::AlignTop);
    header->addLayout(titles, 1);
    v->addLayout(header);

    QLabel* unusedHint = nullptr;
    auto* forums = card(forumsHeading_, unusedHint, page);
    unusedHint->hide();
    forumsText_ = synapsys::ui::plainLabel(new QLabel(forums));
    forumsText_->setObjectName("templateNoteText");
    forumsText_->setWordWrap(true);
    static_cast<QVBoxLayout*>(forums->layout())->addWidget(forumsText_);
    forumsCard_ = forums;
    v->addWidget(forums);

    auto* next = card(nextHeading_, unusedHint, page);
    unusedHint->hide();
    auto* nextLayout = static_cast<QVBoxLayout*>(next->layout());
    const Next targets[3] = { Next::Members, Next::Channels, Next::Invites };
    for (int i = 0; i < 3; ++i) {
        auto* row = new QHBoxLayout;
        row->setSpacing(16);
        auto* text = new QVBoxLayout;
        text->setSpacing(2);
        nextTitles_[i] = new QLabel(next);
        nextTitles_[i]->setObjectName("recoveryCardHeading");
        nextInfos_[i] = new QLabel(next);
        nextInfos_[i]->setObjectName("memberNote");
        nextInfos_[i]->setWordWrap(true);
        text->addWidget(nextTitles_[i]);
        text->addWidget(nextInfos_[i]);
        nextButtons_[i] = new QPushButton(next);
        nextButtons_[i]->setMinimumWidth(140);
        nextButtons_[i]->setCursor(Qt::PointingHandCursor);
        row->addLayout(text, 1);
        row->addWidget(nextButtons_[i], 0, Qt::AlignVCenter);
        nextLayout->addLayout(row);
        if (i < 2) nextLayout->addSpacing(8);

        const Next where = targets[i];
        connect(nextButtons_[i], &QPushButton::clicked, this, [this, where] { emit nextRequested(where); });
    }
    v->addWidget(next);

    auto* actions = new QHBoxLayout;
    importAnother_ = new QPushButton(page);
    importAnother_->setCursor(Qt::PointingHandCursor);
    actions->addStretch(1);
    actions->addWidget(importAnother_);
    v->addLayout(actions);
    v->addStretch(1);

    connect(importAnother_, &QPushButton::clicked, this, &TemplateSection::reset);
    return page;
}

// --- Choosing -----------------------------------------------------------------------------

void TemplateSection::openFile() {
    const QString path = QFileDialog::getOpenFileName(this, tr("dialog.templateOpen.title"), QString(), tr("dialog.templateOpen.filter"));
    if (path.isEmpty()) return;

    // A file opened instead of what was being looked up wins.
    fetcher_->cancel();
    lookupOver();

    // Its size before a byte of it is read.
    const QFileInfo info(path);
    QFile file(path);
    if (info.size() > templates::kMaxFileBytes) {
        readError_->setText(tr("label.templateErrorTooLarge"));
        readError_->show();
        return;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        readError_->setText(tr("label.templateErrorUnreadable"));
        readError_->show();
        return;
    }

    const QByteArray bytes = file.read(templates::kMaxFileBytes + 1);
    filling_ = true;
    paste_->setPlainText(QString::fromUtf8(bytes));
    filling_ = false;
    fileName_ = info.fileName();

    // A file is read as it is: whatever it holds, nothing is looked up for it.
    readBytes(bytes);
}

void TemplateSection::readTemplate() {
    // JSON has braces; a link or a code has none, and is looked up.
    const QString text = paste_->toPlainText();
    if (text.contains(QLatin1Char('{'))) {
        readBytes(text.toUtf8());
        return;
    }

    const auto code = synapsys::network::TemplateFetcher::codeFrom(text);
    if (!code) {
        readError_->setText(tr("label.templateErrorNoCode"));
        readError_->show();
        return;
    }

    lookedUp_ = *code;
    readError_->hide();
    read_->setEnabled(false);
    read_->setText(tr("button.templateFetching"));
    fetcher_->fetch(*code);
}

void TemplateSection::lookupOver() {
    read_->setText(tr("button.templateRead"));
    read_->setEnabled(!paste_->document()->isEmpty());
}

void TemplateSection::readBytes(const QByteArray& json) {
    QStringList taken;
    for (const RoleDef& r : session_->roles()) taken << r.name;

    // Categories' names are unique; when replacing, the ones there are make way.
    QStringList categories;
    if (!replace_->isChecked() && channels_)
        for (int row = 0; row < channels_->rowCount(); ++row) categories << channels_->item(row)->text();

    const auto result = templates::read(json, taken, tr("label.templateGeneral"), categories);
    if (!result.draft) {
        switch (result.error) {
            case templates::ReadError::TooLarge:     readError_->setText(tr("label.templateErrorTooLarge"));    break;
            case templates::ReadError::NotJson:      readError_->setText(tr("label.templateErrorNotJson"));     break;
            case templates::ReadError::TooMany:      readError_->setText(tr("label.templateErrorTooMany"));     break;
            case templates::ReadError::NotATemplate:
            case templates::ReadError::None:         readError_->setText(tr("label.templateErrorNotTemplate")); break;
        }
        readError_->show();
        return;
    }

    draft_ = *result.draft;
    readError_->hide();
    importError_->hide();
    fillPreview();
    steps_->setCurrentIndex(Preview);
}

void TemplateSection::saveTemplate() {
    const QString suggested = (serverName_.isEmpty() ? QStringLiteral("server") : serverName_) + QStringLiteral("-template.json");
    const QString path = QFileDialog::getSaveFileName(this, tr("dialog.templateSave.title"), suggested, tr("dialog.templateOpen.filter"));
    if (path.isEmpty()) return;

    export_->setEnabled(false);
    exportStatus_->setText(tr("label.templateSaving"));
    emit requestExport(currentShape(), path);
}

templates::ServerShape TemplateSection::currentShape() const {
    templates::ServerShape shape;
    shape.name = serverName_;
    shape.roles = session_->roles();
    if (!channels_) return shape;

    // The tree as the owner sees it: every category, and every channel in it.
    for (int row = 0; row < channels_->rowCount(); ++row) {
        const QStandardItem* categoryItem = channels_->item(row);
        templates::ServerShape::Category category;
        category.id = categoryItem->data(PersistentIdRole).toString().toULongLong();
        category.name = categoryItem->text();
        category.overwrites = session_->overwritesFor(category.id, true);

        for (int c = 0; c < categoryItem->rowCount(); ++c) {
            const QStandardItem* channelItem = categoryItem->child(c);
            templates::ServerShape::Channel channel;
            channel.id = channelItem->data(PersistentIdRole).toString().toULongLong();
            channel.name = channelItem->text();
            channel.type = static_cast<ChannelType>(channelItem->data(ChannelTypeRole).toInt());
            // Following its category, or its own set: the tree tells the owner which.
            channel.synced = session_->channelSynced(channel.id);
            channel.overwrites = session_->overwritesFor(channel.id, false);
            category.channels.append(channel);
        }
        shape.categories.append(category);
    }
    return shape;
}

void TemplateSection::onExported(const QString& path) {
    export_->setEnabled(true);
    exportStatus_->setText(tr("label.templateSaved").arg(QFileInfo(path).fileName()));
}

void TemplateSection::onExportFailed(const QString& message) {
    export_->setEnabled(true);
    exportStatus_->setText(message);
}

// --- Previewing -----------------------------------------------------------------------------

void TemplateSection::fillPreview() {
    filling_ = true;
    clearLayout(channelRows_);
    clearLayout(roleRows_);
    itemRows_.clear();

    const auto& theme = synapsys::theme::ThemeColors::instance();
    const QColor glyphColour = theme.color("text-muted");
    const qreal ratio = devicePixelRatioF();

    for (int i = 0; i < draft_.items.size(); ++i) {
        const templates::DraftItem& item = draft_.items[i];

        ItemRow row;
        row.index = i;
        row.row = new QWidget;
        row.row->setObjectName("templateRow");
        auto* h = new QHBoxLayout(row.row);
        h->setContentsMargins(item.isCategory() ? 2 : 24, 2, 2, 2);
        h->setSpacing(8);

        row.box = new QCheckBox(row.row);
        row.box->setChecked(item.include);
        h->addWidget(row.box);

        QLabel* glyph = nullptr;
        if (!item.isCategory()) {
            glyph = new QLabel(row.row);
            glyph->setPixmap(ChannelItemDelegate::typeGlyph(item.type, 15, glyphColour, ratio));
            h->addWidget(glyph);
        }

        auto* name = synapsys::ui::plainLabel(new QLabel(item.isCategory() ? item.name.toUpper() : item.name, row.row));
        name->setObjectName(item.isCategory() ? "templateCategoryName" : "templateChannelName");
        shrinkable(name, item.name);
        h->addWidget(name);

        row.info = chip(QString(), "muted", row.row);
        row.warn = chip(QString(), "warn", row.row);
        h->addWidget(row.info);
        h->addWidget(row.warn);
        h->addStretch(1);

        if (!item.isCategory()) {
            row.kind = new QComboBox(row.row);
            row.kind->setObjectName("templateKind");
            row.kind->setFixedWidth(kKindWidth);
            for (ChannelType t : offeredKinds())
                row.kind->addItem(QIcon(ChannelItemDelegate::typeGlyph(t, 15, glyphColour, ratio)), kindName(t), static_cast<int>(t));
            row.kind->setCurrentIndex(row.kind->findData(static_cast<int>(item.type)));
            h->addWidget(row.kind);

            connect(row.kind, &QComboBox::currentIndexChanged, this, [this, i, glyph, kind = row.kind, glyphColour, ratio] {
                const auto t = static_cast<ChannelType>(kind->currentData().toInt());
                draft_.items[i].type = t;
                glyph->setPixmap(ChannelItemDelegate::typeGlyph(t, 15, glyphColour, ratio));
                refresh();
            });
        }

        connect(row.box, &QCheckBox::toggled, this, [this, i](bool on) {
            draft_.items[i].include = on;
            refresh();
        });

        channelRows_->addWidget(row.row);
        itemRows_.append(row);
    }

    // Roles, highest first as the role list shows them.
    for (int i = draft_.roles.size() - 1; i >= 0; --i) {
        const templates::DraftRole& role = draft_.roles[i];

        auto* row = new QWidget;
        row->setObjectName("templateRow");
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(2, 2, 2, 2);
        h->setSpacing(8);

        auto* box = new QCheckBox(row);
        box->setChecked(role.include);
        h->addWidget(box);

        auto* dot = new QLabel(row);
        dot->setObjectName("templateRoleDot");
        dot->setFixedSize(10, 10);
        const QColor colour = role.color ? QColor::fromRgb(role.color) : theme.color("text-muted");
        dot->setStyleSheet(QStringLiteral("background-color: %1; border-radius: 5px;").arg(colour.name()));
        h->addWidget(dot);

        auto* name = synapsys::ui::plainLabel(new QLabel(role.name, row));
        name->setObjectName("templateChannelName");
        shrinkable(name, role.name);
        h->addWidget(name);

        if (templates::rolePermissions(draft_, role) & Administrator) h->addWidget(chip(tr("label.templateChipAdministrator"), "danger", row));
        if (role.renamed) h->addWidget(chip(tr("label.templateChipRenamed").arg(role.sourceName), "warn", row));
        if (role.divider) h->addWidget(chip(tr("label.templateChipDivider"), "muted", row));
        if (role.dividerLike) h->addWidget(chip(tr("label.templateChipDividerLike").arg(role.dividerName), "muted", row));
        if (role.hoist) h->addWidget(chip(tr("label.templateChipHoist"), "muted", row));
        h->addStretch(1);

        connect(box, &QCheckBox::toggled, this, [this, i](bool on) {
            draft_.roles[i].include = on;
            refresh();
        });

        roleRows_->addWidget(row);
    }

    // Replacing gives @everyone the template's permissions; adding asks.
    const bool replacing = replace_->isChecked();
    everyone_->setChecked(replacing);
    everyone_->setEnabled(!replacing);

    // Offered only when the template draws dividers with roles.
    const int dividerLike = draft_.dividerLikeRoles();
    dividers_->setText(tr("button.templateDividers").arg(dividerLike));
    dividers_->setChecked(true);
    dividers_->setVisible(dividerLike > 0);

    filling_ = false;
    refresh();
}

QLabel* TemplateSection::chip(const QString& text, const char* tone, QWidget* parent) const {
    auto* label = synapsys::ui::plainLabel(new QLabel(text, parent));
    label->setObjectName("templateChip");
    label->setProperty("tone", QString::fromLatin1(tone));
    label->setVisible(!text.isEmpty());
    return label;
}

templates::Options TemplateSection::options() const {
    templates::Options o;
    o.mode = replace_->isChecked() ? tmpl::Mode::Replace : tmpl::Mode::Add;
    o.useEveryone = everyone_->isChecked();
    o.dividers = dividers_->isChecked();
    const auto current = session_->role(kEveryoneRoleId);
    o.currentEveryone = current ? current->permissions : kEveryoneDefault;
    return o;
}

void TemplateSection::refresh() {
    if (filling_) return;
    if (draft_.items.isEmpty() && draft_.roles.isEmpty()) {
        import_->setEnabled(false);
        return;
    }

    const templates::Options opts = options();
    const tmpl::Plan plan = templates::plan(draft_, opts);
    const bool replacing = opts.mode == tmpl::Mode::Replace;

    previewTitle_->setText(draft_.name.isEmpty() ? tr("label.templateUntitled") : draft_.name);
    const QString source = fileName_.isEmpty() ? tr("label.templatePasted") : fileName_;
    previewSummary_->setText((replacing ? tr("label.templateSummaryReplace") : tr("label.templateSummaryAdd"))
                                 .arg(source, QString::number(draft_.includedRoles()), QString::number(draft_.includedCategories()),
                                      QString::number(draft_.includedChannels())));

    // Each row: whether it can be ticked, and its chips.
    int rulesChannels = 0;
    for (const ItemRow& row : std::as_const(itemRows_)) {
        const templates::DraftItem& item = draft_.items[row.index];
        const bool categoryOn = item.isCategory() || item.category < 0 || draft_.items[item.category].include;
        row.box->setEnabled(categoryOn);
        if (row.kind) row.kind->setEnabled(categoryOn && item.include);

        QStringList info;
        if (item.isCategory() && item.renamed) info << tr("label.templateChipRenamed").arg(item.sourceName);
        if (!item.isCategory()) {
            if (item.kind == templates::SourceKind::Stage && item.type == ChannelType::Voice) info << tr("label.templateChipWasStage");
            else if (item.type == ChannelType::Voice) info << tr("label.templateChipPlaceholder");
            if (item.type != item.firstType) info << tr("label.templateChipWas").arg(kindName(item.firstType).toLower());
            if (item.type == ChannelType::Forum && !item.tags.isEmpty()) info << tr("label.templateChipTags").arg(item.tags.size());
            if (categoryOn && item.include && item.type == ChannelType::Rules) ++rulesChannels;
        }
        row.info->setText(info.join(QStringLiteral(" · ")));
        row.info->setVisible(!info.isEmpty());

        const bool posts = !item.isCategory() && categoryOn && item.include
                        && templates::everyoneCreates(plan, templates::itemRef(draft_, row.index), opts.currentEveryone);
        row.warn->setText(tr("label.templateChipEveryonePosts"));
        row.warn->setVisible(posts);
    }

    // @everyone, as it is and as the template has it.
    const quint64 now = opts.currentEveryone;
    const quint64 theirs = templates::plan(draft_, { opts.mode, true, now }).everyone.value_or(0);
    const auto list = [this](quint64 bits) {
        const QString names = synapsys::ui::permissionList(bits);
        return names.isEmpty() ? tr("label.templateNoPermissions") : names;
    };
    everyoneHint_->setText(tr("label.templateEveryoneHint").arg(list(now), list(theirs)));

    // What is worth knowing, most serious first.
    clearLayout(notes_);
    bool blocked = false;
    int noted = 0;
    const auto note = [this, &noted](const QString& text, const char* tone) {
        ++noted;
        auto* dot = new QLabel;
        dot->setObjectName("templateDot");
        dot->setProperty("tone", QString::fromLatin1(tone));
        dot->setFixedSize(6, 6);

        // The dot level with the first line.
        auto* dotColumn = new QVBoxLayout;
        dotColumn->setContentsMargins(0, 6, 0, 0);
        dotColumn->addWidget(dot);
        dotColumn->addStretch(1);

        auto* label = synapsys::ui::plainLabel(new QLabel(text));
        label->setObjectName("templateNoteText");
        label->setWordWrap(true);

        auto* row = new QHBoxLayout;
        row->setSpacing(8);
        row->addLayout(dotColumn);
        row->addWidget(label, 1);
        notes_->addLayout(row);
    };

    const int roleTotal = session_->roles().size() + draft_.includedRoles();
    if (roleTotal > kMaxRoles) {
        note(tr("label.templateNoteTooManyRoles").arg(roleTotal).arg(kMaxRoles), "danger");
        blocked = true;
    }
    if (rulesChannels > 1) {
        note(tr("label.templateNoteRulesTwice"), "danger");
        blocked = true;
    } else if (rulesChannels == 1 && !replacing && session_->rules().channel != 0) {
        note(tr("label.templateNoteRulesExists"), "danger");
        blocked = true;
    }
    if (draft_.includedRoles() == 0 && draft_.includedChannels() == 0 && draft_.includedCategories() == 0) {
        note(tr("label.templateNoteNothing"), "danger");
        blocked = true;
    }

    const templates::Facts facts = templates::facts(draft_);
    if (!facts.administrators.isEmpty()) note(tr("label.templateNoteAdmin").arg(someNames(facts.administrators)), "danger");
    if (facts.everyoneInvites) note(tr("label.templateNoteInvites"), "warn");
    if (opts.useEveryone && facts.everyoneWithheld)
        note(tr("label.templateNoteWithheld").arg(synapsys::ui::permissionList(facts.everyoneWithheld)), "warn");
    if (!facts.hiddenHistory.isEmpty()) note(tr("label.templateNoteHistory").arg(someNames(facts.hiddenHistory)), "warn");

    QStringList missing;
    for (const QString& key : facts.noCounterpart) {
        if (key == QLatin1String("manageServer")) missing << tr("label.templatePermManageServer");
        else if (key == QLatin1String("nicknames")) missing << tr("label.templatePermNicknames");
        else if (key == QLatin1String("webhooks")) missing << tr("label.templatePermWebhooks");
        else if (key == QLatin1String("voice")) missing << tr("label.templatePermVoice");
    }
    if (!missing.isEmpty()) note(tr("label.templateNoteNoCounterpart").arg(missing.join(QStringLiteral(", "))), "muted");
    if (draft_.skippedChannels) note(tr("label.templateNoteSkipped").arg(draft_.skippedChannels), "muted");
    if (draft_.memberOverwrites) note(tr("label.templateNoteMembers").arg(draft_.memberOverwrites), "muted");
    if (draft_.shortenedNames) note(tr("label.templateNoteShortened").arg(draft_.shortenedNames), "muted");
    if (noted == 0) note(tr("label.templateNothingToNote"), "muted");

    footer_->setText((replacing ? tr("label.templateFooterReplace") : tr("label.templateFooter"))
                         .arg(draft_.includedRoles()).arg(draft_.includedCategories()).arg(draft_.includedChannels()));
    import_->setText(importing_ ? tr("button.templateImporting") : tr("button.templateImport"));
    import_->setEnabled(!blocked && !importing_);
}

void TemplateSection::startImport() {
    const auto go = [this] {
        importing_ = true;
        importError_->hide();
        refresh();
        emit requestImport(draft_, templates::plan(draft_, options()));
    };

    if (!replace_->isChecked()) {
        go();
        return;
    }
    synapsys::ui::askToConfirm(this, tr("messageBox.templateReplace.title"), tr("messageBox.templateReplace.body"), go);
}

void TemplateSection::onImportFailed(const QString& message) {
    importing_ = false;
    importError_->setText(message);
    importError_->show();
    refresh();
}

// --- Done -----------------------------------------------------------------------------

void TemplateSection::onImported(int roles, int categories, int channels) {
    importing_ = false;
    doneRoles_ = roles;
    doneCategories_ = categories;
    doneChannels_ = channels;
    forumsPending_ = std::any_of(draft_.items.cbegin(), draft_.items.cend(), [](const templates::DraftItem& item) {
        return item.include && item.type == ChannelType::Forum && (!item.guidelines.isEmpty() || !item.tags.isEmpty());
    });
    forumsSaved_.clear();
    forumsFailed_.clear();
    reflexesSaved_ = reflexesFailed_ = 0;

    // Nothing in the server has a name it had a moment ago: the next read starts over.
    retranslate();
    steps_->setCurrentIndex(Done);
}

void TemplateSection::onReflexesImported(int saved, int failed) {
    reflexesSaved_ = saved;
    reflexesFailed_ = failed;
    retranslate();
}

void TemplateSection::onForumsSettled(const QStringList& saved, const QStringList& failed) {
    forumsPending_ = false;
    forumsSaved_ = saved;
    forumsFailed_ = failed;
    retranslate();
}

void TemplateSection::reset() {
    fetcher_->cancel();
    lookupOver();

    filling_ = true;
    paste_->clear();
    filling_ = false;

    fileName_.clear();
    draft_ = templates::Draft();
    itemRows_.clear();
    clearLayout(channelRows_);
    clearLayout(roleRows_);
    clearLayout(notes_);
    importError_->hide();
    readError_->hide();
    read_->setEnabled(false);
    steps_->setCurrentIndex(Source);
    emit requestState();
}

void TemplateSection::onState(bool replaceAllowed) {
    replaceAllowed_ = replaceAllowed;
    replace_->setEnabled(replaceAllowed);
    if (!replaceAllowed && replace_->isChecked()) add_->setChecked(true);
    retranslate();
}

// --- Words ------------------------------------------------------------------------------

void TemplateSection::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (steps_->currentIndex() == Source) emit requestState();
}

void TemplateSection::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(event);
}

void TemplateSection::retranslate() {
    sourceIntro_->setText(tr("label.templateIntro"));
    jsonHeading_->setText(tr("label.templateJson"));
    jsonHint_->setText(tr("label.templateJsonHint"));
    open_->setText(tr("button.templateOpenFile"));
    orPaste_->setText(tr("label.templateOrPaste"));
    paste_->setPlaceholderText(tr("label.templatePastePlaceholder"));
    howHeading_->setText(tr("label.templateHow"));
    add_->setText(tr("button.templateAdd"));
    addHint_->setText(tr("label.templateAddHint"));
    replace_->setText(tr("button.templateReplace"));
    replaceHint_->setText(replaceAllowed_ ? tr("label.templateReplaceHint") : tr("label.templateReplaceUnavailable"));
    read_->setText(fetcher_->busy() ? tr("button.templateFetching") : tr("button.templateRead"));
    exportHeading_->setText(tr("label.templateExport"));
    exportHint_->setText(tr("label.templateExportHint"));
    export_->setText(tr("button.templateExport"));

    another_->setText(tr("button.templateChooseAnother"));
    channelsHeading_->setText(tr("label.templateChannels"));
    channelsHint_->setText(tr("label.templateChannelsHint"));
    rolesHeading_->setText(tr("label.templateRoles"));
    rolesHint_->setText(tr("label.templateRolesHint"));
    everyone_->setText(tr("button.templateEveryone"));
    notesHeading_->setText(tr("label.templateWorthKnowing"));
    cancel_->setText(tr("button.templateCancel"));
    for (const ItemRow& row : std::as_const(itemRows_))
        if (row.kind)
            for (int k = 0; k < row.kind->count(); ++k) row.kind->setItemText(k, kindName(static_cast<ChannelType>(row.kind->itemData(k).toInt())));
    refresh();

    doneTitle_->setText(tr("label.templateDoneTitle").arg(draft_.name.isEmpty() ? tr("label.templateUntitled") : draft_.name));
    doneText_->setText(tr("label.templateDoneText").arg(doneRoles_).arg(doneCategories_).arg(doneChannels_));
    forumsHeading_->setText(reflexesSaved_ + reflexesFailed_ > 0 ? tr("label.templateForumsReflexes") : tr("label.templateForums"));

    QStringList forumLines;
    if (forumsPending_) forumLines << tr("label.templateForumsWorking");
    if (!forumsSaved_.isEmpty()) forumLines << tr("label.templateForumsSaved").arg(someNames(forumsSaved_));
    if (!forumsFailed_.isEmpty()) forumLines << tr("label.templateForumsFailed").arg(someNames(forumsFailed_));
    // The template's reflexes, saved switched off for the importer to look over.
    if (reflexesSaved_ > 0) forumLines << tr("label.templateReflexesSaved").arg(reflexesSaved_);
    if (reflexesFailed_ > 0) forumLines << tr("label.templateReflexesFailed").arg(reflexesFailed_);
    forumsText_->setText(forumLines.join(QLatin1Char('\n')));
    forumsCard_->setVisible(!forumLines.isEmpty());

    nextHeading_->setText(tr("label.templateNext"));
    nextTitles_[0]->setText(tr("label.templateNextRoles"));
    nextInfos_[0]->setText(tr("label.templateNextRolesInfo"));
    nextButtons_[0]->setText(tr("button.templateNextRoles"));
    nextTitles_[1]->setText(tr("label.templateNextChannels"));
    nextInfos_[1]->setText(tr("label.templateNextChannelsInfo"));
    nextButtons_[1]->setText(tr("button.templateNextChannels"));
    nextTitles_[2]->setText(tr("label.templateNextInvites"));
    nextInfos_[2]->setText(tr("label.templateNextInvitesInfo"));
    nextButtons_[2]->setText(tr("button.templateNextInvites"));
    importAnother_->setText(tr("button.templateAnother"));
}
