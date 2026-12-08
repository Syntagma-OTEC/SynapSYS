#include "DocsController.h"
#include "DocsCommentsController.h"
#include "DocsParts.h"
#include "src/ui/base/Menu.h"

#include "src/network/ComposerAttachments.h"
#include "src/controllers/chat/MessageController.h"
#include "src/controllers/core/UiController.h"
#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/network/AttachmentTransfer.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/base/TimeText.h"
#include "src/ui/media/ImageViewerDialog.h"
#include "src/ui/media/VideoPlayerDialog.h"
#include "src/ui/chat/attachments/SaveAttachment.h"
#include "src/ui/chat/ChannelBar.h"
#include "src/ui/base/panels/SidePanel.h"
#include "src/ui/channels/docs/DocsDialogs.h"
#include "src/ui/channels/docs/DocsEditor.h"
#include "src/content/DocsExport.h"
#include "src/ui/channels/docs/DocsHistoryDialog.h"
#include "src/ui/channels/docs/DocsPageView.h"
#include "src/ui/channels/docs/DocsView.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/ui/pages/chat/ChatPage.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/shell/OverlayMessages.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/content/DocsText.h"
#include "src/content/TextSanitize.h"

#include <QCoreApplication>
#include <QFileDialog>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenu>
#include <QPushButton>
#include <QMultiHash>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace synapsys::controller {

namespace docs = synapsys::model::docs;
namespace text_ = synapsys::utils::docs;

namespace {
    /** @brief How many times an export asks again for a page the server refused as too often, before it is left out. */
    constexpr int kMostExportRetries = 5;

    /** @brief How many versions the panel names. */
    constexpr int kPanelVersions = 3;
}

DocsController::DocsController(const ControllerContext& context, network::AttachmentTransfer* transfer, QObject* parent)
    : ChannelTypeController(context, model::ChannelType::Docs, "docs", parent), transfer_(transfer) {
    Q_ASSERT(context_.page && context_.ui && context_.messages && context_.socket && context_.session && transfer && context_.prompts);

    panel_ = new SidePanel(context_.page);
    context_.page->addSidePanel(panel_);

    // No tray: what is uploaded goes into the draft, where the cursor is.
    files_ = new ComposerAttachments(nullptr, transfer, context_.prompts, this);

    comments_ = new DocsCommentsController(context_, *this, panel_, this);
    connect(comments_, &DocsCommentsController::changed, this, &DocsController::fillPanel);
    connect(comments_, &DocsCommentsController::acceptRequested, this, &DocsController::acceptSuggestion);

    // The hold on a context_.page being edited, renewed well before it runs out.
    renew_ = new QTimer(this);
    renew_->setInterval(docs::kLockRenewSeconds * 1000);
    connect(renew_, &QTimer::timeout, this, [this] {
        if (editing_ && !draft_.pageId.isEmpty())
            context_.send(MAGIC_DOCS_LOCK, QJsonObject{ {"pageId", draft_.pageId}, {"on", true} });
    });
}

void DocsController::setMaxFileBytes(qint64 bytes) {
    files_->setMaxFileBytes(bytes);
}

void DocsController::connectSignals() {
    DocsView* view = context_.page->docsView();
    ChannelBar* bar = context_.page->channelBar();

    // After the channel is open and its bar says so.
    watchPlace();
    connect(context_.session, &session::ClientSession::cleared, this, [this] {
        renew_->stop();
        dropGatheringExport();
        files_->clear();
        editing_ = false;
        uploading_ = false;
        draft_ = Draft{};
        state_.channel.clear();
        state_.pages.clear();
        state_.open.clear();
        listKnown_ = false;
        if (history_) history_->close();
        if (context_.page && context_.page->sidePanel() == panel_) context_.page->setSidePanel(nullptr);
    });

    // The bar: Export and Edit, or Cancel and Save while writing.
    connect(bar->secondaryButton(), &QPushButton::clicked, this, [this, bar] {
        if (!ChannelBar::owns(bar->secondaryButton(), owner())) return;
        if (editing_ && draft_.channelId == state_.channel) leaveEditThen([] {});
        else exportPage();
    });
    connect(bar->actionButton(), &QPushButton::clicked, this, [this, bar] {
        if (!ChannelBar::owns(bar->actionButton(), owner())) return;
        if (editing_ && draft_.channelId == state_.channel) save();
        else startEdit();
    });
    connect(bar, &ChannelBar::tabClicked, this, [this](int index) {
        if (!isOpen() || index < 0 || index >= barModes_.size()) return;
        setMode(barModes_[index]);
    });
    connect(bar, &ChannelBar::pathClicked, this, [this](int index) {
        if (!isOpen() || state_.open.isEmpty()) return;

        // The path is the open page's ancestors, then the page.
        QStringList ids;
        for (QString at = state_.open; !at.isEmpty() && state_.pages.contains(at) && ids.size() <= docs::kMaxDepth;) {
            ids.prepend(at);
            const quint64 parent = state_.pages.value(at).info.parentId;
            at = parent != 0 ? QString::number(parent) : QString();
        }
        if (index >= 0 && index < ids.size()) openPage(ids[index]);
    });

    // The tree.
    connect(view, &DocsView::pageActivated, this, &DocsController::openPage);
    connect(view, &DocsView::newPageRequested, this, &DocsController::newPage);
    connect(view, &DocsView::pageMenuRequested, this, &DocsController::showPageMenu);
    connect(view, &DocsView::pageMoved, this, [this](const QString& id, const QString& parentId, int index) {
        if (!may(ChannelAction::CreateItems)) return;
        if (parentId != QLatin1String("0") && depthOf(parentId) + 1 > docs::kMaxDepth) {
            context_.prompts->warn(text("messageBox.docsFailed.title"), context_.messages->getErrorMessage(QStringLiteral("TOO_DEEP")));
            return;
        }
        context_.send(MAGIC_DOCS_MOVE, QJsonObject{ {"pageId", id}, {"parentId", parentId}, {"index", index} });
    });

    // The page, and what is clicked on it, in the page, the preview and the history alike.
    auto wirePage = [this](DocsPageView* pageView) {
        connect(pageView, &DocsPageView::linkActivated, this, &DocsController::followLink);
        connect(pageView, &DocsPageView::pictureActivated, this,
                [this](const QVector<utils::MessageMarkup::Attachment>& pictures, int index) {
            synapsys::ui::OverlayOptions options;
            options.fill = true;
            options.heading = false;
            synapsys::ui::Overlay::open(new ImageViewerDialog(pictures, index), context_.page->window(), options);
        });
        connect(pageView, &DocsPageView::videoActivated, this,
                [this](const utils::MessageMarkup::FileAttachment& video, const utils::MessageMarkup::Attachment& poster) {
            (new VideoPlayerDialog(video, poster, false, context_.page->window()))->show();
        });
        connect(pageView, &DocsPageView::fileActivated, this, [this](const utils::MessageMarkup::FileAttachment& file) {
            SaveAttachment::ask(context_.page->window(), file, false);
        });

        UiMessageModel* names = context_.ui->getMessageModel();
        pageView->setNames([names](quint64 id) { return names->context()->nameForUserId(id); },
                           [names](quint64 id) { return names->context()->nameForChannelId(id); });
    };

    wirePage(view->page());
    wirePage(view->editor()->preview());
    connect(view->page(), &DocsPageView::headingsChanged, this, [this] { if (isOpen()) fillPanel(); });

    // The editor.
    DocsEditor* editor = view->editor();
    connect(editor, &DocsEditor::attachRequested, this, &DocsController::attachFiles);
    connect(editor, &DocsEditor::pageLinkRequested, this, &DocsController::offerPageLinks);
    connect(files_, &ComposerAttachments::allUploaded, this, [this, editor] {
        if (!uploading_) return;
        uploading_ = false;

        const QStringList tokens = text_::tokensOf(files_->attachments(), files_->files());
        const QStringList ids = files_->attachmentIds();
        files_->commitSent(false, true);
        editor->addMedia(tokens, ids);
        editor->setStatus(QString());
    });
    connect(files_, &ComposerAttachments::uploadFailed, this, [this, editor](const QString& error) {
        uploading_ = false;
        files_->clear();
        editor->setStatus(QString());
        context_.prompts->warn(text("messageBox.docsFailed.title"), error);
    });

    // What the server says.
    connect(context_.messages, &MessageController::docsFrame, this, &DocsController::handleFrame);
    connect(context_.socket, &network::SocketManager::reconnected, this, [this] {
        // The hold went with the old connection: take it again, and see the tree as it is now.
        if (editing_ && !draft_.pageId.isEmpty()) context_.send(MAGIC_DOCS_LOCK, QJsonObject{ {"pageId", draft_.pageId}, {"on", true} });
        if (isOpen()) context_.send(MAGIC_DOCS_LIST, QJsonObject{ {"channelId", state_.channel} });
    });
}

// --- Where the reader is ---------------------------------------------------------

void DocsController::placeLeft() {
    if (context_.page->sidePanel() == panel_) context_.page->setSidePanel(nullptr);
    state_.channel.clear();
}

void DocsController::placeChanged() {
    context_.page->setSidePanel(panel_);
    context_.page->docsView()->setCanWrite(may(ChannelAction::CreateItems));

    const QString channel = QString::number(context_.session->currentChannelId());
    if (channel == state_.channel) {
        // Only what may be done here changed.
        refreshBar();
        fillPanel();
        return;
    }

    // Another docs channel: its tree from the start.
    state_.channel = channel;
    state_.pages.clear();
    editors_.clear();
    listKnown_ = false;
    state_.open.clear();
    shown_.clear();
    openBody_.clear();
    openMedia_.clear();
    versions_.clear();
    versionCount_ = 0;
    comments_->reset();
    dropGatheringExport();
    mode_ = Mode::Viewing;

    DocsView* view = context_.page->docsView();
    view->setRows({});
    view->page()->setHighlights({});
    view->setCurrent(QString());

    // A page this account was writing here is where it was left.
    if (editing_ && draft_.channelId == state_.channel) {
        state_.open = draft_.pageId;
        view->showEditor();
    } else {
        view->showLoading();
    }
    refreshBar();
    fillPanel();
    context_.send(MAGIC_DOCS_LIST, QJsonObject{ {"channelId", state_.channel} });
}

void DocsController::handleFrame(quint32 magic, const QJsonObject& obj) {
    if (!context_.page) return;

    const bool ok = obj["status"].toString() == QLatin1String("success");
    const QString error = ok ? QString() : context_.messages->getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED")));

    switch (magic) {
        case MAGIC_DOCS_LIST_RESPONSE:
            if (obj["channelId"].toString() != state_.channel) break;
            if (ok) showList(obj);
            else context_.page->docsView()->showProblem(error);
            break;

        case MAGIC_DOCS_PAGE_RESPONSE:
            if (takeExportPage(obj, ok)) break;
            if (ok) showPage(obj);
            else if (obj["pageId"].toString() == state_.open && !editing_) context_.page->docsView()->showProblem(error);
            break;

        case MAGIC_DOCS_TEMPLATES_RESPONSE:
            if (!templatesAsked_ || obj["channelId"].toString() != state_.channel) break;
            templatesAsked_ = false;
            if (ok) showNewPageDialog(obj);
            else context_.prompts->warn(text("messageBox.docsFailed.title"), error);
            break;

        case MAGIC_DOCS_TEMPLATE_SAVE_RESPONSE:
            if (ok) context_.prompts->info(text("messageBox.docsTemplateSaved.title"), text("messageBox.docsTemplateSaved.body"));
            else context_.prompts->warn(text("messageBox.docsFailed.title"), error);
            break;

        case MAGIC_DOCS_ACCESS_RESPONSE:
        case MAGIC_DOCS_TEMPLATE_DELETE_RESPONSE:
            // What changed reaches everyone as MAGIC_DOCS_UPDATE; only a refusal is said here.
            if (!ok) context_.prompts->warn(text("messageBox.docsFailed.title"), error);
            break;

        case MAGIC_DOCS_UPDATE:
            applyUpdate(obj);
            break;

        case MAGIC_DOCS_COMMENTS_RESPONSE:
            comments_->showComments(obj, ok);
            break;

        case MAGIC_DOCS_COMMENT_ADD_RESPONSE:
        case MAGIC_DOCS_COMMENT_RESOLVE_RESPONSE:
        case MAGIC_DOCS_COMMENT_DELETE_RESPONSE:
        case MAGIC_DOCS_SUGGESTION_SETTLE_RESPONSE:
            // What changed reaches every reader as MAGIC_DOCS_UPDATE; only a refusal is said here.
            if (!ok) context_.prompts->warn(text("messageBox.docsCommentFailed.title"), error);
            break;

        case MAGIC_DOCS_LOCK_RESPONSE:
            onHoldAnswer(obj, ok, error);
            break;

        case MAGIC_DOCS_CREATE_RESPONSE:
        case MAGIC_DOCS_SAVE_RESPONSE:
            onSaveAnswer(magic, obj, ok, error);
            break;

        case MAGIC_DOCS_HISTORY_RESPONSE:
            onHistoryAnswer(obj, ok);
            break;

        case MAGIC_DOCS_VERSION_RESPONSE:
            onVersionAnswer(obj, ok, error);
            break;

        case MAGIC_DOCS_RESTORE_RESPONSE:
            if (!ok) context_.prompts->warn(text("messageBox.docsFailed.title"), error);
            else if (history_) history_->close();
            break;

        case MAGIC_DOCS_MOVE_RESPONSE:
        case MAGIC_DOCS_DELETE_RESPONSE:
            // What changed reaches everyone, this account too, as MAGIC_DOCS_UPDATE.
            if (!ok) {
                context_.prompts->warn(text("messageBox.docsFailed.title"), error);
                refreshTree();
            }
            break;

        default:
            break;
    }
}

bool DocsController::takeExportPage(const QJsonObject& obj, bool ok) {
    const QString id = ok ? QString::number(docs::PageInfo::fromJson(obj["page"].toObject()).id) : obj["pageId"].toString();
    if (!export_ || export_->waiting.isEmpty() || export_->waiting.first() != id) return false;

    // Asked too often: the same page again once the server says it may be, not left out.
    if (!ok && obj["error"].toString() == QLatin1String("RATE_LIMITED") && ++export_->retries <= kMostExportRetries) {
        const int wait = std::clamp(obj["retryAfterSeconds"].toInt(), 1, 60);
        QTimer::singleShot(wait * 1000, this, [this, serial = export_->serial, id] {
            if (export_ && export_->serial == serial && !export_->waiting.isEmpty() && export_->waiting.first() == id)
                context_.send(MAGIC_DOCS_PAGE, QJsonObject{ {"pageId", id} });
        });
        return true;
    }

    export_->retries = 0;
    export_->waiting.removeFirst();
    if (ok && obj["channelId"].toString() == export_->channel) {
        const docs::PageText words = docs::PageText::fromJson(
            QJsonDocument::fromJson(unwrap(obj["content"].toString(), export_->channel).toUtf8()).object());
        export_->bodies.insert(id, words.body);
        export_->media.insert(id, words.media);
    } else {
        // Gone, refused, or another channel's: named at the end, not passed over.
        ++export_->missing;
    }
    if (!export_->waiting.isEmpty()) context_.send(MAGIC_DOCS_PAGE, QJsonObject{ {"pageId", export_->waiting.first()} });
    else exportIfGathered();
    return id != state_.open;
}

void DocsController::onHoldAnswer(const QJsonObject& obj, bool ok, const QString& error) {
    if (!editing_ || obj["pageId"].toString() != draft_.pageId) return;
    DocsEditor* editor = context_.page->docsView()->editor();

    if (ok) {
        // Held: the editor opens the first time, and stays open after.
        if (!draft_.held && obj["on"].toBool()) {
            draft_.held = true;
            editor->setStatus(QString());
            renew_->start();

            // A suggestion being accepted: saved with it at once.
            if (autoSave_) {
                autoSave_ = false;
                save();
            }
        }
        return;
    }

    // Not ours: before the editor opened, it does not; after, the draft can no longer be saved.
    const QString holder = nameOf(obj["lockedBy"].toString().toULongLong());
    const QString why = obj["error"].toString() == QLatin1String("LOCKED") && !holder.isEmpty()
        ? text("label.docsLockedBy").arg(holder) : error;
    if (!draft_.held) {
        editing_ = false;
        draft_ = Draft{};
        autoSave_ = false;
        pendingSettle_.clear();
        refreshBar();
        context_.prompts->warn(text("messageBox.docsEditRefused.title"), why);
    } else {
        draft_.held = false;
        renew_->stop();
        editor->setStatus(text("label.docsHoldLost").arg(why));
    }
}

void DocsController::onSaveAnswer(quint32 magic, const QJsonObject& obj, bool ok, const QString& error) {
    // Only the answer to this draft's save: a late one for another
    // page would end this draft, its text and its hold with it.
    if (!editing_ || !draft_.saving) return;
    const bool create = magic == MAGIC_DOCS_CREATE_RESPONSE;
    if (create != draft_.pageId.isEmpty()) return;
    if (!create && obj.contains("pageId") && obj["pageId"].toString() != draft_.pageId) return;
    if (create && obj.contains("channelId") && obj["channelId"].toString() != draft_.channelId) return;

    draft_.saving = false;
    autoSave_ = false;
    if (ok) {
        // A suggestion saved into the page: settled now that it is in.
        if (!create && !pendingSettle_.isEmpty())
            context_.send(MAGIC_DOCS_SUGGESTION_SETTLE, QJsonObject{ {"commentId", pendingSettle_}, {"accepted", true} });
        pendingSettle_.clear();

        // Read back as saved: a new page once the tree has it, a saved one when its new version comes.
        if (create) wanted_ = obj["pageId"].toString();
        const QString shown = create ? wanted_ : draft_.pageId;
        endEdit();
        if (state_.pages.contains(shown)) openPage(shown);
    } else {
        refreshBar();
        context_.prompts->warn(text("messageBox.docsSaveFailed.title"), error);
    }
}

void DocsController::onHistoryAnswer(const QJsonObject& obj, bool ok) {
    if (!history_ || obj["pageId"].toString() != historyPage_) return;
    if (!ok) {
        history_->addEntries({}, false);
        return;
    }

    QVector<DocsHistoryDialog::Entry> entries;
    for (const QJsonValue& v : obj["versions"].toArray()) {
        const docs::VersionInfo info = docs::VersionInfo::fromJson(v.toObject());
        QString label = QStringLiteral("%1 · %2 · %3").arg(QString::number(info.version), nameOf(info.editedBy), synapsys::ui::TimeText::ago(info.editedAtMs));
        if (info.restoredFrom > 0) label += QStringLiteral(" · ") + text("label.docsRestoredFrom").arg(info.restoredFrom);
        entries.append({ info.version, label });
    }
    historyOffset_ += int(entries.size());
    const bool first = obj["offset"].toInt() == 0;
    history_->addEntries(entries, obj["more"].toBool());
    if (first) history_->pick(history_->property("startAt").toInt());
}

void DocsController::onVersionAnswer(const QJsonObject& obj, bool ok, const QString& error) {
    if (!history_ || obj["pageId"].toString() != historyPage_) return;
    if (!ok) {
        history_->setVersionMissing(obj["version"].toInt(), error);
        return;
    }

    const docs::VersionInfo info = docs::VersionInfo::fromJson(obj["version"].toObject());
    const docs::PageText words = docs::PageText::fromJson(
        QJsonDocument::fromJson(unwrap(obj["content"].toString(), state_.channel).toUtf8()).object());
    DocsPageView::Content content;
    content.title = synapsys::text::displayName(unwrap(obj["title"].toString(), state_.channel), docs::kMaxTitleChars);
    content.meta = text("label.docsVersionMeta").arg(nameOf(info.editedBy), synapsys::ui::TimeText::ago(info.editedAtMs), QString::number(info.version));
    content.body = words.body;
    content.media = words.media;
    history_->setVersion(info.version, content);
}

void DocsController::showList(const QJsonObject& answer) {
    state_.pages.clear();
    for (const QJsonValue& v : answer["pages"].toArray()) {
        // No more than a channel holds: the tree is walked per change.
        if (state_.pages.size() >= docs::kMaxPages) break;
        Page p;
        p.info = docs::PageInfo::fromJson(v.toObject());
        if (p.info.id == 0) continue;
        p.title = synapsys::text::displayName(unwrap(p.info.title, state_.channel), docs::kMaxTitleChars);
        state_.pages.insert(QString::number(p.info.id), p);
    }

    editors_.clear();
    for (const QJsonValue& v : answer["editors"].toArray()) editors_ << v.toString();
    listKnown_ = true;
    refreshTree();

    // Where to be: what was asked for, what was open, or the first page at the top.
    DocsView* view = context_.page->docsView();
    if (editing_ && draft_.channelId == state_.channel) {
        fillPanel();
        refreshBar();
        return;
    }

    QString target = !wanted_.isEmpty() && state_.pages.contains(wanted_) ? wanted_ : state_.open;
    wanted_.clear();
    if (target.isEmpty() || !state_.pages.contains(target)) {
        target.clear();
        int best = INT_MAX;
        for (const Page& p : std::as_const(state_.pages))
            if (p.info.parentId == 0 && p.info.position < best) {
                best = p.info.position;
                target = QString::number(p.info.id);
            }
    }

    if (target.isEmpty()) {
        state_.open.clear();
        view->showEmpty(true);
        refreshBar();
        fillPanel();
        return;
    }
    state_.open.clear();
    openPage(target);
}

void DocsController::applyUpdate(const QJsonObject& update) {
    if (update["channelId"].toString() != state_.channel || !listKnown_) return;
    const QString change = update["change"].toString();

    // What is said about the page open.
    if (change == QLatin1String("comments")) {
        comments_->changedOn(update["pageId"].toString());
        return;
    }

    // Who sees which pages changed: the tree, and the page open, as they are now.
    if (change == QLatin1String("access")) {
        context_.send(MAGIC_DOCS_LIST, QJsonObject{ {"channelId", state_.channel} });
        return;
    }

    if (change == QLatin1String("created") || change == QLatin1String("saved")) {
        Page p;
        p.info = docs::PageInfo::fromJson(update["page"].toObject());
        if (p.info.id == 0) return;

        // Sent alike to everyone: whether this account may edit it is what the tree knew, or, for a new
        // page, what it knew of the page above. The server decides either way.
        const QString known = QString::number(p.info.id);
        const QString above = QString::number(p.info.parentId);
        p.info.readOnly = state_.pages.contains(known) ? state_.pages.value(known).info.readOnly
                        : state_.pages.contains(above) && state_.pages.value(above).info.readOnly;
        p.title = synapsys::text::displayName(unwrap(p.info.title, state_.channel), docs::kMaxTitleChars);
        const QString id = QString::number(p.info.id);
        state_.pages.insert(id, p);
        refreshTree();

        // A page this account just made, now that the tree has it.
        if (id == wanted_ && !editing_) {
            wanted_.clear();
            openPage(id);
            return;
        }
        // The first pages of a channel that had none: there is something to pick now.
        if (state_.open.isEmpty() && !(editing_ && draft_.channelId == state_.channel)) context_.page->docsView()->showEmpty(false);
        // The page open, newer: read again, unless this account is writing it.
        if (id == state_.open && change == QLatin1String("saved") && !(editing_ && draft_.pageId == id))
            context_.send(MAGIC_DOCS_PAGE, QJsonObject{ {"pageId", id} });
        if (id == state_.open) refreshBar();
        return;
    }

    if (change == QLatin1String("moved")) {
        for (const QJsonValue& v : update["places"].toArray()) {
            const QJsonObject place = v.toObject();
            const QString id = place["id"].toString();
            if (!state_.pages.contains(id)) continue;
            state_.pages[id].info.parentId = place["parentId"].toString().toULongLong();
            state_.pages[id].info.position = std::max(0, place["position"].toInt());
        }
        refreshTree();
        refreshBar();
        return;
    }

    if (change == QLatin1String("deleted")) {
        bool openGone = false;
        bool draftGone = false;
        for (const QJsonValue& v : update["pageIds"].toArray()) {
            const QString id = v.toString();
            state_.pages.remove(id);
            openGone = openGone || id == state_.open;
            draftGone = draftGone || (editing_ && id == draft_.pageId);
        }
        refreshTree();

        if (draftGone) {
            // Nothing left to save it over; what was typed stays in the editor, to copy.
            draft_.held = false;
            renew_->stop();
            context_.page->docsView()->editor()->setStatus(text("label.docsDraftPageDeleted"));
            return;
        }
        if (openGone) {
            state_.open.clear();
            context_.page->docsView()->showEmpty(state_.pages.isEmpty());
            if (history_) history_->close();
            refreshBar();
            fillPanel();
        }
        return;
    }

    if (change == QLatin1String("locked") || change == QLatin1String("unlocked")) {
        const QString id = update["pageId"].toString();
        if (!state_.pages.contains(id)) return;
        state_.pages[id].info.lockedBy = change == QLatin1String("locked") ? update["lockedBy"].toString().toULongLong() : 0;
        refreshTree();
        if (id == state_.open && !editing_) {
            DocsPageView::Content c = context_.page->docsView()->page()->content();
            c.meta = metaLine(state_.pages.value(id).info);
            context_.page->docsView()->page()->setContent(c);
            refreshBar();
        }
    }
}

// --- Reading -----------------------------------------------------------------------

void DocsController::openPage(const QString& pageId) {
    if (!isOpen() || pageId.isEmpty()) return;

    // Writing a page here: leaving it for another asks first.
    if (editing_ && draft_.channelId == state_.channel) {
        if (pageId == draft_.pageId) return;
        leaveEditThen([this, pageId] { openPage(pageId); });
        return;
    }

    const bool same = pageId == state_.open;
    state_.open = pageId;
    context_.page->docsView()->setCurrent(pageId);
    if (!same) context_.page->docsView()->showLoading();
    refreshBar();
    context_.send(MAGIC_DOCS_PAGE, QJsonObject{ {"pageId", pageId} });
}

void DocsController::showPage(const QJsonObject& answer) {
    const docs::PageInfo info = docs::PageInfo::fromJson(answer["page"].toObject());
    const QString id = QString::number(info.id);
    if (answer["channelId"].toString() != state_.channel || id != state_.open || (editing_ && draft_.channelId == state_.channel)) return;

    // What the tree knows of it, brought up to date.
    Page known;
    known.info = info;
    known.title = synapsys::text::displayName(unwrap(info.title, state_.channel), docs::kMaxTitleChars);
    state_.pages.insert(id, known);

    const docs::PageText words = docs::PageText::fromJson(
        QJsonDocument::fromJson(unwrap(answer["content"].toString(), state_.channel).toUtf8()).object());
    openBody_ = words.body;
    openMedia_ = words.media;

    versions_.clear();
    for (const QJsonValue& v : answer["versions"].toArray()) versions_.append(docs::VersionInfo::fromJson(v.toObject()));
    versionCount_ = answer["versionCount"].toInteger();

    // The pages that link here, of those this account sees; its own rows, for whoever may change them.
    backlinks_.clear();
    for (const QJsonValue& v : answer["backlinks"].toArray())
        if (state_.pages.contains(v.toString()) && backlinks_.size() < docs::kMaxPages) backlinks_ << v.toString();
    openAccess_.clear();
    accessKnown_ = answer.contains("access");
    if (const auto rows = docs::accessFrom(answer["access"]); accessKnown_ && rows) openAccess_ = *rows;

    // The same page again, newer, stays where its reader was in it.
    DocsView* view = context_.page->docsView();
    const bool reload = id == shown_;
    shown_ = id;
    DocsPageView::Content content;
    content.title = known.title;
    content.meta = metaLine(info);
    content.body = openBody_;
    content.media = openMedia_;

    // Under a line below its words, the pages that link here: links, so a click follows them as any other.
    if (!backlinks_.isEmpty()) {
        QStringList links;
        for (const QString& from : std::as_const(backlinks_)) links << text_::pageLinkText(from, state_.pages.value(from).title);
        content.footerTitle = text("label.docsLinkedFrom");
        content.footer = links.join(QStringLiteral(" · "));
    }
    view->page()->setContent(content);
    view->setCurrent(id);
    view->showPage();
    if (!reload) view->scrollPageToTop();

    comments_->pageShown(id);

    refreshTree();
    refreshBar();
    fillPanel();

    // Who may see it, asked for before it was open.
    if (accessWanted_ == id) {
        accessWanted_.clear();
        openAccessDialog();
    }
}

void DocsController::refreshTree() {
    QVector<DocsView::Row> rows;
    rows.reserve(state_.pages.size());
    for (auto it = state_.pages.constBegin(); it != state_.pages.constEnd(); ++it) {
        DocsView::Row r;
        r.id = it.key();
        r.parentId = QString::number(it->info.parentId);
        r.position = it->info.position;
        r.title = it->title.isEmpty() ? text("label.docsUntitled") : it->title;
        if (it->info.lockedBy != 0) r.editingBy = nameOf(it->info.lockedBy);
        rows.append(r);
    }

    DocsView* view = context_.page->docsView();
    view->setRows(rows);
    view->setCurrent(editing_ && draft_.channelId == state_.channel ? draft_.pageId : state_.open);
}

void DocsController::refreshBar() {
    if (!isOpen()) return;
    ChannelBar* bar = context_.page->channelBar();
    QPushButton* action = bar->actionButton();
    QPushButton* secondary = bar->secondaryButton();
    const bool writingHere = editing_ && draft_.channelId == state_.channel;
    const bool pageOpen = !state_.open.isEmpty() && state_.pages.contains(state_.open);

    // The modes this account has on the page: reading it always, writing it and suggesting changes when it may.
    barModes_.clear();
    if (pageOpen && !(writingHere && draft_.pageId.isEmpty())) {
        barModes_ << Mode::Viewing;
        if (canEditPage(state_.open)) barModes_ << Mode::Editing;
        if (comments_->canComment()) barModes_ << Mode::Suggesting;
    }
    if (!barModes_.contains(mode_)) mode_ = Mode::Viewing;

    const Mode shown = writingHere ? Mode::Editing : mode_;
    QStringList names, icons;
    for (Mode m : std::as_const(barModes_)) {
        names << text(m == Mode::Editing ? "tab.docsEditing" : m == Mode::Suggesting ? "tab.docsSuggesting" : "tab.docsViewing");
        icons << (m == Mode::Editing ? QStringLiteral("edit") : m == Mode::Suggesting ? QStringLiteral("thread") : QStringLiteral("eye"));
    }
    bar->setTabs(barModes_.size() > 1 ? names : QStringList(), barModes_.size() > 1 ? int(barModes_.indexOf(shown)) : -1, icons);
    context_.page->docsView()->page()->setCommenting(!writingHere && comments_->canComment(), mode_ == Mode::Suggesting);

    if (writingHere) {
        bar->showButton(secondary, u"close", text("button.docsCancel"), owner());
        bar->showButton(action, u"save", text("button.docsSave"), owner());
        // Nothing let go while it is on its way.
        secondary->setEnabled(!draft_.saving);
        action->setEnabled(!draft_.saving);

        QStringList path = draft_.pageId.isEmpty() ? QStringList() : pathOf(draft_.pageId);
        if (draft_.pageId.isEmpty()) path << text("label.docsNewPage");
        bar->setPath(path);
        return;
    }

    // Reading: Export beside the modes; Editing is one of them.
    bar->showButton(secondary, u"export", text("button.docsExport"), owner(), pageOpen);
    secondary->setEnabled(!export_);
    action->hide();
    bar->setPath(pageOpen ? pathOf(state_.open) : QStringList());
}

void DocsController::setMode(Mode mode) {
    if (!isOpen()) return;
    const bool writingHere = editing_ && draft_.channelId == state_.channel;

    if (mode == Mode::Editing) {
        // Someone else holding the page: said, and the reader stays where they were.
        const quint64 holder = state_.pages.value(state_.open).info.lockedBy;
        if (!writingHere && holder != 0 && holder != context_.session->user().userId())
            context_.prompts->warn(text("messageBox.docsEditRefused.title"), text("label.docsLockedBy").arg(nameOf(holder)));
        else if (!writingHere)
            startEdit();
        refreshBar();
        return;
    }

    // Out of the editor first, asking if anything would be lost; until then it stays the mode.
    if (writingHere) {
        leaveEditThen([this, mode] {
            mode_ = mode;
            refreshBar();
        });
        refreshBar();
        return;
    }
    mode_ = mode;
    refreshBar();
}

void DocsController::fillPanel() {
    if (!isOpen()) return;
    panel_->clear();
    panel_->setTitle(text("label.panelPageTitle"));
    DocsView* view = context_.page->docsView();

    const bool pageOpen = !state_.open.isEmpty() && state_.pages.contains(state_.open) && !(editing_ && draft_.channelId == state_.channel);
    if (!pageOpen) return;

    // Its headings, each leading to itself.
    panel_->addTab(text("tab.docsContents"));
    QVBoxLayout* outline = panel_->addSection(QString());
    const auto& headings = view->page()->headings();
    if (headings.isEmpty()) outline->addWidget(plainLabel(text("label.docsNoHeadings"), "sidePanelMuted", panel_));
    for (int i = 0; i < headings.size(); ++i) {
        const DocsPageView::Heading& h = headings[i];
        QPushButton* go = linkButton(QString(std::max(0, h.level - 2) * 3, QLatin1Char(' ')) + h.text, panel_);
        go->setProperty("level", h.level);
        // Where it is when clicked, at whatever width the page has by then.
        connect(go, &QPushButton::clicked, this, [view, i] {
            const auto& now = view->page()->headings();
            if (i < now.size()) view->scrollPageTo(now[i].y);
        });
        outline->addWidget(go, 0, Qt::AlignLeft);
    }

    comments_->fillTab();

    // The newest versions, the current one first and brightest.
    panel_->addTab(text("tab.docsVersions"));
    QVBoxLayout* versions = panel_->addSection(QString());
    for (int i = 0; i < versions_.size() && i < kPanelVersions; ++i) {
        const docs::VersionInfo& v = versions_[i];
        QPushButton* go = linkButton(QStringLiteral("%1 · %2 · %3").arg(QString::number(v.version), nameOf(v.editedBy), synapsys::ui::TimeText::ago(v.editedAtMs)), panel_);
        go->setProperty("current", i == 0);
        connect(go, &QPushButton::clicked, this, [this, version = v.version] { openHistory(version); });
        versions->addWidget(go, 0, Qt::AlignLeft);
    }
    QPushButton* all = linkButton(text("button.docsAllVersions").arg(versionCount_), panel_);
    connect(all, &QPushButton::clicked, this, [this] { openHistory(); });
    versions->addWidget(all, 0, Qt::AlignLeft);
}

QString DocsController::metaLine(const docs::PageInfo& info) const {
    QString line = text("label.docsLastEdited").arg(nameOf(info.editedBy), synapsys::ui::TimeText::ago(info.editedAtMs), QString::number(info.version));
    if (info.lockedBy != 0 && info.lockedBy != context_.session->user().userId())
        line += QStringLiteral(" · ") + text("label.docsLockedBy").arg(nameOf(info.lockedBy));
    return line;
}

// --- Writing -----------------------------------------------------------------------

void DocsController::startEdit() {
    if (!canEditPage(state_.open)) return;
    if (editing_ && draft_.channelId != state_.channel) {
        // One draft at a time: the one elsewhere is left first.
        leaveEditThen([this] { startEdit(); });
        return;
    }
    if (editing_) return;

    draft_ = Draft{};
    draft_.channelId = state_.channel;
    draft_.pageId = state_.open;
    draft_.baseVersion = state_.pages.value(state_.open).info.version;
    editing_ = true;

    DocsView* view = context_.page->docsView();
    // A suggestion being accepted starts from the words with it applied.
    view->editor()->start(state_.pages.value(state_.open).title, acceptBody_.isEmpty() ? openBody_ : acceptBody_, openMedia_, false);
    acceptBody_.clear();
    view->editor()->setStatus(text("label.docsTakingHold"));
    view->showEditor();
    refreshBar();
    fillPanel();
    context_.send(MAGIC_DOCS_LOCK, QJsonObject{ {"pageId", state_.open}, {"on", true} });
}

void DocsController::newPage(const QString& parentId) {
    if (!may(ChannelAction::CreateItems) || (!parentId.isEmpty() && parentId != QLatin1String("0") && !canEditPage(parentId))) return;
    if (editing_) {
        leaveEditThen([this, parentId] { newPage(parentId); });
        return;
    }

    // From a template: the channel's own are asked for first.
    newPageParent_ = parentId;
    templatesAsked_ = true;
    context_.send(MAGIC_DOCS_TEMPLATES, QJsonObject{ {"channelId", state_.channel} });
}

void DocsController::showNewPageDialog(const QJsonObject& answer) {
    // Blank, the built-in ones, then the channel's own, newest last.
    QVector<DocsNewPageDialog::Choice> choices{ { QString(), text("template.blank.title"), text("template.blank.description"), QString() } };
    for (const char* name : { "meeting", "decision", "howto", "weekly" }) {
        const QByteArray key = QByteArray("template.") + name;
        choices.append({ QString(), text(key + ".title"), text(key + ".description"), text(key + ".body") });
    }
    for (const QJsonValue& v : answer["templates"].toArray()) {
        if (choices.size() >= 5 + docs::kMaxTemplates) break;
        const docs::Template t = docs::Template::fromJson(v.toObject());
        const QString title = synapsys::text::displayName(unwrap(t.title, state_.channel), docs::kMaxTitleChars);
        const docs::PageText words = docs::PageText::fromJson(QJsonDocument::fromJson(unwrap(t.content, state_.channel).toUtf8()).object());
        if (t.id == 0 || title.isEmpty()) continue;
        choices.append({ QString::number(t.id), text("label.docsOwnTemplate").arg(title), text("label.docsTemplateBy").arg(nameOf(t.createdBy)),
                         words.body });
    }

    const QString parentId = newPageParent_;
    auto* dialog = new DocsNewPageDialog(choices, may(ChannelAction::ManageChannel));
    connect(dialog, &DocsNewPageDialog::deleteRequested, this, [this](const QString& id) {
        context_.send(MAGIC_DOCS_TEMPLATE_DELETE, QJsonObject{ {"templateId", id} });
    });
    connect(dialog, &QDialog::accepted, this, [this, dialog, parentId, channel = state_.channel] {
        if (channel != state_.channel || !may(ChannelAction::CreateItems)) return;
        startNewPage(parentId, dialog->chosen().body);
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void DocsController::startNewPage(const QString& parentId, const QString& body) {
    if (!may(ChannelAction::CreateItems) || editing_) return;

    draft_ = Draft{};
    draft_.channelId = state_.channel;
    editing_ = true;

    DocsView* view = context_.page->docsView();
    view->editor()->start(QString(), body.left(docs::kMaxBodyChars), {}, true, placesForNewPage(), parentId);
    view->showEditor();
    view->setCurrent(QString());
    refreshBar();
    fillPanel();
}

void DocsController::save() {
    if (!editing_ || draft_.saving) return;
    DocsEditor* editor = context_.page->docsView()->editor();

    if (uploading_) {
        editor->setStatus(text("label.docsWaitForFiles"));
        return;
    }
    if (editor->title().isEmpty()) {
        context_.prompts->warn(text("messageBox.docsSaveFailed.title"), text("label.docsTitleNeeded"));
        return;
    }
    if (editor->body().size() > docs::kMaxBodyChars) {
        context_.prompts->warn(text("messageBox.docsSaveFailed.title"), text("label.docsTooLong").arg(docs::kMaxBodyChars));
        return;
    }
    if (!draft_.pageId.isEmpty() && !draft_.held) {
        context_.prompts->warn(text("messageBox.docsSaveFailed.title"), context_.messages->getErrorMessage(QStringLiteral("NOT_LOCKED")));
        return;
    }

    // Only the files its words place, and the posters of the videos among them.
    const QVector<text_::Media> all = text_::mediaOf(editor->media());
    const QSet<QString> placed = text_::placedKeys(editor->body());
    QSet<QString> keptIds;
    for (const QString& key : placed)
        if (const text_::Media* m = text_::find(all, key)) {
            keptIds.insert(m->id());
            if (!m->picture.id.isEmpty()) keptIds.insert(m->picture.id);
        }

    QStringList kept;
    for (const QString& token : editor->media()) {
        const auto asPictures = utils::MessageMarkup::attachments(token);
        const auto asFiles = utils::MessageMarkup::files(token);
        const QString id = !asPictures.isEmpty() ? asPictures.first().id : !asFiles.isEmpty() ? asFiles.first().id : QString();
        if (keptIds.contains(id)) kept << token;
    }
    if (kept.size() > docs::kMaxMedia) {
        context_.prompts->warn(text("messageBox.docsSaveFailed.title"), text("label.docsTooManyFiles").arg(docs::kMaxMedia));
        return;
    }

    QStringList newIds;
    for (const QString& id : editor->newIds())
        if (keptIds.contains(id)) newIds << id;
    if (newIds.size() > docs::kMaxNewAttachments) {
        context_.prompts->warn(text("messageBox.docsSaveFailed.title"), text("label.docsTooManyNewFiles").arg(docs::kMaxNewAttachments));
        return;
    }

    // Sealed under the channel's key, the title apart from the words.
    docs::PageText words;
    words.body = editor->body();
    words.media = kept;
    const QString title = context_.messages->wrap(draft_.channelId, editor->title());
    const QString content = context_.messages->wrap(draft_.channelId, QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)));
    if (title.isEmpty() || content.isEmpty()) return;
    if (title.size() > docs::kMaxSealedTitleChars || content.size() > docs::kMaxSealedContentChars) {
        context_.prompts->warn(text("messageBox.docsSaveFailed.title"), text("label.docsTooLong").arg(docs::kMaxBodyChars));
        return;
    }

    QJsonObject request{ {"title", title}, {"content", content} };
    if (!newIds.isEmpty()) request["attachments"] = QJsonArray::fromStringList(newIds);

    // The pages it links to, for their backlinks: ids only, its words stay sealed.
    request["links"] = QJsonArray::fromStringList(text_::linkedPages(editor->body()));

    if (draft_.pageId.isEmpty()) {
        request["channelId"] = draft_.channelId;
        request["parentId"] = editor->parentId();
        context_.send(MAGIC_DOCS_CREATE, request);
    } else {
        request["pageId"] = draft_.pageId;
        request["baseVersion"] = draft_.baseVersion;
        context_.send(MAGIC_DOCS_SAVE, request);
    }

    draft_.saving = true;
    refreshBar();
}

void DocsController::leaveEditThen(const std::function<void()>& next) {
    if (!editing_) {
        next();
        return;
    }

    DocsEditor* editor = context_.page->docsView()->editor();
    if (!editor->isModified() && !uploading_) {
        endEdit();
        next();
        return;
    }

    synapsys::ui::askToConfirm(context_.page->window(), text("label.docsLeaveTitle"), text("label.docsLeaveBody"), [this, next] {
        endEdit();
        next();
    });
}

void DocsController::endEdit() {
    DocsEditor* editor = context_.page->docsView()->editor();

    // The hold goes back. Uploads nothing saved names are let go; the server keeps the ones a page took.
    if (!draft_.pageId.isEmpty() && draft_.held)
        context_.send(MAGIC_DOCS_LOCK, QJsonObject{ {"pageId", draft_.pageId}, {"on", false} });
    for (const QString& id : editor->newIds()) transfer_->release(id);

    renew_->stop();
    files_->clear();
    uploading_ = false;
    autoSave_ = false;
    pendingSettle_.clear();
    const QString channel = draft_.channelId;
    editing_ = false;
    draft_ = Draft{};
    editor->start(QString(), QString(), {}, false);

    if (channel == state_.channel && isOpen()) {
        DocsView* view = context_.page->docsView();
        if (!state_.open.isEmpty() && state_.pages.contains(state_.open)) {
            view->showPage();
            view->setCurrent(state_.open);
        } else {
            view->showEmpty(state_.pages.isEmpty());
        }
        refreshBar();
        fillPanel();
    }
}

void DocsController::attachFiles() {
    if (!editing_ || uploading_) return;
    if (!context_.session->canIn(draft_.channelId.toULongLong(), model::AttachFiles)) {
        context_.prompts->warn(text("messageBox.docsFailed.title"), context_.messages->getErrorMessage(QStringLiteral("FORBIDDEN")));
        return;
    }

    // Remembered, the way a file picker is expected to remember.
    QSettings settings;
    const QString start = settings.value(QStringLiteral("composer/attachDir"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
    const QStringList paths = QFileDialog::getOpenFileNames(context_.page->window(),
        QCoreApplication::translate("ComposerAttachments", "dialog.attachFiles.title"), start,
        QCoreApplication::translate("ComposerAttachments", "dialog.attachFiles.filterAll") + QStringLiteral(" (*);;")
            + QCoreApplication::translate("ComposerAttachments", "dialog.attachImage.filter")
            + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif);;")
            + QCoreApplication::translate("ComposerAttachments", "dialog.attachFiles.filterVideos")
            + QStringLiteral(" (*.mp4 *.m4v *.mov *.webm *.mkv *.avi *.ogv)"));
    if (paths.isEmpty() || !editing_) return;
    settings.setValue(QStringLiteral("composer/attachDir"), QFileInfo(paths.first()).absolutePath());

    files_->clear();
    files_->addFiles(paths, QString());
    if (files_->isEmpty()) return;   // none taken: it said why

    uploading_ = true;
    context_.page->docsView()->editor()->setStatus(text("label.docsUploading"));
}

void DocsController::offerPageLinks(const QPoint& globalPos) {
    QMenu menu(context_.page);
    for (const auto& [id, title] : placesForNewPage()) {
        const QString plain = state_.pages.value(id).title;
        menu.addAction(synapsys::ui::literalMnemonic(title), this, [this, id, plain] {
            context_.page->docsView()->editor()->insertText(text_::pageLinkText(id, plain));
        });
    }
    if (menu.isEmpty()) menu.addAction(text("label.docsNoPages"))->setEnabled(false);
    menu.exec(globalPos);
}

void DocsController::showPageMenu(const QString& pageId, const QPoint& globalPos) {
    if (!isOpen() || !state_.pages.contains(pageId)) return;
    const Page& p = state_.pages.value(pageId);

    synapsys::ui::Menu menu(context_.page);
    menu.addAction(synapsys::ui::menuIcon(u"open"), text("menu.docsOpen"), this, [this, pageId] { openPage(pageId); });

    if (canEditPage(pageId) && depthOf(pageId) < docs::kMaxDepth)
        menu.addAction(synapsys::ui::menuIcon(u"plus"), text("menu.docsNewInside"), this, [this, pageId] { newPage(pageId); });

    // Who may see it, for whoever manages the channel: opened first, the dialog then.
    if (may(ChannelAction::ManageChannel)) {
        menu.addAction(synapsys::ui::menuIcon(u"lock"), text("menu.docsWhoCanSee"), this, [this, pageId] {
            if (pageId == state_.open && accessKnown_) openAccessDialog();
            else {
                accessWanted_ = pageId;
                openPage(pageId);
            }
        });
        if (pageId == state_.open)
            menu.addAction(synapsys::ui::menuIcon(u"save"), text("menu.docsSaveAsTemplate"), this, &DocsController::saveAsTemplate);
    }
    if (pageId == state_.open) menu.addAction(synapsys::ui::menuIcon(u"download"), text("menu.docsExport"), this, &DocsController::exportPage);

    const bool creator = p.info.createdBy == context_.session->user().userId() && may(ChannelAction::CreateItems);
    if (creator || may(ChannelAction::ManageItems)) {
        menu.addSeparator();
        synapsys::ui::Menu::markDanger(menu.addAction(text("menu.docsDelete"), this, [this, pageId, title = p.title] {
            const int inside = int(subtreeOf(pageId).size()) - 1;
            const QString body = inside > 0 ? text("label.docsDeleteWithPages").arg(title, QString::number(inside))
                                            : text("label.docsDeleteBody").arg(title);
            synapsys::ui::askToConfirm(context_.page->window(), text("label.docsDeleteTitle"), body, [this, pageId] {
                context_.send(MAGIC_DOCS_DELETE, QJsonObject{ {"pageId", pageId} });
            });
        }), u"del");
    }
    menu.exec(globalPos);
}

// --- History -----------------------------------------------------------------------

void DocsController::openHistory(int version) {
    if (!isOpen() || state_.open.isEmpty() || !state_.pages.contains(state_.open)) return;
    if (history_) history_->close();

    const Page& p = state_.pages.value(state_.open);
    auto* dialog = new DocsHistoryDialog(p.title, p.info.version, may(ChannelAction::CreateItems));
    dialog->setProperty("startAt", version);
    history_ = dialog;
    historyPage_ = state_.open;
    historyOffset_ = 0;

    connect(dialog->page(), &DocsPageView::linkActivated, this, &DocsController::followLink);
    connect(dialog, &DocsHistoryDialog::versionWanted, this, [this](int v) {
        context_.send(MAGIC_DOCS_VERSION, QJsonObject{ {"pageId", historyPage_}, {"version", v} });
    });
    connect(dialog, &DocsHistoryDialog::moreWanted, this, [this] {
        context_.send(MAGIC_DOCS_HISTORY, QJsonObject{ {"pageId", historyPage_}, {"offset", historyOffset_} });
    });
    connect(dialog, &DocsHistoryDialog::restoreRequested, this, [this, dialog](int v) {
        if (!state_.pages.contains(historyPage_)) return;
        if (editing_ && draft_.pageId == historyPage_) {
            context_.prompts->warn(text("messageBox.docsFailed.title"), text("label.docsRestoreWhileEditing"));
            return;
        }
        const int base = state_.pages.value(historyPage_).info.version;
        synapsys::ui::askToConfirm(dialog, text("label.docsRestoreTitle"), text("label.docsRestoreBody").arg(v).arg(base + 1),
                                   [this, v, base] {
            context_.send(MAGIC_DOCS_RESTORE, QJsonObject{ {"pageId", historyPage_}, {"version", v}, {"baseVersion", base} });
        });
    });

    synapsys::ui::Overlay::open(dialog, context_.page->window());
    context_.send(MAGIC_DOCS_HISTORY, QJsonObject{ {"pageId", historyPage_}, {"offset", 0} });
}

void DocsController::followLink(const QString& href, const QString& words) {
    const QString pageId = text_::pageOfLink(href);
    if (pageId.isEmpty()) {
        context_.ui->openMessageLink(href, words);
        return;
    }

    // Another page of this channel; one that is gone says so.
    if (!state_.pages.contains(pageId)) {
        context_.prompts->info(text("messageBox.docsPageGone.title"), text("messageBox.docsPageGone.body"));
        return;
    }
    if (history_ && sender() == history_->page()) history_->close();
    openPage(pageId);
}

void DocsController::acceptSuggestion(const QString& id) {
    if (!canEditPage(state_.open) || editing_) return;

    const DocsCommentsController::Talk* it = comments_->find(id);
    if (!it || it->info.kind != docs::Comment::Suggestion || it->info.state != docs::Comment::Open) return;

    // Someone else writing the page: nothing to save it into until they are done.
    const quint64 holder = state_.pages.value(state_.open).info.lockedBy;
    if (holder != 0 && holder != context_.session->user().userId()) {
        context_.prompts->warn(text("messageBox.docsEditRefused.title"), text("label.docsLockedBy").arg(nameOf(holder)));
        return;
    }

    // Its text where it is now, the how-manyth of the same words in that stretch, and the Markdown with the change.
    const text_::CommentWords& w = it->words;
    const QStringList texts = context_.page->docsView()->page()->blockTexts();
    const QPair<int, int> at = text_::findQuote(texts, w.block, w.from, w.quote);
    std::optional<QString> body;
    if (at.first >= 0) {
        int occurrence = 0;
        for (int i = texts[at.first].indexOf(w.quote); i >= 0 && i < at.second; i = texts[at.first].indexOf(w.quote, i + 1)) ++occurrence;
        body = text_::withSuggestion(openBody_, at.first, w.quote, occurrence, w.replacement);
    }
    if (!body) {
        context_.prompts->warn(text("messageBox.docsCommentFailed.title"), text("label.docsSuggestByHand"));
        return;
    }
    if (body->size() > docs::kMaxBodyChars) {
        context_.prompts->warn(text("messageBox.docsCommentFailed.title"), text("label.docsTooLong").arg(docs::kMaxBodyChars));
        return;
    }

    // Held, saved with it, then settled: the editor shows it on the way.
    acceptBody_ = *body;
    pendingSettle_ = id;
    autoSave_ = true;
    startEdit();
    if (!editing_) {
        acceptBody_.clear();
        pendingSettle_.clear();
        autoSave_ = false;
    }
}

bool DocsController::canEditPage(const QString& pageId) const {
    return may(ChannelAction::CreateItems) && state_.pages.contains(pageId) && !state_.pages.value(pageId).info.readOnly;
}

void DocsController::openAccessDialog() {
    if (!isOpen() || state_.open.isEmpty() || !accessKnown_ || !may(ChannelAction::ManageChannel)) return;

    // Every role but the owner's, which holds everything wherever it is; @everyone first.
    model::NamedIds roles{ { QString(), model::kEveryoneRoleId } };
    for (const model::RoleDef& role : context_.session->roles())
        if (!role.isEveryone() && role.id != model::kOwnerRoleId) roles.append({ role.name, role.id });

    // Who may write pages here at all, as the channel says.
    QStringList editors;
    if (!editors_.contains(QString::number(model::kEveryoneRoleId)))
        for (const model::RoleDef& role : context_.session->roles())
            if (editors_.contains(QString::number(role.id))) editors << role.name;

    const QString pageId = state_.open;
    auto* dialog = new DocsAccessDialog(state_.pages.value(pageId).title, roles, openAccess_, editors.join(QStringLiteral(", ")));
    connect(dialog, &QDialog::accepted, this, [this, dialog, pageId] {
        QJsonArray rows;
        for (const docs::AccessRow& r : dialog->rows()) rows.append(r.toJson());
        context_.send(MAGIC_DOCS_ACCESS, QJsonObject{ {"pageId", pageId}, {"rows", rows} });
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void DocsController::saveAsTemplate() {
    if (!isOpen() || state_.open.isEmpty() || !state_.pages.contains(state_.open)) return;

    // Its words without its files: a template is text to start from, the files stay with the page.
    QStringList kept;
    for (const text_::Block& b : text_::blocks(openBody_))
        if (b.kind == text_::Block::Kind::Markdown) kept << b.markdown;
    docs::PageText words;
    words.body = kept.join(QStringLiteral("\n\n"));

    const QString title = context_.messages->wrap(state_.channel, state_.pages.value(state_.open).title);
    const QString content = context_.messages->wrap(state_.channel, QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)));
    if (title.isEmpty() || content.isEmpty() || title.size() > docs::kMaxSealedTitleChars || content.size() > docs::kMaxSealedContentChars) return;
    context_.send(MAGIC_DOCS_TEMPLATE_SAVE, QJsonObject{ {"channelId", state_.channel}, {"title", title}, {"content", content} });
}

void DocsController::exportPage() {
    if (!isOpen() || state_.open.isEmpty() || !state_.pages.contains(state_.open) || export_) return;

    const QString pageId = state_.open;
    const QString title = state_.pages.value(pageId).title;
    const int below = std::max(0, int(subtreeOf(pageId).size()) - 1);
    auto* dialog = new DocsExportDialog(title, below);
    connect(dialog, &QDialog::accepted, this, [this, dialog, pageId, title] {
        if (pageId != state_.open || export_) return;
        const bool pdf = dialog->format() == DocsExportDialog::Format::Pdf;
        const bool withBelow = dialog->includeBelow();

        // Named after the page, its characters made safe for a file name.
        QString name = title;
        name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]")), QStringLiteral("_"));
        name = name.trimmed().left(80);
        if (name.isEmpty()) name = text("label.docsUntitled");
        const QString start = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QLatin1Char('/') + name
                            + (pdf ? QStringLiteral(".pdf") : QStringLiteral(".md"));
        const QString path = QFileDialog::getSaveFileName(context_.page->window(), text("dialog.docsExportSave.title"), start,
                                                          pdf ? text("label.docsExportPdfFilter") : text("label.docsExportMarkdownFilter"));
        if (path.isEmpty() || pageId != state_.open) return;

        // The page first, then the ones below it in tree order, each with how deep it is.
        ExportJob job;
        job.channel = state_.channel;
        job.serial = ++exportSerial_;
        job.pdf = pdf;
        job.path = path;
        std::function<void(const QString&, int)> walk = [&](const QString& id, int depth) {
            if (job.order.size() >= docs::kMaxPages) return;
            job.order << id;
            job.depth.insert(id, depth);
            if (!withBelow) return;
            QVector<const Page*> children;
            for (const Page& p : std::as_const(state_.pages)) if (QString::number(p.info.parentId) == id) children << &p;
            std::sort(children.begin(), children.end(), [](const Page* a, const Page* b) { return a->info.position < b->info.position; });
            for (const Page* child : children) walk(QString::number(child->info.id), depth + 1);
        };
        walk(pageId, 0);

        job.bodies.insert(pageId, openBody_);
        job.media.insert(pageId, openMedia_);
        for (const QString& id : std::as_const(job.order)) if (id != pageId) job.waiting << id;
        export_ = job;
        refreshBar();

        // The words of the pages below, asked for one after another.
        if (!export_->waiting.isEmpty()) context_.send(MAGIC_DOCS_PAGE, QJsonObject{ {"pageId", export_->waiting.first()} });
        else exportIfGathered();
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void DocsController::dropGatheringExport() {
    // Pages still being asked for belong to the channel and the connection they were asked on; one being written is its own.
    if (!export_ || export_->waiting.isEmpty()) return;

    export_.reset();
    if (context_.page) refreshBar();
}

void DocsController::exportIfGathered() {
    if (!export_ || !export_->waiting.isEmpty()) return;

    QVector<DocsExport::Page> pages;
    for (const QString& id : std::as_const(export_->order)) {
        if (!export_->bodies.contains(id)) continue;
        pages.append({ export_->depth.value(id), state_.pages.value(id).title, export_->bodies.value(id), export_->media.value(id) });
    }

    exporter_ = new DocsExport(pages, export_->pdf ? DocsExport::Format::Pdf : DocsExport::Format::Markdown, export_->path, this);
    connect(exporter_, &DocsExport::finished, this, [this](bool ok, const QString& why) {
        const QString path = export_ ? export_->path : QString();
        const int missing = export_ ? export_->missing : 0;
        export_.reset();
        if (exporter_) exporter_->deleteLater();
        refreshBar();
        if (ok && missing > 0)
            context_.prompts->warn(text("messageBox.docsExportedPartly.title"),
                           text("messageBox.docsExportedPartly.body").arg(QDir::toNativeSeparators(path), QString::number(missing)));
        else if (ok) context_.prompts->info(text("messageBox.docsExported.title"), text("messageBox.docsExported.body").arg(QDir::toNativeSeparators(path)));
        else context_.prompts->warn(text("messageBox.docsFailed.title"), why);
    });
    exporter_->start();
}

// --- Helpers -----------------------------------------------------------------------

QStringList DocsController::pathOf(const QString& pageId) const {
    QStringList path;
    for (QString at = pageId; !at.isEmpty() && state_.pages.contains(at) && path.size() <= docs::kMaxDepth;) {
        const Page& p = state_.pages.value(at);
        path.prepend(p.title.isEmpty() ? text("label.docsUntitled") : p.title);
        at = p.info.parentId != 0 ? QString::number(p.info.parentId) : QString();
    }
    return path;
}

int DocsController::depthOf(const QString& pageId) const {
    int depth = 0;
    for (QString at = pageId; !at.isEmpty() && state_.pages.contains(at) && depth <= docs::kMaxDepth; ++depth) {
        const quint64 parent = state_.pages.value(at).info.parentId;
        at = parent != 0 ? QString::number(parent) : QString();
    }
    return depth;
}

QStringList DocsController::subtreeOf(const QString& pageId) const {
    // Children by parent once, then a walk down with a set of those seen:
    // linear in the pages, whatever cycles a server makes of them.
    QMultiHash<QString, QString> children;
    for (auto it = state_.pages.constBegin(); it != state_.pages.constEnd(); ++it)
        children.insert(QString::number(it->info.parentId), it.key());

    QStringList out{ pageId };
    QSet<QString> seen{ pageId };
    for (int i = 0; i < out.size() && out.size() <= docs::kMaxPages; ++i)
        for (const QString& child : children.values(out[i]))
            if (!seen.contains(child)) {
                seen.insert(child);
                out << child;
            }
    return out;
}

QVector<QPair<QString, QString>> DocsController::placesForNewPage() const {
    // The tree in order, each page indented by how deep it is.
    QHash<quint64, QVector<const Page*>> children;
    for (const Page& p : state_.pages) children[state_.pages.contains(QString::number(p.info.parentId)) ? p.info.parentId : 0].append(&p);
    for (auto it = children.begin(); it != children.end(); ++it)
        std::sort(it->begin(), it->end(), [](const Page* a, const Page* b) {
            return a->info.position != b->info.position ? a->info.position < b->info.position : a->info.id < b->info.id;
        });

    QVector<QPair<QString, QString>> out;
    std::function<void(quint64, int)> walk = [&](quint64 parent, int depth) {
        if (depth >= docs::kMaxDepth) return;
        for (const Page* p : children.value(parent)) {
            const QString title = p->title.isEmpty() ? text("label.docsUntitled") : p->title;
            out.append({ QString::number(p->info.id), QString(depth * 4, QLatin1Char(' ')) + title });
            walk(p->info.id, depth + 1);
        }
    };
    walk(0, 0);
    return out;
}

QString DocsController::unwrap(const QString& sealed, const QString& channelId) const {
    return context_.messages->unwrap(channelId, sealed).value_or(text("label.docsUnreadable"));
}

QString DocsController::nameOf(quint64 userId) const {
    if (userId == 0) return {};
    const QString name = context_.ui->getMessageModel()->context()->nameForUserId(userId);
    return name.isEmpty() ? text("label.docsSomeone") : name;
}

}
