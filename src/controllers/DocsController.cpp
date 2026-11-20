#include "DocsController.h"
#include "src/ui/Menu.h"

#include "src/controllers/ComposerAttachments.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/network/AttachmentTransfer.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/dialogs/ImageViewerDialog.h"
#include "src/ui/components/dialogs/VideoPlayerDialog.h"
#include "src/ui/components/elements/Attachments/SaveAttachment.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/ChannelViews/SidePanel.h"
#include "src/ui/components/elements/Docs/DocsComments.h"
#include "src/ui/components/elements/Docs/DocsDialogs.h"
#include "src/ui/components/elements/Docs/DocsEditor.h"
#include "src/ui/components/elements/Docs/DocsExport.h"
#include "src/ui/components/elements/Docs/DocsHistoryDialog.h"
#include "src/ui/components/elements/Docs/DocsPageView.h"
#include "src/ui/components/elements/Docs/DocsView.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/Avatars.h"
#include "src/ui/PlainText.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/DateTimeFormat.h"
#include "src/utils/DocsText.h"
#include "src/shared/NCCrypt.h"
#include "src/utils/TextSanitize.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFileDialog>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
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
    QString text(const char* key) { return QCoreApplication::translate("DocsController", key); }

    /** @brief How many times an export asks again for a page the server refused as too often, before it is left out. */
    constexpr int kMostExportRetries = 5;

    /** @brief Whose the bar's buttons are, while they are this controller's. */
    const char* kOwner = "docs";

    /** @brief How many versions the panel names. */
    constexpr int kPanelVersions = 3;

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    QPushButton* linkButton(const QString& words, QWidget* parent) {
        // Names in it are other people's: an '&' shows, and is no shortcut.
        auto* b = new QPushButton(synapsys::ui::literalMnemonic(words), parent);
        b->setObjectName(QStringLiteral("sidePanelLink"));
        b->setCursor(Qt::PointingHandCursor);
        return b;
    }

    /** @return When something happened, as the docs say it: a while ago, or the day. */
    QString agoText(qint64 ms) {
        if (ms <= 0) return {};

        const QDateTime when = QDateTime::fromMSecsSinceEpoch(ms).toUTC();
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const qint64 seconds = std::max<qint64>(0, when.secsTo(now));
        if (seconds < 60) return text("label.docsJustNow");
        if (seconds < 3600) return text("label.docsMinutesAgo").arg(seconds / 60);

        const QDate today = now.toLocalTime().date();
        const QDate day = when.toLocalTime().date();
        const qint64 days = day.daysTo(today);
        if (days <= 0) return text("label.docsHoursAgo").arg(seconds / 3600);
        if (days == 1) return text("label.docsYesterday");
        if (days < 14) return text("label.docsDaysAgo").arg(days);
        if (days < 56) return text("label.docsWeeksAgo").arg(days / 7);
        return DateTimeFormat::instance().formatDate(day);
    }
}

DocsController::DocsController(const ControllerContext& context, network::AttachmentTransfer* transfer, QObject* parent)
    : QObject(parent), context_(context), transfer_(transfer) {
    Q_ASSERT(context_.page && context_.ui && context_.messages && context_.socket && context_.session && transfer && context_.prompts);

    panel_ = new SidePanel(context_.page);
    context_.page->addSidePanel(panel_);

    // No tray: what is uploaded goes into the draft, where the cursor is.
    files_ = new ComposerAttachments(nullptr, transfer, context_.prompts, this);

    commentsRefresh_ = new QTimer(this);
    commentsRefresh_->setSingleShot(true);
    commentsRefresh_->setInterval(300);
    connect(commentsRefresh_, &QTimer::timeout, this, [this] {
        if (!open_.isEmpty() && open_ == commentsPage_) requestComments();
    });

    // The hold on a context_.page being edited, renewed well before it runs out.
    renew_ = new QTimer(this);
    renew_->setInterval(docs::kLockRenewSeconds * 1000);
    connect(renew_, &QTimer::timeout, this, [this] {
        if (editing_ && !draft_.pageId.isEmpty())
            send(MAGIC_DOCS_LOCK, QJsonObject{ {"pageId", draft_.pageId}, {"on", true} });
    });
}

void DocsController::setMaxFileBytes(qint64 bytes) {
    files_->setMaxFileBytes(bytes);
}

bool DocsController::docsOpen() const {
    const quint64 channel = context_.session->currentChannelId();
    return context_.session->currentDmPeerId().isEmpty() && channel != 0 && context_.session->threadParent(channel) == 0
        && context_.session->channelType(channel) == model::ChannelType::Docs;
}

bool DocsController::canWrite() const {
    return docsOpen() && context_.session->canIn(context_.session->currentChannelId(), model::CreatePages);
}

void DocsController::connectSignals() {
    DocsView* view = context_.page->docsView();
    ChannelBar* bar = context_.page->channelBar();

    // After the channel is open and its bar says so.
    auto later = [this] { QMetaObject::invokeMethod(this, &DocsController::placeChanged, Qt::QueuedConnection); };
    connect(context_.session, &session::ClientSession::currentChannelChanged, this, later);
    connect(context_.session, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(context_.session, &session::ClientSession::permissionsChanged, this, later);
    connect(context_.session, &session::ClientSession::cleared, this, [this] {
        renew_->stop();
        commentsRefresh_->stop();
        commentAsks_.clear();
        commentsPaging_ = false;
        commentsPages_ = 0;
        dropGatheringExport();
        files_->clear();
        editing_ = false;
        uploading_ = false;
        draft_ = Draft{};
        channel_.clear();
        pages_.clear();
        open_.clear();
        listKnown_ = false;
        if (history_) history_->close();
        if (context_.page && context_.page->sidePanel() == panel_) context_.page->setSidePanel(nullptr);
    });

    // The bar: Export and Edit, or Cancel and Save while writing.
    connect(bar->secondaryButton(), &QPushButton::clicked, this, [this, bar] {
        if (bar->secondaryButton()->property("owner").toString() != QLatin1String(kOwner)) return;
        if (editing_ && draft_.channelId == channel_) leaveEditThen([] {});
        else exportPage();
    });
    connect(bar->actionButton(), &QPushButton::clicked, this, [this, bar] {
        if (bar->actionButton()->property("owner").toString() != QLatin1String(kOwner)) return;
        if (editing_ && draft_.channelId == channel_) save();
        else startEdit();
    });
    connect(bar, &ChannelBar::tabClicked, this, [this](int index) {
        if (!docsOpen() || index < 0 || index >= barModes_.size()) return;
        setMode(barModes_[index]);
    });
    connect(bar, &ChannelBar::pathClicked, this, [this](int index) {
        if (!docsOpen() || open_.isEmpty()) return;

        // The path is the open page's ancestors, then the page.
        QStringList ids;
        for (QString at = open_; !at.isEmpty() && pages_.contains(at) && ids.size() <= docs::kMaxDepth;) {
            ids.prepend(at);
            const quint64 parent = pages_.value(at).info.parentId;
            at = parent != 0 ? QString::number(parent) : QString();
        }
        if (index >= 0 && index < ids.size()) openPage(ids[index]);
    });

    // The tree.
    connect(view, &DocsView::pageActivated, this, &DocsController::openPage);
    connect(view, &DocsView::newPageRequested, this, &DocsController::newPage);
    connect(view, &DocsView::pageMenuRequested, this, &DocsController::showPageMenu);
    connect(view, &DocsView::pageMoved, this, [this](const QString& id, const QString& parentId, int index) {
        if (!canWrite()) return;
        if (parentId != QLatin1String("0") && depthOf(parentId) + 1 > docs::kMaxDepth) {
            context_.prompts->warn(text("messageBox.docsFailed.title"), context_.messages->getErrorMessage(QStringLiteral("TOO_DEEP")));
            return;
        }
        send(MAGIC_DOCS_MOVE, QJsonObject{ {"pageId", id}, {"parentId", parentId}, {"index", index} });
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
        pageView->setNames([names](quint64 id) { return names->nameForUserId(id); },
                           [names](quint64 id) { return names->nameForChannelId(id); });
    };

    wirePage(view->page());
    wirePage(view->editor()->preview());
    connect(view->page(), &DocsPageView::headingsChanged, this, [this] { if (docsOpen()) fillPanel(); });

    // What selected text is said about, and where marked text leads.
    connect(view->page(), &DocsPageView::commentRequested, this, [this](const DocsPageView::Anchor& a) {
        writeComment(QString(), a.quote, a.block, a.from, false);
    });
    connect(view->page(), &DocsPageView::suggestRequested, this, [this](const DocsPageView::Anchor& a) {
        writeComment(QString(), a.quote, a.block, a.from, true);
    });
    connect(view->page(), &DocsPageView::highlightActivated, this, &DocsController::goToThread);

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
        if (editing_ && !draft_.pageId.isEmpty()) send(MAGIC_DOCS_LOCK, QJsonObject{ {"pageId", draft_.pageId}, {"on", true} });
        commentsPage_.clear();
        if (docsOpen()) send(MAGIC_DOCS_LIST, QJsonObject{ {"channelId", channel_} });
    });
}

// --- Where the reader is ---------------------------------------------------------

void DocsController::placeChanged() {
    if (!context_.page) return;
    ChannelBar* bar = context_.page->channelBar();
    QPushButton* action = bar->actionButton();
    QPushButton* secondary = bar->secondaryButton();

    if (!docsOpen()) {
        for (QPushButton* b : { action, secondary })
            if (b->property("owner").toString() == QLatin1String(kOwner)) {
                b->hide();
                b->setProperty("owner", QVariant());
            }
        if (context_.page->sidePanel() == panel_) context_.page->setSidePanel(nullptr);
        channel_.clear();
        return;
    }

    action->setProperty("owner", QString::fromLatin1(kOwner));
    secondary->setProperty("owner", QString::fromLatin1(kOwner));
    context_.page->setSidePanel(panel_);
    context_.page->docsView()->setCanWrite(canWrite());

    const QString channel = QString::number(context_.session->currentChannelId());
    if (channel == channel_) {
        // Only what may be done here changed.
        refreshBar();
        fillPanel();
        return;
    }

    // Another docs channel: its tree from the start.
    channel_ = channel;
    pages_.clear();
    editors_.clear();
    listKnown_ = false;
    open_.clear();
    shown_.clear();
    openBody_.clear();
    openMedia_.clear();
    versions_.clear();
    versionCount_ = 0;
    commentsPage_.clear();
    comments_.clear();
    commentsPaging_ = false;
    commentsPages_ = 0;
    ++commentsGeneration_;
    dropGatheringExport();
    mode_ = Mode::Viewing;

    DocsView* view = context_.page->docsView();
    view->setRows({});
    view->page()->setHighlights({});
    view->setCurrent(QString());

    // A page this account was writing here is where it was left.
    if (editing_ && draft_.channelId == channel_) {
        open_ = draft_.pageId;
        view->showEditor();
    } else {
        view->showLoading();
    }
    refreshBar();
    fillPanel();
    send(MAGIC_DOCS_LIST, QJsonObject{ {"channelId", channel_} });
}

void DocsController::handleFrame(quint32 magic, const QJsonObject& obj) {
    if (!context_.page) return;

    const bool ok = obj["status"].toString() == QLatin1String("success");
    const QString error = ok ? QString() : context_.messages->getErrorMessage(obj["error"].toString(QStringLiteral("ACTION_FAILED")));
    DocsEditor* editor = context_.page->docsView()->editor();

    switch (magic) {
        case MAGIC_DOCS_LIST_RESPONSE:
            if (obj["channelId"].toString() != channel_) break;
            if (ok) showList(obj);
            else context_.page->docsView()->showProblem(error);
            break;

        case MAGIC_DOCS_PAGE_RESPONSE: {
            // A page an export is gathering, one at a time.
            const QString id = ok ? QString::number(docs::PageInfo::fromJson(obj["page"].toObject()).id) : obj["pageId"].toString();
            if (export_ && !export_->waiting.isEmpty() && export_->waiting.first() == id) {
                // Asked too often: the same page again once the server says it may be, not left out.
                if (!ok && obj["error"].toString() == QLatin1String("RATE_LIMITED") && ++export_->retries <= kMostExportRetries) {
                    const int wait = std::clamp(obj["retryAfterSeconds"].toInt(), 1, 60);
                    QTimer::singleShot(wait * 1000, this, [this, serial = export_->serial, id] {
                        if (export_ && export_->serial == serial && !export_->waiting.isEmpty() && export_->waiting.first() == id)
                            send(MAGIC_DOCS_PAGE, QJsonObject{ {"pageId", id} });
                    });
                    break;
                }

                export_->retries = 0;
                export_->waiting.removeFirst();
                if (ok && obj["channelId"].toString() == export_->channel) {
                    const docs::PageText words = docs::PageText::fromJson(
                        QJsonDocument::fromJson(unseal(obj["content"].toString(), export_->channel).toUtf8()).object());
                    export_->bodies.insert(id, words.body);
                    export_->media.insert(id, words.media);
                } else {
                    // Gone, refused, or another channel's: named at the end, not passed over.
                    ++export_->missing;
                }
                if (!export_->waiting.isEmpty()) send(MAGIC_DOCS_PAGE, QJsonObject{ {"pageId", export_->waiting.first()} });
                else exportIfGathered();
                if (id != open_) break;
            }

            if (ok) showPage(obj);
            else if (obj["pageId"].toString() == open_ && !editing_) context_.page->docsView()->showProblem(error);
            break;
        }

        case MAGIC_DOCS_TEMPLATES_RESPONSE:
            if (!templatesAsked_ || obj["channelId"].toString() != channel_) break;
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
            showComments(obj, ok);
            break;

        case MAGIC_DOCS_COMMENT_ADD_RESPONSE:
        case MAGIC_DOCS_COMMENT_RESOLVE_RESPONSE:
        case MAGIC_DOCS_COMMENT_DELETE_RESPONSE:
        case MAGIC_DOCS_SUGGESTION_SETTLE_RESPONSE:
            // What changed reaches every reader as MAGIC_DOCS_UPDATE; only a refusal is said here.
            if (!ok) context_.prompts->warn(text("messageBox.docsCommentFailed.title"), error);
            break;

        case MAGIC_DOCS_LOCK_RESPONSE: {
            if (!editing_ || obj["pageId"].toString() != draft_.pageId) break;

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
                break;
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
            break;
        }

        case MAGIC_DOCS_CREATE_RESPONSE:
        case MAGIC_DOCS_SAVE_RESPONSE: {
            // Only the answer to this draft's save: a late one for another
            // page would end this draft, its text and its hold with it.
            if (!editing_ || !draft_.saving) break;
            const bool create = magic == MAGIC_DOCS_CREATE_RESPONSE;
            if (create != draft_.pageId.isEmpty()) break;
            if (!create && obj.contains("pageId") && obj["pageId"].toString() != draft_.pageId) break;
            if (create && obj.contains("channelId") && obj["channelId"].toString() != draft_.channelId) break;

            draft_.saving = false;
            autoSave_ = false;
            if (ok) {
                // A suggestion saved into the page: settled now that it is in.
                if (!create && !pendingSettle_.isEmpty())
                    send(MAGIC_DOCS_SUGGESTION_SETTLE, QJsonObject{ {"commentId", pendingSettle_}, {"accepted", true} });
                pendingSettle_.clear();

                // Read back as saved: a new page once the tree has it, a saved one when its new version comes.
                if (magic == MAGIC_DOCS_CREATE_RESPONSE) wanted_ = obj["pageId"].toString();
                const QString shown = magic == MAGIC_DOCS_CREATE_RESPONSE ? wanted_ : draft_.pageId;
                endEdit();
                if (pages_.contains(shown)) openPage(shown);
            } else {
                refreshBar();
                context_.prompts->warn(text("messageBox.docsSaveFailed.title"), error);
            }
            break;
        }

        case MAGIC_DOCS_HISTORY_RESPONSE: {
            if (!history_ || obj["pageId"].toString() != historyPage_) break;
            if (!ok) {
                history_->addEntries({}, false);
                break;
            }

            QVector<DocsHistoryDialog::Entry> entries;
            for (const QJsonValue& v : obj["versions"].toArray()) {
                const docs::VersionInfo info = docs::VersionInfo::fromJson(v.toObject());
                QString label = QStringLiteral("%1 · %2 · %3").arg(info.version).arg(nameOf(info.editedBy), agoText(info.editedAtMs));
                if (info.restoredFrom > 0) label += QStringLiteral(" · ") + text("label.docsRestoredFrom").arg(info.restoredFrom);
                entries.append({ info.version, label });
            }
            historyOffset_ += int(entries.size());
            const bool first = obj["offset"].toInt() == 0;
            history_->addEntries(entries, obj["more"].toBool());
            if (first) history_->pick(history_->property("startAt").toInt());
            break;
        }

        case MAGIC_DOCS_VERSION_RESPONSE: {
            if (!history_ || obj["pageId"].toString() != historyPage_) break;
            if (!ok) {
                history_->setVersionMissing(obj["version"].toInt(), error);
                break;
            }

            const docs::VersionInfo info = docs::VersionInfo::fromJson(obj["version"].toObject());
            const docs::PageText words = docs::PageText::fromJson(
                QJsonDocument::fromJson(unseal(obj["content"].toString(), channel_).toUtf8()).object());
            DocsPageView::Content content;
            content.title = synapsys::text::displayName(unseal(obj["title"].toString(), channel_), docs::kMaxTitleChars);
            content.meta = text("label.docsVersionMeta").arg(nameOf(info.editedBy), agoText(info.editedAtMs), QString::number(info.version));
            content.body = words.body;
            content.media = words.media;
            history_->setVersion(info.version, content);
            break;
        }

        case MAGIC_DOCS_RESTORE_RESPONSE:
            if (ok) {
                if (history_) history_->close();
            } else {
                context_.prompts->warn(text("messageBox.docsFailed.title"), error);
            }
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

void DocsController::showList(const QJsonObject& answer) {
    pages_.clear();
    for (const QJsonValue& v : answer["pages"].toArray()) {
        // No more than a channel holds: the tree is walked per change.
        if (pages_.size() >= docs::kMaxPages) break;
        Page p;
        p.info = docs::PageInfo::fromJson(v.toObject());
        if (p.info.id == 0) continue;
        p.title = synapsys::text::displayName(unseal(p.info.title, channel_), docs::kMaxTitleChars);
        pages_.insert(QString::number(p.info.id), p);
    }

    editors_.clear();
    for (const QJsonValue& v : answer["editors"].toArray()) editors_ << v.toString();
    listKnown_ = true;
    refreshTree();

    // Where to be: what was asked for, what was open, or the first page at the top.
    DocsView* view = context_.page->docsView();
    if (editing_ && draft_.channelId == channel_) {
        fillPanel();
        refreshBar();
        return;
    }

    QString target = !wanted_.isEmpty() && pages_.contains(wanted_) ? wanted_ : open_;
    wanted_.clear();
    if (target.isEmpty() || !pages_.contains(target)) {
        target.clear();
        int best = INT_MAX;
        for (const Page& p : std::as_const(pages_))
            if (p.info.parentId == 0 && p.info.position < best) {
                best = p.info.position;
                target = QString::number(p.info.id);
            }
    }

    if (target.isEmpty()) {
        open_.clear();
        view->showEmpty(true);
        refreshBar();
        fillPanel();
        return;
    }
    open_.clear();
    openPage(target);
}

void DocsController::applyUpdate(const QJsonObject& update) {
    if (update["channelId"].toString() != channel_ || !listKnown_) return;
    const QString change = update["change"].toString();

    // What is said about the page open.
    if (change == QLatin1String("comments")) {
        // Bursts of them (a reply, a resolve, a delete) are one ask, as the ask is for every comment of the page.
        if (update["pageId"].toString() == open_ && open_ == commentsPage_) commentsRefresh_->start();
        return;
    }

    // Who sees which pages changed: the tree, and the page open, as they are now.
    if (change == QLatin1String("access")) {
        send(MAGIC_DOCS_LIST, QJsonObject{ {"channelId", channel_} });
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
        p.info.readOnly = pages_.contains(known) ? pages_.value(known).info.readOnly
                        : pages_.contains(above) && pages_.value(above).info.readOnly;
        p.title = synapsys::text::displayName(unseal(p.info.title, channel_), docs::kMaxTitleChars);
        const QString id = QString::number(p.info.id);
        pages_.insert(id, p);
        refreshTree();

        // A page this account just made, now that the tree has it.
        if (id == wanted_ && !editing_) {
            wanted_.clear();
            openPage(id);
            return;
        }
        // The first pages of a channel that had none: there is something to pick now.
        if (open_.isEmpty() && !(editing_ && draft_.channelId == channel_)) context_.page->docsView()->showEmpty(false);
        // The page open, newer: read again, unless this account is writing it.
        if (id == open_ && change == QLatin1String("saved") && !(editing_ && draft_.pageId == id))
            send(MAGIC_DOCS_PAGE, QJsonObject{ {"pageId", id} });
        if (id == open_) refreshBar();
        return;
    }

    if (change == QLatin1String("moved")) {
        for (const QJsonValue& v : update["places"].toArray()) {
            const QJsonObject place = v.toObject();
            const QString id = place["id"].toString();
            if (!pages_.contains(id)) continue;
            pages_[id].info.parentId = place["parentId"].toString().toULongLong();
            pages_[id].info.position = std::max(0, place["position"].toInt());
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
            pages_.remove(id);
            openGone = openGone || id == open_;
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
            open_.clear();
            context_.page->docsView()->showEmpty(pages_.isEmpty());
            if (history_) history_->close();
            refreshBar();
            fillPanel();
        }
        return;
    }

    if (change == QLatin1String("locked") || change == QLatin1String("unlocked")) {
        const QString id = update["pageId"].toString();
        if (!pages_.contains(id)) return;
        pages_[id].info.lockedBy = change == QLatin1String("locked") ? update["lockedBy"].toString().toULongLong() : 0;
        refreshTree();
        if (id == open_ && !editing_) {
            DocsPageView::Content c = context_.page->docsView()->page()->content();
            c.meta = metaLine(pages_.value(id).info);
            context_.page->docsView()->page()->setContent(c);
            refreshBar();
        }
    }
}

// --- Reading -----------------------------------------------------------------------

void DocsController::openPage(const QString& pageId) {
    if (!docsOpen() || pageId.isEmpty()) return;

    // Writing a page here: leaving it for another asks first.
    if (editing_ && draft_.channelId == channel_) {
        if (pageId == draft_.pageId) return;
        leaveEditThen([this, pageId] { openPage(pageId); });
        return;
    }

    const bool same = pageId == open_;
    open_ = pageId;
    context_.page->docsView()->setCurrent(pageId);
    if (!same) context_.page->docsView()->showLoading();
    refreshBar();
    send(MAGIC_DOCS_PAGE, QJsonObject{ {"pageId", pageId} });
}

void DocsController::showPage(const QJsonObject& answer) {
    const docs::PageInfo info = docs::PageInfo::fromJson(answer["page"].toObject());
    const QString id = QString::number(info.id);
    if (answer["channelId"].toString() != channel_ || id != open_ || (editing_ && draft_.channelId == channel_)) return;

    // What the tree knows of it, brought up to date.
    Page known;
    known.info = info;
    known.title = synapsys::text::displayName(unseal(info.title, channel_), docs::kMaxTitleChars);
    pages_.insert(id, known);

    const docs::PageText words = docs::PageText::fromJson(
        QJsonDocument::fromJson(unseal(answer["content"].toString(), channel_).toUtf8()).object());
    openBody_ = words.body;
    openMedia_ = words.media;

    versions_.clear();
    for (const QJsonValue& v : answer["versions"].toArray()) versions_.append(docs::VersionInfo::fromJson(v.toObject()));
    versionCount_ = answer["versionCount"].toInteger();

    // The pages that link here, of those this account sees; its own rows, for whoever may change them.
    backlinks_.clear();
    for (const QJsonValue& v : answer["backlinks"].toArray())
        if (pages_.contains(v.toString()) && backlinks_.size() < docs::kMaxPages) backlinks_ << v.toString();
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
        for (const QString& from : std::as_const(backlinks_)) links << text_::pageLinkText(from, pages_.value(from).title);
        content.footerTitle = text("label.docsLinkedFrom");
        content.footer = links.join(QStringLiteral(" · "));
    }
    view->page()->setContent(content);
    view->setCurrent(id);
    view->showPage();
    if (!reload) view->scrollPageToTop();

    // What is said about it: asked for when it is another page; marked again on the new words either way.
    if (id != commentsPage_) {
        commentsPage_ = id;
        comments_.clear();
        currentThread_.clear();
        showResolved_ = false;
        commentsPaging_ = false;
        commentsPages_ = 0;
        requestComments();
    }
    refreshHighlights();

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
    rows.reserve(pages_.size());
    for (auto it = pages_.constBegin(); it != pages_.constEnd(); ++it) {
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
    view->setCurrent(editing_ && draft_.channelId == channel_ ? draft_.pageId : open_);
}

void DocsController::refreshBar() {
    if (!docsOpen()) return;
    ChannelBar* bar = context_.page->channelBar();
    QPushButton* action = bar->actionButton();
    QPushButton* secondary = bar->secondaryButton();
    const bool writingHere = editing_ && draft_.channelId == channel_;
    const bool pageOpen = !open_.isEmpty() && pages_.contains(open_);

    // The modes this account has on the page: reading it always, writing it and suggesting changes when it may.
    barModes_.clear();
    if (pageOpen && !(writingHere && draft_.pageId.isEmpty())) {
        barModes_ << Mode::Viewing;
        if (canEditPage(open_)) barModes_ << Mode::Editing;
        if (canComment()) barModes_ << Mode::Suggesting;
    }
    if (!barModes_.contains(mode_)) mode_ = Mode::Viewing;

    const Mode shown = writingHere ? Mode::Editing : mode_;
    QStringList names;
    for (Mode m : std::as_const(barModes_))
        names << text(m == Mode::Editing ? "tab.docsEditing" : m == Mode::Suggesting ? "tab.docsSuggesting" : "tab.docsViewing");
    bar->setTabs(barModes_.size() > 1 ? names : QStringList(), barModes_.size() > 1 ? int(barModes_.indexOf(shown)) : -1);
    context_.page->docsView()->page()->setCommenting(!writingHere && canComment(), mode_ == Mode::Suggesting);

    if (writingHere) {
        secondary->setText(text("button.docsCancel"));
        action->setText(text("button.docsSave"));
        secondary->show();
        action->show();
        // Nothing let go while it is on its way.
        secondary->setEnabled(!draft_.saving);
        action->setEnabled(!draft_.saving);
        action->setToolTip(QString());

        QStringList path = draft_.pageId.isEmpty() ? QStringList() : pathOf(draft_.pageId);
        if (draft_.pageId.isEmpty()) path << text("label.docsNewPage");
        bar->setPath(path);
        return;
    }

    // Reading: Export beside the modes; Editing is one of them.
    secondary->setText(text("button.docsExport"));
    secondary->setEnabled(!export_);
    secondary->setVisible(pageOpen);
    action->hide();
    bar->setPath(pageOpen ? pathOf(open_) : QStringList());
}

void DocsController::setMode(Mode mode) {
    if (!docsOpen()) return;
    const bool writingHere = editing_ && draft_.channelId == channel_;

    if (mode == Mode::Editing) {
        // Someone else holding the page: said, and the reader stays where they were.
        const quint64 holder = pages_.value(open_).info.lockedBy;
        if (!writingHere && holder != 0 && holder != static_cast<quint64>(context_.session->user().userId()))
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
    if (!docsOpen()) return;
    panel_->clear();
    panel_->setTitle(text("label.panelPageTitle"));
    DocsView* view = context_.page->docsView();

    const bool pageOpen = !open_.isEmpty() && pages_.contains(open_) && !(editing_ && draft_.channelId == channel_);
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

    // What is said about it: the open threads counted on the tab.
    int open = 0;
    for (const Talk& t : std::as_const(comments_)) open += t.info.isThread() && !t.info.resolved ? 1 : 0;
    commentsTab_ = panel_->addTab(open > 0 ? text("tab.docsCommentsCount").arg(open) : text("tab.docsComments"), QStringLiteral("comments"));
    fillComments(panel_->addSection(QString(), commentsTab_));

    // The newest versions, the current one first and brightest.
    panel_->addTab(text("tab.docsVersions"));
    QVBoxLayout* versions = panel_->addSection(QString());
    for (int i = 0; i < versions_.size() && i < kPanelVersions; ++i) {
        const docs::VersionInfo& v = versions_[i];
        QPushButton* go = linkButton(QStringLiteral("%1 · %2 · %3").arg(v.version).arg(nameOf(v.editedBy), agoText(v.editedAtMs)), panel_);
        go->setProperty("current", i == 0);
        connect(go, &QPushButton::clicked, this, [this, version = v.version] { openHistory(version); });
        versions->addWidget(go, 0, Qt::AlignLeft);
    }
    QPushButton* all = linkButton(text("button.docsAllVersions").arg(versionCount_), panel_);
    connect(all, &QPushButton::clicked, this, [this] { openHistory(); });
    versions->addWidget(all, 0, Qt::AlignLeft);
}

QString DocsController::metaLine(const docs::PageInfo& info) const {
    QString line = text("label.docsLastEdited").arg(nameOf(info.editedBy), agoText(info.editedAtMs), QString::number(info.version));
    if (info.lockedBy != 0 && info.lockedBy != static_cast<quint64>(context_.session->user().userId()))
        line += QStringLiteral(" · ") + text("label.docsLockedBy").arg(nameOf(info.lockedBy));
    return line;
}

// --- Writing -----------------------------------------------------------------------

void DocsController::startEdit() {
    if (!canEditPage(open_)) return;
    if (editing_ && draft_.channelId != channel_) {
        // One draft at a time: the one elsewhere is left first.
        leaveEditThen([this] { startEdit(); });
        return;
    }
    if (editing_) return;

    draft_ = Draft{};
    draft_.channelId = channel_;
    draft_.pageId = open_;
    draft_.baseVersion = pages_.value(open_).info.version;
    editing_ = true;

    DocsView* view = context_.page->docsView();
    // A suggestion being accepted starts from the words with it applied.
    view->editor()->start(pages_.value(open_).title, acceptBody_.isEmpty() ? openBody_ : acceptBody_, openMedia_, false);
    acceptBody_.clear();
    view->editor()->setStatus(text("label.docsTakingHold"));
    view->showEditor();
    refreshBar();
    fillPanel();
    send(MAGIC_DOCS_LOCK, QJsonObject{ {"pageId", open_}, {"on", true} });
}

void DocsController::newPage(const QString& parentId) {
    if (!canWrite() || (!parentId.isEmpty() && parentId != QLatin1String("0") && !canEditPage(parentId))) return;
    if (editing_) {
        leaveEditThen([this, parentId] { newPage(parentId); });
        return;
    }

    // From a template: the channel's own are asked for first.
    newPageParent_ = parentId;
    templatesAsked_ = true;
    send(MAGIC_DOCS_TEMPLATES, QJsonObject{ {"channelId", channel_} });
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
        const QString title = synapsys::text::displayName(unseal(t.title, channel_), docs::kMaxTitleChars);
        const docs::PageText words = docs::PageText::fromJson(QJsonDocument::fromJson(unseal(t.content, channel_).toUtf8()).object());
        if (t.id == 0 || title.isEmpty()) continue;
        choices.append({ QString::number(t.id), text("label.docsOwnTemplate").arg(title), text("label.docsTemplateBy").arg(nameOf(t.createdBy)),
                         words.body });
    }

    const QString parentId = newPageParent_;
    auto* dialog = new DocsNewPageDialog(choices, context_.session->canIn(context_.session->currentChannelId(), model::ManageChannels));
    connect(dialog, &DocsNewPageDialog::deleteRequested, this, [this](const QString& id) {
        send(MAGIC_DOCS_TEMPLATE_DELETE, QJsonObject{ {"templateId", id} });
    });
    connect(dialog, &QDialog::accepted, this, [this, dialog, parentId, channel = channel_] {
        if (channel != channel_ || !canWrite()) return;
        startNewPage(parentId, dialog->chosen().body);
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void DocsController::startNewPage(const QString& parentId, const QString& body) {
    if (!canWrite() || editing_) return;

    draft_ = Draft{};
    draft_.channelId = channel_;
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
    const QString title = seal(editor->title(), draft_.channelId);
    const QString content = seal(QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)), draft_.channelId);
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
        send(MAGIC_DOCS_CREATE, request);
    } else {
        request["pageId"] = draft_.pageId;
        request["baseVersion"] = draft_.baseVersion;
        send(MAGIC_DOCS_SAVE, request);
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
        send(MAGIC_DOCS_LOCK, QJsonObject{ {"pageId", draft_.pageId}, {"on", false} });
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

    if (channel == channel_ && docsOpen()) {
        DocsView* view = context_.page->docsView();
        if (!open_.isEmpty() && pages_.contains(open_)) {
            view->showPage();
            view->setCurrent(open_);
        } else {
            view->showEmpty(pages_.isEmpty());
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
        const QString plain = pages_.value(id).title;
        menu.addAction(synapsys::ui::literalMnemonic(title), this, [this, id, plain] {
            context_.page->docsView()->editor()->insertText(text_::pageLinkText(id, plain));
        });
    }
    if (menu.isEmpty()) menu.addAction(text("label.docsNoPages"))->setEnabled(false);
    menu.exec(globalPos);
}

void DocsController::showPageMenu(const QString& pageId, const QPoint& globalPos) {
    if (!docsOpen() || !pages_.contains(pageId)) return;
    const Page& p = pages_.value(pageId);
    const quint64 channel = context_.session->currentChannelId();

    synapsys::ui::Menu menu(context_.page);
    menu.addAction(synapsys::ui::menuIcon(u"open"), text("menu.docsOpen"), this, [this, pageId] { openPage(pageId); });

    if (canEditPage(pageId) && depthOf(pageId) < docs::kMaxDepth)
        menu.addAction(synapsys::ui::menuIcon(u"plus"), text("menu.docsNewInside"), this, [this, pageId] { newPage(pageId); });

    // Who may see it, for whoever manages the channel: opened first, the dialog then.
    if (context_.session->canIn(channel, model::ManageChannels)) {
        menu.addAction(synapsys::ui::menuIcon(u"lock"), text("menu.docsWhoCanSee"), this, [this, pageId] {
            if (pageId == open_ && accessKnown_) openAccessDialog();
            else {
                accessWanted_ = pageId;
                openPage(pageId);
            }
        });
        if (pageId == open_)
            menu.addAction(synapsys::ui::menuIcon(u"save"), text("menu.docsSaveAsTemplate"), this, &DocsController::saveAsTemplate);
    }
    if (pageId == open_) menu.addAction(synapsys::ui::menuIcon(u"download"), text("menu.docsExport"), this, &DocsController::exportPage);

    const bool creator = p.info.createdBy == static_cast<quint64>(context_.session->user().userId()) && canWrite();
    if (creator || context_.session->canIn(channel, model::ManagePages)) {
        menu.addSeparator();
        synapsys::ui::Menu::markDanger(menu.addAction(text("menu.docsDelete"), this, [this, pageId, title = p.title] {
            const int inside = int(subtreeOf(pageId).size()) - 1;
            const QString body = inside > 0 ? text("label.docsDeleteWithPages").arg(title, QString::number(inside))
                                            : text("label.docsDeleteBody").arg(title);
            synapsys::ui::askToConfirm(context_.page->window(), text("label.docsDeleteTitle"), body, [this, pageId] {
                send(MAGIC_DOCS_DELETE, QJsonObject{ {"pageId", pageId} });
            });
        }), u"del");
    }
    menu.exec(globalPos);
}

// --- History -----------------------------------------------------------------------

void DocsController::openHistory(int version) {
    if (!docsOpen() || open_.isEmpty() || !pages_.contains(open_)) return;
    if (history_) history_->close();

    const Page& p = pages_.value(open_);
    auto* dialog = new DocsHistoryDialog(p.title, p.info.version, canWrite());
    dialog->setProperty("startAt", version);
    history_ = dialog;
    historyPage_ = open_;
    historyOffset_ = 0;

    connect(dialog->page(), &DocsPageView::linkActivated, this, &DocsController::followLink);
    connect(dialog, &DocsHistoryDialog::versionWanted, this, [this](int v) {
        send(MAGIC_DOCS_VERSION, QJsonObject{ {"pageId", historyPage_}, {"version", v} });
    });
    connect(dialog, &DocsHistoryDialog::moreWanted, this, [this] {
        send(MAGIC_DOCS_HISTORY, QJsonObject{ {"pageId", historyPage_}, {"offset", historyOffset_} });
    });
    connect(dialog, &DocsHistoryDialog::restoreRequested, this, [this, dialog](int v) {
        if (!pages_.contains(historyPage_)) return;
        if (editing_ && draft_.pageId == historyPage_) {
            context_.prompts->warn(text("messageBox.docsFailed.title"), text("label.docsRestoreWhileEditing"));
            return;
        }
        const int base = pages_.value(historyPage_).info.version;
        synapsys::ui::askToConfirm(dialog, text("label.docsRestoreTitle"), text("label.docsRestoreBody").arg(v).arg(base + 1),
                                   [this, v, base] {
            send(MAGIC_DOCS_RESTORE, QJsonObject{ {"pageId", historyPage_}, {"version", v}, {"baseVersion", base} });
        });
    });

    synapsys::ui::Overlay::open(dialog, context_.page->window());
    send(MAGIC_DOCS_HISTORY, QJsonObject{ {"pageId", historyPage_}, {"offset", 0} });
}

void DocsController::followLink(const QString& href, const QString& words) {
    const QString pageId = text_::pageOfLink(href);
    if (pageId.isEmpty()) {
        context_.ui->openMessageLink(href, words);
        return;
    }

    // Another page of this channel; one that is gone says so.
    if (!pages_.contains(pageId)) {
        context_.prompts->info(text("messageBox.docsPageGone.title"), text("messageBox.docsPageGone.body"));
        return;
    }
    if (history_ && sender() == history_->page()) history_->close();
    openPage(pageId);
}

// --- Who may see a page, templates, taking a page away ------------------------------

// --- Comments and suggestions -------------------------------------------------------------

bool DocsController::canComment() const {
    return docsOpen() && !open_.isEmpty() && pages_.contains(open_)
        && context_.session->canIn(context_.session->currentChannelId(), model::SendMessages);
}

void DocsController::requestComments(const QString& after) {
    if (!docsOpen() || open_.isEmpty() || !context_.socket->isConnected()) return;

    // A first page starts the list again: answers to an older ask are told apart by their generation.
    if (after.isEmpty()) ++commentsGeneration_;
    commentAsks_.append(commentsGeneration_);

    QJsonObject request{ {"pageId", open_} };
    if (!after.isEmpty()) request["after"] = after;
    send(MAGIC_DOCS_COMMENTS, request);
}

void DocsController::showComments(const QJsonObject& answer, bool ok) {
    // Answers come in the order asked: this one is the oldest ask's.
    if (commentAsks_.isEmpty()) return;
    const bool current = commentAsks_.takeFirst() == commentsGeneration_;
    if (!current || answer["pageId"].toString() != open_) return;

    // A page of them: the first replaces what was shown, the rest follow it.
    const bool first = !commentsPaging_;
    commentsPaging_ = false;
    if (first) commentsAsLoaded_ = std::exchange(comments_, {});

    // A refusal leaves what was shown as it was.
    if (!ok && first) comments_ = commentsAsLoaded_;

    // No more than a page keeps, each opened under the channel's key, unless it is the one opened before.
    const qsizetype most = qsizetype(docs::kMaxOpenThreads + docs::kMaxResolvedThreads) * (docs::kMaxReplies + 1);
    QHash<quint64, const Talk*> known;
    for (const Talk& t : std::as_const(commentsAsLoaded_)) known.insert(t.info.id, &t);

    if (ok) {
        for (const QJsonValue& v : answer["comments"].toArray()) {
            if (comments_.size() >= most) break;

            Talk t;
            t.info = docs::Comment::fromJson(v.toObject());
            if (t.info.id == 0 || QString::number(t.info.pageId) != open_) continue;

            const auto before = known.constFind(t.info.id);
            if (before != known.constEnd() && (*before)->info.content == t.info.content) {
                t.words = (*before)->words;
            } else {
                t.words = text_::CommentWords::fromJson(QJsonDocument::fromJson(unseal(t.info.content, channel_).toUtf8()).object());
                if (t.words.text.isEmpty() && t.words.quote.isEmpty()) t.words.text = text("label.docsCommentUnreadable");
            }
            comments_.append(t);
        }
    }

    // The next page, while the server has one and the most this page keeps is not yet reached.
    static constexpr int kMostPages = 64;
    const QString next = answer["after"].toString();
    const bool digits = !next.isEmpty() && std::all_of(next.cbegin(), next.cend(), [](QChar c) { return c.isDigit(); });
    if (ok && answer["more"].toBool() && digits && next != commentsAfter_ && comments_.size() < most && ++commentsPages_ < kMostPages) {
        commentsPaging_ = true;
        commentsAfter_ = next;
        requestComments(next);
        return;
    }

    commentsAsLoaded_.clear();
    commentsAfter_.clear();
    commentsPages_ = 0;
    refreshHighlights();
    fillPanel();
}

void DocsController::refreshHighlights() {
    stale_.clear();
    where_.clear();
    DocsPageView* view = context_.page->docsView()->page();
    if (!docsOpen() || open_.isEmpty() || open_ != commentsPage_) {
        view->setHighlights({});
        return;
    }

    // Each open thread's text where it is now; one no longer there is noted, not marked.
    const QStringList texts = view->blockTexts();
    QVector<DocsPageView::Highlight> marks;
    for (const Talk& t : std::as_const(comments_)) {
        if (!t.info.isThread() || t.info.resolved || t.words.block < 0) continue;

        const QString id = QString::number(t.info.id);
        const QPair<int, int> at = text_::findQuote(texts, t.words.block, t.words.from, t.words.quote);
        if (at.first < 0) {
            stale_.insert(id);
            continue;
        }
        where_.insert(id, at);
        marks.append({ id, at.first, at.second, int(t.words.quote.size()), t.info.kind == docs::Comment::Suggestion });
    }
    view->setHighlights(marks);
}

void DocsController::fillComments(QVBoxLayout* into) {
    const quint64 me = static_cast<quint64>(context_.session->user().userId());
    const bool editor = canEditPage(open_);
    const bool moderator = context_.session->canIn(context_.session->currentChannelId(), model::ManagePages);
    UsersTreeModel* users = context_.ui->getUsersTreeModel();

    const auto entryOf = [&](const Talk& t) {
        DocsThreadCard::Entry e;
        e.id = QString::number(t.info.id);
        e.author = nameOf(t.info.authorId);
        const QString username = users->usernameOf(t.info.authorId);
        e.avatar = synapsys::ui::avatar::of(username.isEmpty() ? e.author : username, users->avatarOf(t.info.authorId), 22);
        e.when = agoText(t.info.createdAtMs);
        e.text = t.words.text;
        e.deletable = t.info.authorId == me || moderator;
        return e;
    };

    // Threads with their replies, in page order: where their text is now, the ones whose text is gone last.
    QVector<const Talk*> threads;
    QHash<quint64, QVector<const Talk*>> replies;
    for (const Talk& t : std::as_const(comments_)) {
        if (t.info.isThread()) threads.append(&t);
        else replies[t.info.threadId].append(&t);
    }
    std::stable_sort(threads.begin(), threads.end(), [this](const Talk* a, const Talk* b) {
        const QPair<int, int> none{ INT_MAX, INT_MAX };
        return where_.value(QString::number(a->info.id), none) < where_.value(QString::number(b->info.id), none);
    });

    int resolved = 0;
    const auto addCard = [&](const Talk* t) {
        DocsThreadCard::Thread c;
        c.id = QString::number(t->info.id);
        c.suggestion = t->info.kind == docs::Comment::Suggestion;
        c.state = t->info.state;
        c.resolved = t->info.resolved;
        c.stale = stale_.contains(c.id);
        c.quote = t->words.quote;
        c.replacement = t->words.replacement;
        c.first = entryOf(*t);
        for (const Talk* r : replies.value(t->info.id)) c.replies.append(entryOf(*r));
        c.canReply = canComment();
        c.canResolve = t->info.authorId == me || editor;
        c.canSettle = editor;

        auto* card = new DocsThreadCard(c, panel_);
        card->setCurrent(c.id == currentThread_);
        connect(card, &DocsThreadCard::activated, this, [this](const QString& id) {
            // The text it is about, on the page.
            currentThread_ = id;
            for (DocsThreadCard* other : panel_->findChildren<DocsThreadCard*>()) other->setCurrent(other->threadId() == id);
            if (where_.contains(id)) {
                DocsView* view = context_.page->docsView();
                const int y = view->page()->yOf(where_.value(id).first, where_.value(id).second);
                if (y >= 0) view->scrollPageTo(std::max(0, y - 48));
            }
        });
        connect(card, &DocsThreadCard::replyRequested, this, [this, quote = c.quote](const QString& id) {
            writeComment(id, quote, -1, 0, false);
        });
        connect(card, &DocsThreadCard::resolveRequested, this, [this](const QString& id, bool on) {
            send(MAGIC_DOCS_COMMENT_RESOLVE, QJsonObject{ {"commentId", id}, {"resolved", on} });
        });
        connect(card, &DocsThreadCard::settleRequested, this, [this](const QString& id, bool accepted) {
            if (accepted) acceptSuggestion(id);
            else send(MAGIC_DOCS_SUGGESTION_SETTLE, QJsonObject{ {"commentId", id}, {"accepted", false} });
        });
        connect(card, &DocsThreadCard::deleteRequested, this, [this](const QString& id) {
            synapsys::ui::askToConfirm(context_.page->window(), text("label.docsDeleteCommentTitle"), text("label.docsDeleteCommentBody"),
                                       [this, id] { send(MAGIC_DOCS_COMMENT_DELETE, QJsonObject{ {"commentId", id} }); });
        });
        into->addWidget(card);
    };

    for (const Talk* t : std::as_const(threads)) {
        if (t->info.resolved) ++resolved;
        else addCard(t);
    }

    // The resolved ones, counted, and shown on asking.
    if (resolved > 0) {
        QPushButton* toggle = linkButton(text(showResolved_ ? "button.docsHideResolved" : "button.docsShowResolved").arg(resolved), panel_);
        toggle->setProperty("current", false);
        connect(toggle, &QPushButton::clicked, this, [this] {
            showResolved_ = !showResolved_;
            fillPanel();
        });
        into->addWidget(toggle, 0, Qt::AlignLeft);
        if (showResolved_)
            for (const Talk* t : std::as_const(threads))
                if (t->info.resolved) addCard(t);
    }

    // How to start one, for whoever may.
    if (threads.isEmpty()) into->addWidget(plainLabel(text("label.docsNoComments"), "sidePanelMuted", panel_));
    if (canComment()) into->addWidget(plainLabel(text("label.docsCommentHint"), "sidePanelMuted", panel_));
}

void DocsController::writeComment(const QString& threadId, const QString& quote, int block, int from, bool suggestion) {
    if (!canComment()) return;
    if (threadId.isEmpty() && quote.size() > docs::kMaxQuoteChars) {
        context_.prompts->warn(text("messageBox.docsCommentFailed.title"), text("label.docsQuoteTooLong").arg(docs::kMaxQuoteChars));
        return;
    }

    const auto kind = suggestion ? DocsCommentDialog::Kind::Suggestion
                    : threadId.isEmpty() ? DocsCommentDialog::Kind::Comment : DocsCommentDialog::Kind::Reply;
    auto* dialog = new DocsCommentDialog(kind, quote);
    connect(dialog, &QDialog::accepted, this, [this, dialog, threadId, quote, block, from, suggestion,
                                               channel = channel_, pageId = open_] {
        if (channel != channel_ || pageId != open_ || !canComment()) return;

        // Sealed as one: what it says, and for a new thread the text it is about.
        text_::CommentWords words;
        words.text = dialog->words();
        if (threadId.isEmpty()) {
            words.quote = quote;
            words.block = block;
            words.from = from;
        }
        if (suggestion) words.replacement = dialog->replacement();
        const QString sealed = seal(QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)), channel_);
        if (sealed.isEmpty()) return;
        if (sealed.size() > docs::kMaxSealedCommentChars) {
            context_.prompts->warn(text("messageBox.docsCommentFailed.title"), text("label.docsCommentTooLongSealed"));
            return;
        }

        send(MAGIC_DOCS_COMMENT_ADD, QJsonObject{ {"pageId", pageId}, {"threadId", threadId.isEmpty() ? QStringLiteral("0") : threadId},
                                                  {"kind", suggestion ? int(docs::Comment::Suggestion) : int(docs::Comment::Note)},
                                                  {"content", sealed} });
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void DocsController::acceptSuggestion(const QString& id) {
    if (!canEditPage(open_) || editing_) return;

    const auto it = std::find_if(comments_.cbegin(), comments_.cend(), [&id](const Talk& t) { return QString::number(t.info.id) == id; });
    if (it == comments_.cend() || it->info.kind != docs::Comment::Suggestion || it->info.state != docs::Comment::Open) return;

    // Someone else writing the page: nothing to save it into until they are done.
    const quint64 holder = pages_.value(open_).info.lockedBy;
    if (holder != 0 && holder != static_cast<quint64>(context_.session->user().userId())) {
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

void DocsController::goToThread(const QString& id) {
    if (!docsOpen() || commentsTab_ < 0) return;

    // A resolved one shown, if it is one.
    const auto it = std::find_if(comments_.cbegin(), comments_.cend(), [&id](const Talk& t) { return QString::number(t.info.id) == id; });
    if (it == comments_.cend()) return;
    currentThread_ = id;
    if (it->info.resolved) showResolved_ = true;
    fillPanel();

    panel_->showTab(commentsTab_);

    // The panel's old cards wait to be deleted and are listed before the new ones: the last is the one that stays.
    QPointer<DocsThreadCard> found;
    for (DocsThreadCard* card : panel_->findChildren<DocsThreadCard*>())
        if (card->threadId() == id) found = card;

    // After the panel is laid out, so where the card is is known.
    if (found) QTimer::singleShot(0, found, [this, found] { if (found) panel_->reveal(found); });
}

bool DocsController::canEditPage(const QString& pageId) const {
    return canWrite() && pages_.contains(pageId) && !pages_.value(pageId).info.readOnly;
}

void DocsController::openAccessDialog() {
    if (!docsOpen() || open_.isEmpty() || !accessKnown_ || !context_.session->canIn(context_.session->currentChannelId(), model::ManageChannels)) return;

    // Every role but the owner's, which holds everything wherever it is; @everyone first.
    QVector<QPair<quint64, QString>> roles{ { model::kEveryoneRoleId, QString() } };
    for (const model::RoleDef& role : context_.session->roles())
        if (!role.isEveryone() && role.id != model::kOwnerRoleId) roles.append({ role.id, role.name });

    // Who may write pages here at all, as the channel says.
    QStringList editors;
    if (!editors_.contains(QString::number(model::kEveryoneRoleId)))
        for (const model::RoleDef& role : context_.session->roles())
            if (editors_.contains(QString::number(role.id))) editors << role.name;

    const QString pageId = open_;
    auto* dialog = new DocsAccessDialog(pages_.value(pageId).title, roles, openAccess_, editors.join(QStringLiteral(", ")));
    connect(dialog, &QDialog::accepted, this, [this, dialog, pageId] {
        QJsonArray rows;
        for (const docs::AccessRow& r : dialog->rows()) rows.append(r.toJson());
        send(MAGIC_DOCS_ACCESS, QJsonObject{ {"pageId", pageId}, {"rows", rows} });
    });
    synapsys::ui::Overlay::open(dialog, context_.page->window());
}

void DocsController::saveAsTemplate() {
    if (!docsOpen() || open_.isEmpty() || !pages_.contains(open_)) return;

    // Its words without its files: a template is text to start from, the files stay with the page.
    QStringList kept;
    for (const text_::Block& b : text_::blocks(openBody_))
        if (b.kind == text_::Block::Kind::Markdown) kept << b.markdown;
    docs::PageText words;
    words.body = kept.join(QStringLiteral("\n\n"));

    const QString title = seal(pages_.value(open_).title, channel_);
    const QString content = seal(QString::fromUtf8(QJsonDocument(words.toJson()).toJson(QJsonDocument::Compact)), channel_);
    if (title.isEmpty() || content.isEmpty() || title.size() > docs::kMaxSealedTitleChars || content.size() > docs::kMaxSealedContentChars) return;
    send(MAGIC_DOCS_TEMPLATE_SAVE, QJsonObject{ {"channelId", channel_}, {"title", title}, {"content", content} });
}

void DocsController::exportPage() {
    if (!docsOpen() || open_.isEmpty() || !pages_.contains(open_) || export_) return;

    const QString pageId = open_;
    const QString title = pages_.value(pageId).title;
    const int below = std::max(0, int(subtreeOf(pageId).size()) - 1);
    auto* dialog = new DocsExportDialog(title, below);
    connect(dialog, &QDialog::accepted, this, [this, dialog, pageId, title] {
        if (pageId != open_ || export_) return;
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
        if (path.isEmpty() || pageId != open_) return;

        // The page first, then the ones below it in tree order, each with how deep it is.
        ExportJob job;
        job.channel = channel_;
        job.serial = ++exportSerial_;
        job.pdf = pdf;
        job.path = path;
        std::function<void(const QString&, int)> walk = [&](const QString& id, int depth) {
            if (job.order.size() >= docs::kMaxPages) return;
            job.order << id;
            job.depth.insert(id, depth);
            if (!withBelow) return;
            QVector<const Page*> children;
            for (const Page& p : std::as_const(pages_)) if (QString::number(p.info.parentId) == id) children << &p;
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
        if (!export_->waiting.isEmpty()) send(MAGIC_DOCS_PAGE, QJsonObject{ {"pageId", export_->waiting.first()} });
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
        pages.append({ export_->depth.value(id), pages_.value(id).title, export_->bodies.value(id), export_->media.value(id) });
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
    for (QString at = pageId; !at.isEmpty() && pages_.contains(at) && path.size() <= docs::kMaxDepth;) {
        const Page& p = pages_.value(at);
        path.prepend(p.title.isEmpty() ? text("label.docsUntitled") : p.title);
        at = p.info.parentId != 0 ? QString::number(p.info.parentId) : QString();
    }
    return path;
}

int DocsController::depthOf(const QString& pageId) const {
    int depth = 0;
    for (QString at = pageId; !at.isEmpty() && pages_.contains(at) && depth <= docs::kMaxDepth; ++depth) {
        const quint64 parent = pages_.value(at).info.parentId;
        at = parent != 0 ? QString::number(parent) : QString();
    }
    return depth;
}

QStringList DocsController::subtreeOf(const QString& pageId) const {
    // Children by parent once, then a walk down with a set of those seen:
    // linear in the pages, whatever cycles a server makes of them.
    QMultiHash<QString, QString> children;
    for (auto it = pages_.constBegin(); it != pages_.constEnd(); ++it)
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
    for (const Page& p : pages_) children[pages_.contains(QString::number(p.info.parentId)) ? p.info.parentId : 0].append(&p);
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

QString DocsController::seal(const QString& plain, const QString& channelId) const {
    if (!context_.messages->hasChannelKey(channelId)) return {};
    return QString::fromStdString(NCCrypt(context_.messages->getChannelKey(channelId)).msgEncrypt(plain.toStdString()));
}

QString DocsController::unseal(const QString& sealed, const QString& channelId) const {
    if (sealed.isEmpty() || !context_.messages->hasChannelKey(channelId)) return {};

    // Text that will not open is shown as such. An exception let out of a
    // slot would end the client of everyone who opens the channel.
    try {
        return QString::fromStdString(NCCrypt(context_.messages->getChannelKey(channelId)).msgDecrypt(sealed.toStdString()));
    } catch (const std::exception&) {
        return text("label.docsUnreadable");
    }
}

QString DocsController::nameOf(quint64 userId) const {
    if (userId == 0) return {};
    const QString name = context_.ui->getMessageModel()->nameForUserId(userId);
    return name.isEmpty() ? text("label.docsSomeone") : name;
}

void DocsController::send(quint32 magic, const QJsonObject& request) {
    if (!context_.socket->isConnected()) return;
    context_.socket->sendSecureRequest(magic, QJsonDocument(request).toJson(QJsonDocument::Compact));
}

}
