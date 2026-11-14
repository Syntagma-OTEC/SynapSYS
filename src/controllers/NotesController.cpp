/**
 * @file NotesController.cpp
 * @brief Implementation of NotesController.h.
 * @author SashexSRB
 */

#include "NotesController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/SavedController.h"
#include "src/controllers/UiController.h"
#include "src/model/Forward.h"
#include "src/network/PersonalCalendar.h"
#include "src/network/PersonalNotes.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/components/elements/Notes/NotebookPanel.h"
#include "src/ui/components/elements/Sidebar/PersonalList.h"
#include "src/ui/components/elements/Sidebar/SidebarSwitch.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/Menu.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/DateTimeFormat.h"
#include "src/utils/MessageMarkup.h"
#include "src/utils/AttachmentFiles.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/AvatarStore.h"
#include "src/utils/ImagePrep.h"
#include "src/utils/NoteFiles.h"
#include "src/utils/NotebookMarkdown.h"
#include "src/utils/TextSanitize.h"
#include "ui_chatPage.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImageReader>
#include <QSaveFile>
#include <QtConcurrent>
#include <QStandardItemModel>
#include <QTimer>

#include <algorithm>

using synapsys::model::Message;
using synapsys::network::DmHistoryStore;
using synapsys::network::PersonalNotes;
using synapsys::network::PersonalCalendar;

namespace synapsys::controller {

namespace {

    /** @brief Most notes a search lists; the newest first. */
    constexpr int kMostFound = 50;

    /** @brief How many notes above one jumped to are shown with it. */
    constexpr int kAboveJumped = 50;

    /** @brief Largest picture or file an import brings in, as a message's may be. */
    constexpr qint64 kMaxImportedFileBytes = 25LL * 1024 * 1024;

    /** @brief How long a saved message waits for its pictures and files before it is kept without the rest. */
    constexpr int kSaveWaitMs = 120 * 1000;

    /** @brief What a notebook's file is called in the folder it is exported to. */
    const QString kNotebookFile = QStringLiteral("notebook.md");

    /** @brief The pictures and files a note's text names: kept in the notes' folder, never asked of a server. */
    void markFiles(const QString& text) {
        // Only those that are there: an id a note merely names would send a chat's picture of it to the notes'
        // folder for the rest of the session.
        QStringList ids = synapsys::utils::notefiles::idsIn(text);
        ids.removeIf([](const QString& id) { return !QFile::exists(synapsys::utils::notefiles::pathOf(id)); });
        if (ids.isEmpty()) return;
        synapsys::utils::AttachmentImages::instance().markNoteIds(ids);
        synapsys::utils::AttachmentFiles::instance().markNoteIds(ids);
    }

    /**
     * @return An imported note's words, kept from being read as pictures, files or cards: those come with the
     *         note only as the files beside it, never as what its text says.
     */
    QString escapeTokens(const QString& text) {
        static const QRegularExpression token(QStringLiteral("\\A\\s*<(?:img|file|video|audio|link|reply|fwd):"));
        return token.match(text).hasMatch() ? QStringLiteral("\\") + text : text;
    }

    /** @brief Deletes the pictures and files a note's text names, from disk and from memory. */
    void dropFiles(const QString& text) {
        markFiles(text);
        synapsys::utils::AttachmentImages::instance().forget(synapsys::utils::MessageMarkup::attachments(text));
        synapsys::utils::AttachmentFiles::instance().forget(synapsys::utils::MessageMarkup::files(text));
        synapsys::utils::notefiles::remove(text);
    }

    /** @return What a note's card in the panel shows: its words, or the names of its pictures and files. */
    QString preview(const QString& text) {
        const QString words = synapsys::utils::MessageMarkup::body(text);
        if (!words.trimmed().isEmpty()) return words;
        QStringList names;
        for (const auto& a : synapsys::utils::MessageMarkup::attachments(text)) names << a.name;
        for (const auto& f : synapsys::utils::MessageMarkup::files(text)) names << f.name;
        return names.join(QStringLiteral(", "));
    }

    /** @return @p text cut to what a note holds, an ellipsis where it was cut. */
    QString fitted(const QString& text) {
        bool cut = false;
        const QString kept = synapsys::text::leftCodePoints(text, PersonalNotes::kMaxNoteChars - 1, &cut);
        return cut ? kept + QChar(0x2026) : text;
    }
}

NotesController::NotesController(session::ClientSession* session, MessageController* messageController,
                                 UiController* uiController, Ui::ChatPage* ui, QObject* parent)
    : QObject(parent), session_(session), messageController_(messageController), uiController_(uiController), ui_(ui) {
    panel_ = new NotebookPanel;
    uiController_->chatPage()->addSidePanel(panel_);

    flash_ = new QTimer(this);
    flash_->setSingleShot(true);
    connect(flash_, &QTimer::timeout, this, [this] {
        static_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setFlashedMessageId(QString());
        ui_->listMessages->viewport()->update();
    });
}

QString NotesController::text(const char* key) const {
    return QCoreApplication::translate("NotesController", key);
}

void NotesController::connectSignals() {
    auto& notes = PersonalNotes::instance();
    PersonalList* list = uiController_->chatPage()->personalList();

    // Open with any account's key once it is known; shut with the session.
    connect(session_, &session::ClientSession::dmIdentityChanged, this, [this] {
        if (!session_->dmMasterKey().isEmpty()) PersonalNotes::instance().unlock(session_->dmAccountId(), session_->dmMasterKey());
        refreshForwardable();
    });
    connect(session_, &session::ClientSession::cleared, this, [this] {
        // Saves still gathering their pictures and files are for the session that ended: dropped, with what they sealed.
        // A file still being sealed finds its save gone and removes itself.
        for (const PendingSave& save : std::as_const(saves_)) dropKept(save);
        saves_.clear();
        PersonalNotes::instance().lock();
        refreshForwardable();
    });

    // After Delete all, opened afresh for whoever is signed in: a new key, nothing in it.
    connect(&notes, &PersonalNotes::allDeleted, this, [this] {
        if (!session_->dmMasterKey().isEmpty()) PersonalNotes::instance().unlock(session_->dmAccountId(), session_->dmMasterKey());
        refreshForwardable();
    });

    // A disk that would not take a write: said once a run; what was changed stays in memory meanwhile.
    connect(&notes, &PersonalNotes::writeFailed, this, [this] {
        if (writeFailedShown_) return;
        writeFailedShown_ = true;
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, text("messageBox.notesRefused.title"),
                                 text("messageBox.notesNotWritten.body"));
    });
    connect(session_, &session::ClientSession::currentNotebookChanged, this, [this](const QString& id) {
        if (id.isEmpty() && !shown_.isEmpty()) left();
    });

    connect(&notes, &PersonalNotes::notebooksChanged, this, &NotesController::rebuildList);
    connect(&notes, &PersonalNotes::openChanged, this, &NotesController::rebuildList);
    connect(&notes, &PersonalNotes::notesChanged, this, [this](const QString& id) {
        if (id != shown_) return;
        refreshPanel();
        refreshBar();
    });

    connect(list, &PersonalList::notebookActivated, this, &NotesController::open);
    connect(list, &PersonalList::addMenuRequested, this, &NotesController::showAddMenu);
    connect(list, &PersonalList::notebookMenuRequested, this, &NotesController::showNotebookMenu);
    connect(uiController_->chatPage()->channelBar(), &ChannelBar::notebookMenuRequested, this, [this](const QPoint& at) {
        if (isOpen()) showNotebookMenu(shown_, at);
    });

    // A saved message's pictures and files, as they arrive.
    const auto arrived = [this](const QString& id) {
        const QList<int> pending = saves_.keys();
        for (int save : pending)
            if (saves_.value(save).waiting.contains(id)) gatherSave(save);
    };
    connect(&utils::AttachmentImages::instance(), &utils::AttachmentImages::changed, this, arrived);
    connect(&utils::AttachmentFiles::instance(), &utils::AttachmentFiles::changed, this, arrived);

    // A message copied in; a note moved out.
    connect(uiController_, &UiController::saveToNotesRequested, this, &NotesController::saveMessage);
    connect(uiController_, &UiController::moveNoteRequested, this, &NotesController::moveNote);

    connect(panel_, &NotebookPanel::searchChanged, this, &NotesController::search);
    connect(panel_, &NotebookPanel::noteActivated, this, &NotesController::showNote);

    // A pin asked for from the list's hover bar or its menu.
    connect(uiController_, &UiController::pinMessageRequested, this, [this](const QString& id, bool pin) {
        if (isOpen()) setPinned(id, pin);
    });

    rebuildList();
}

bool NotesController::isOpen() const {
    return !shown_.isEmpty() && session_->currentNotebookId() == shown_;
}

void NotesController::rebuildList() {
    auto& notes = PersonalNotes::instance();
    PersonalList* list = uiController_->chatPage()->personalList();
    QStandardItemModel* model = list->model();

    model->clear();
    for (const PersonalNotes::Notebook& n : notes.notebooks()) {
        auto* item = new QStandardItem(n.name);
        item->setData(n.id, PersonalList::IdRole);
        item->setData(n.count, PersonalList::CountRole);
        item->setToolTip(QString());
        model->appendRow(item);
    }
    list->setState(!notes.isOpen() && notes.lockedElsewhere());
    list->setCurrent(shown_);

    // The notebook on screen went (deleted, or the notes locked): nothing is shown in its place.
    if (!shown_.isEmpty() && !notes.notebook(shown_)) {
        uiController_->getMessageModel()->clear();
        uiController_->chatPage()->channelBar()->clear();
        ui_->inputMessage->setEnabled(false);
        ui_->inputMessage->setPlaceholderText(QCoreApplication::translate("AppController", "placeholder.messageInputNoChannel.text"));
        session_->setCurrentNotebookId(QString());
        left();
        return;
    }
    if (!shown_.isEmpty()) refreshBar();
}

void NotesController::open(const QString& notebookId) {
    const PersonalNotes::Notebook* notebook = PersonalNotes::instance().notebook(notebookId);
    if (!notebook) return;

    auto* delegate = static_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate());
    delegate->setNotesContext(true);
    delegate->setNotesForwardable(session_->user().userId() != 0);
    delegate->setNotesCalendarable(PersonalCalendar::instance().isOpen());

    ChatPage* page = uiController_->chatPage();
    ui_->listMessages->setChannelName(QString());
    page->clearComposerNotice();
    page->showMessages();

    // Neither a channel nor a conversation is the open one: their lists show none chosen.
    {
        const QSignalBlocker hold(ui_->channelTree->selectionModel());
        ui_->channelTree->selectionModel()->clearCurrentIndex();
    }
    ui_->channelTree->clearSelection();
    ui_->channelTree->viewport()->update();
    {
        const QSignalBlocker hold(ui_->dmConversationsView->selectionModel());
        ui_->dmConversationsView->selectionModel()->clearCurrentIndex();
    }
    ui_->dmConversationsView->clearSelection();

    session_->setCurrentChannelId(0);
    session_->setCurrentDmPeerId(QString());
    shown_ = notebookId;
    session_->setCurrentNotebookId(notebookId);
    messageController_->setCurrentChannelId(QString());

    ui_->inputMessage->setEnabled(true);
    ui_->inputMessage->setPlaceholderText(text("label.writeNote").arg(notebook->name));
    // Pictures and files, kept on this device; no GIFs or stickers, which would be fetched from elsewhere.
    if (auto* edit = qobject_cast<DynQTextEdit*>(ui_->inputMessage)) {
        edit->setAttachmentsEnabled(true);
        edit->setGifEnabled(false);
        edit->setCapLine(QString());
    }

    page->personalList()->setCurrent(notebookId);
    panel_->clearSearch();
    page->setSidePanel(panel_);

    reload();
    refreshBar();
    refreshPanel();
}

void NotesController::left() {
    shown_.clear();
    uiController_->chatPage()->personalList()->setCurrent(QString());
    if (uiController_->chatPage()->sidePanel() == panel_) uiController_->chatPage()->setSidePanel(nullptr);
    static_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setNotesContext(false);
    if (auto* edit = qobject_cast<DynQTextEdit*>(ui_->inputMessage)) edit->setGifEnabled(true);
}

Message NotesController::toMessage(const DmHistoryStore::MessageRecord& note) const {
    Message msg(session_->user().username(), note.plaintext, QDateTime::fromMSecsSinceEpoch(note.timestampMs));
    msg.setId(note.id);
    msg.setUserId(session_->user().userId());
    if (note.edited) msg.setEdited(true);
    if (note.pinnedAtMs != 0) msg.setPinned(QDateTime::fromMSecsSinceEpoch(note.pinnedAtMs), session_->user().userId());

    // Saved from a message: its box says where from, and leads back while on that server.
    if (!note.source.isEmpty()) {
        QJsonObject saved = note.source;
        saved.insert("saved", true);
        saved.insert("dm", note.source.value("dm").toBool());
        saved.insert("name", note.source.value("author").toString());
        if (!saved.value("dm").toBool()) saved.insert("channelId", note.source.value("placeId").toString());
        msg.setForward(saved);
    }
    return msg;
}

void NotesController::reload() {
    UiMessageModel* messages = uiController_->getMessageModel();
    messages->clear();
    messages->setRepliesResolveLocally(true);

    // The newest, as a channel opens on them; what is older is reached by search or a pin.
    const QVector<DmHistoryStore::MessageRecord> all = PersonalNotes::instance().notes(shown_);
    for (const auto& note : all) markFiles(note.plaintext);
    const qsizetype first = std::max<qsizetype>(0, all.size() - MessageController::kMaxLoadedRows);
    QList<Message> shown;
    shown.reserve(all.size() - first);
    for (qsizetype i = first; i < all.size(); ++i) shown.append(toMessage(all.at(i)));
    messages->setMessages(shown);
}

void NotesController::refreshBar() {
    const PersonalNotes::Notebook* notebook = PersonalNotes::instance().notebook(shown_);
    if (!notebook) return;
    uiController_->chatPage()->channelBar()->setNotebook(
        notebook->name, notebook->count == 1 ? text("label.oneNote") : text("label.manyNotes").arg(notebook->count));
}

void NotesController::refreshPanel() {
    const PersonalNotes::Notebook* notebook = PersonalNotes::instance().notebook(shown_);
    if (!notebook) return;

    // The pinned ones, the last pinned first: the newest hundred, each read for its words on every change.
    constexpr qsizetype kMostPinnedShown = 100;
    QVector<DmHistoryStore::MessageRecord> all = PersonalNotes::instance().notes(shown_);
    std::stable_sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.pinnedAtMs > b.pinnedAtMs; });
    QVector<NotebookPanel::Row> pinned;
    for (const auto& note : all) {
        if (note.pinnedAtMs == 0 || pinned.size() >= kMostPinnedShown) break;
        pinned.append({ note.id, preview(note.plaintext), QDateTime::fromMSecsSinceEpoch(note.timestampMs) });
    }
    panel_->setNotebook(notebook->name, pinned);
    if (!panel_->query().isEmpty()) search(panel_->query());
}

void NotesController::search(const QString& query) {
    if (query.isEmpty()) {
        panel_->setFound({});
        return;
    }

    // Every note of the notebook, newest first: the words as typed, any case.
    const QVector<DmHistoryStore::MessageRecord> all = PersonalNotes::instance().notes(shown_);
    QVector<NotebookPanel::Row> found;
    for (qsizetype i = all.size() - 1; i >= 0 && found.size() < kMostFound; --i) {
        const auto& note = all.at(i);
        // Its words and the names of its pictures and files, never its tokens' ids and keys.
        const QString shown = preview(note.plaintext);
        QString searched = utils::MessageMarkup::body(note.plaintext);
        if (searched != shown) searched += QLatin1Char('\n') + shown;
        for (const auto& a : utils::MessageMarkup::attachments(note.plaintext)) searched += QLatin1Char('\n') + a.name;
        for (const auto& f : utils::MessageMarkup::files(note.plaintext)) searched += QLatin1Char('\n') + f.name;
        if (searched.contains(query, Qt::CaseInsensitive))
            found.append({ note.id, shown, QDateTime::fromMSecsSinceEpoch(note.timestampMs) });
    }
    panel_->setFound(found);
}

void NotesController::showNote(const QString& noteId) {
    UiMessageModel* messages = uiController_->getMessageModel();
    int row = messages->rowForMessageId(noteId);

    // Older than what is shown: shown from a little above it.
    if (row < 0) {
        const QVector<DmHistoryStore::MessageRecord> all = PersonalNotes::instance().notes(shown_);
        qsizetype at = -1;
        for (qsizetype i = 0; i < all.size(); ++i)
            if (all.at(i).id == noteId) { at = i; break; }
        if (at < 0) return;
        const qsizetype first = std::max<qsizetype>(0, at - kAboveJumped);
        const qsizetype last = std::min<qsizetype>(all.size(), first + MessageController::kMaxLoadedRows);
        QList<Message> shown;
        for (qsizetype i = first; i < last; ++i) shown.append(toMessage(all.at(i)));
        messages->setMessages(shown);
        row = messages->rowForMessageId(noteId);
        if (row < 0) return;
    }

    const QModelIndex index = messages->index(row);
    ui_->listMessages->scrollTo(index, QAbstractItemView::PositionAtCenter);
    static_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setFlashedMessageId(noteId);
    ui_->listMessages->viewport()->update();
    flash_->start(1600);
}

bool NotesController::addNote(const QString& note) {
    if (!isOpen()) return false;
    DmHistoryStore::MessageRecord added;
    const PersonalNotes::Result result = PersonalNotes::instance().addNote(shown_, note, &added);
    if (result != PersonalNotes::Result::Ok) {
        refused(int(result));
        return false;
    }
    uiController_->getMessageModel()->addMessage(toMessage(added));
    return true;
}

void NotesController::editNote(const QString& noteId, const QString& note) {
    if (!isOpen()) return;
    const PersonalNotes::Result result = PersonalNotes::instance().editNote(shown_, noteId, note);
    if (result != PersonalNotes::Result::Ok) {
        refused(int(result));
        return;
    }
    // As the notebook keeps it: its trailing spaces cut.
    QString kept = note;
    while (!kept.isEmpty() && kept.back().isSpace()) kept.chop(1);
    uiController_->getMessageModel()->editMessage(noteId, kept);
}

void NotesController::deleteNote(const QString& noteId, bool confirm) {
    if (!isOpen()) return;
    const QString notebook = shown_;
    auto drop = [this, notebook, noteId] {
        if (shown_ != notebook) return;
        QString text;
        for (const auto& note : PersonalNotes::instance().notes(notebook))
            if (note.id == noteId) text = note.plaintext;
        if (PersonalNotes::instance().deleteNote(notebook, noteId) != PersonalNotes::Result::Ok) return;
        dropFiles(text);
        uiController_->getMessageModel()->deleteMessage(noteId);
    };
    if (!confirm) {
        drop();
        return;
    }
    synapsys::ui::askToConfirm(uiController_->chatPage(), text("messageBox.deleteNote.title"), text("messageBox.deleteNote.body"), drop);
}

void NotesController::setPinned(const QString& noteId, bool pinned) {
    if (!isOpen()) return;
    if (PersonalNotes::instance().setPinned(shown_, noteId, pinned) != PersonalNotes::Result::Ok) return;
    uiController_->getMessageModel()->setPinned(noteId, pinned ? QDateTime::currentDateTime() : QDateTime(),
                                                pinned ? session_->user().userId() : 0);
}

void NotesController::createNotebook() {
    ChatPage* page = uiController_->chatPage();
    synapsys::ui::askForText(page, text("dialog.newNotebook.title"), text("label.notebookName"), QString(), [this](const QString& name) {
        QString id;
        const PersonalNotes::Result result = PersonalNotes::instance().createNotebook(name, &id);
        if (result != PersonalNotes::Result::Ok) {
            refused(int(result));
            return;
        }
        open(id);
    });
}

void NotesController::renameNotebook(const QString& notebookId) {
    const PersonalNotes::Notebook* notebook = PersonalNotes::instance().notebook(notebookId);
    if (!notebook) return;
    synapsys::ui::askForText(uiController_->chatPage(), text("dialog.renameNotebook.title"), text("label.notebookName"), notebook->name,
                             [this, notebookId](const QString& name) {
        const PersonalNotes::Result result = PersonalNotes::instance().renameNotebook(notebookId, name);
        if (result != PersonalNotes::Result::Ok) {
            refused(int(result));
            return;
        }
        if (notebookId == shown_) {
            ui_->inputMessage->setPlaceholderText(text("label.writeNote").arg(PersonalNotes::instance().notebook(notebookId)->name));
            refreshPanel();
        }
    });
}

void NotesController::deleteNotebook(const QString& notebookId) {
    const PersonalNotes::Notebook* notebook = PersonalNotes::instance().notebook(notebookId);
    if (!notebook) return;
    synapsys::ui::askToConfirm(uiController_->chatPage(), text("messageBox.deleteNotebook.title"),
                               text("messageBox.deleteNotebook.body").arg(notebook->name, QString::number(notebook->count)), [notebookId] {
        const auto notes = PersonalNotes::instance().notes(notebookId);
        if (PersonalNotes::instance().deleteNotebook(notebookId) != PersonalNotes::Result::Ok) return;
        for (const auto& note : notes) dropFiles(note.plaintext);
    });
}

void NotesController::setSources(SavedController* saved, std::function<Server()> server) {
    saved_ = saved;
    server_ = std::move(server);
}

void NotesController::openAt(const QString& notebookId, const QString& noteId) {
    if (!PersonalNotes::instance().notebook(notebookId)) return;
    uiController_->chatPage()->sidebarSwitch()->setPage(SidebarSwitch::Page::Personal);
    open(notebookId);
    if (!noteId.isEmpty()) showNote(noteId);
}

QString NotesController::thumbnail(const QString& base64) {
    // Big enough for a badge drawn at three times its size.
    constexpr int kThumbnailEdge = 64;
    if (base64.isEmpty() || base64.size() > synapsys::utils::AvatarStore::kMaxEntryBase64) return {};

    // A server's picture or a member's: read as any untrusted avatar is (PNG or GIF only, its edge bounded),
    // then made small. Never from a size the picture claims for itself.
    QImage image = AvatarCache::decodeUntrusted(QByteArray::fromBase64(base64.toLatin1()));
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) return {};
    image = image.scaled(kThumbnailEdge, kThumbnailEdge, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    image = image.copy((image.width() - kThumbnailEdge) / 2, (image.height() - kThumbnailEdge) / 2, kThumbnailEdge, kThumbnailEdge);

    QByteArray png;
    QBuffer out(&png);
    out.open(QIODevice::WriteOnly);
    if (!image.save(&out, "PNG")) return {};
    const QString encoded = QString::fromLatin1(png.toBase64());
    return encoded.size() <= PersonalNotes::kMaxSourcePictureChars ? encoded : QString();
}

void NotesController::refreshForwardable() {
    static_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setNotesForwardable(session_->user().userId() != 0);
    ui_->listMessages->viewport()->update();
}

void NotesController::showAddMenu(const QPoint& at) {
    if (!PersonalNotes::instance().isOpen()) return;
    synapsys::ui::Menu menu(uiController_->chatPage());
    menu.addAction(synapsys::ui::menuIcon(u"plus"), text("action.newNotebook"), this, &NotesController::createNotebook);
    menu.addAction(synapsys::ui::menuIcon(u"upload"), text("action.importNotebook"), this, [this] { importInto(QString()); });
    menu.exec(at);
}

void NotesController::showNotebookMenu(const QString& notebookId, const QPoint& at) {
    if (!PersonalNotes::instance().notebook(notebookId)) return;
    synapsys::ui::Menu menu(uiController_->chatPage());
    menu.addAction(synapsys::ui::menuIcon(u"edit"), text("action.renameNotebook"), this, [this, notebookId] { renameNotebook(notebookId); });
    menu.addAction(synapsys::ui::menuIcon(u"download"), text("action.exportNotebook"), this, [this, notebookId] { exportNotebook(notebookId); });
    menu.addAction(synapsys::ui::menuIcon(u"upload"), text("action.importIntoNotebook"), this, [this, notebookId] { importInto(notebookId); });
    menu.addSeparator();
    synapsys::ui::Menu::markDanger(menu.addAction(text("action.deleteNotebook"), this, [this, notebookId] { deleteNotebook(notebookId); }), u"del");
    menu.exec(at);
}

void NotesController::saveMessage(const QModelIndex& index, const QString& notebookId) {
    network::SavedMessages::Entry entry;
    if (!saved_ || !saved_->describe(index, &entry)) return;
    const auto* model = qobject_cast<const UiMessageModel*>(index.model());
    if (!model) return;

    // The words as typed: people, channels and roles by name, for they are on no server here.
    const QString content = model->messages().at(index.row()).content();
    const QString words = utils::MessageMarkup::decodeMentions(model::forward::parts(content).body,
        [model](quint64 id) { return model->nameForUserId(id); },
        [model](quint64 id) { return model->nameForChannelId(id); },
        [model](quint64 id) { return model->nameForRoleId(id); });

    const Server server = server_ ? server_() : Server();
    QJsonObject source{
        { "server", server.name }, { "serverId", server.id },
        { "place", entry.dm ? QStringLiteral("@") + entry.where : entry.where }, { "placeId", entry.placeId },
        { "messageId", entry.messageId }, { "authorId", entry.authorId }, { "author", entry.author },
        { "sentMs", QString::number(entry.sentMs) }, { "dm", entry.dm } };
    // Who wrote it and where, as pictures small and still: shown wherever the note is read, on any server or none.
    if (const QString avatar = thumbnail(index.data(UiMessageModel::ProfilePictureRole).toString()); !avatar.isEmpty())
        source.insert("avatar", avatar);
    if (const QString icon = thumbnail(server.icon); !icon.isEmpty()) source.insert("serverIcon", icon);
    const QString kept = fitted(words);
    const bool dm = entry.dm;

    if (!notebookId.isEmpty()) {
        startSave(notebookId, kept, source, dm, content);
        return;
    }
    // Into a new one, named first.
    synapsys::ui::askForText(uiController_->chatPage(), text("dialog.newNotebook.title"), text("label.notebookName"), QString(),
                             [this, kept, source, dm, content](const QString& name) {
        QString id;
        const PersonalNotes::Result result = PersonalNotes::instance().createNotebook(name, &id);
        if (result != PersonalNotes::Result::Ok) {
            refused(int(result));
            return;
        }
        startSave(id, kept, source, dm, content);
    });
}

void NotesController::startSave(const QString& notebookId, const QString& words, const QJsonObject& source, bool dm,
                                const QString& content) {
    PendingSave save;
    save.notebookId = notebookId;
    save.words = words;
    save.source = source;
    save.dm = dm;
    save.pictures = utils::MessageMarkup::attachments(content);
    save.files = utils::MessageMarkup::files(content);
    if (save.pictures.isEmpty() && save.files.isEmpty()) {
        saveInto(notebookId, words, source);
        return;
    }

    // Within what the notes may take on the device, all of it or none.
    qint64 bytes = 0;
    for (const auto& a : std::as_const(save.pictures)) bytes += a.bytes;
    for (const auto& f : std::as_const(save.files)) bytes += f.bytes;
    if (utils::notefiles::usedBytes() + bytes > utils::notefiles::kMaxBytes) {
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, text("messageBox.notesRefused.title"),
                                 text("messageBox.noteFilesFull.body"));
        return;
    }

    const int id = ++nextSave_;
    saves_.insert(id, save);
    QTimer::singleShot(kSaveWaitMs, this, [this, id] { if (saves_.contains(id)) finishSave(id); });
    gatherSave(id);
}

void NotesController::gatherSave(int saveId) {
    auto it = saves_.find(saveId);
    if (it == saves_.end()) return;
    PendingSave& save = *it;
    save.waiting.clear();

    // Each picture, opened here, sealed again into the notes under a key of its own.
    auto& images = utils::AttachmentImages::instance();
    for (const auto& a : std::as_const(save.pictures)) {
        if (save.keptPictures.contains(a.id) || save.missing.contains(a.id)) continue;
        if (images.hasFailed(a)) {
            save.missing.insert(a.id);
            continue;
        }
        const QByteArray plain = images.fileFor(a);
        if (plain.isEmpty()) {
            save.waiting.insert(a.id);
            continue;
        }
        utils::MessageMarkup::Attachment kept;
        if (utils::notefiles::keepImage(plain, a, &kept)) save.keptPictures.insert(a.id, kept);
        else save.missing.insert(a.id);
    }

    // Each file, fetched first if it is not here, then read through its key and sealed again.
    auto& files = utils::AttachmentFiles::instance();
    for (const auto& f : std::as_const(save.files)) {
        if (save.keptFiles.contains(f.id) || save.missing.contains(f.id) || save.sealing.contains(f.id)) continue;
        const utils::AttachmentFiles::Status status = files.statusFor(f, save.dm);
        if (status.state == utils::AttachmentFiles::State::Failed) {
            save.missing.insert(f.id);
            continue;
        }
        if (status.state != utils::AttachmentFiles::State::Ready) {
            if (status.state == utils::AttachmentFiles::State::Remote) files.fetch(f, save.dm);
            save.waiting.insert(f.id);
            continue;
        }

        QIODevice* reader = files.openReader(f, save.dm, nullptr);
        if (!reader) {
            save.missing.insert(f.id);
            continue;
        }
        save.sealing.insert(f.id);
        auto* watcher = new QFutureWatcher<utils::MessageMarkup::FileAttachment>(this);
        connect(watcher, &QFutureWatcher<utils::MessageMarkup::FileAttachment>::finished, this, [this, watcher, reader, saveId, f] {
            const utils::MessageMarkup::FileAttachment kept = watcher->result();
            watcher->deleteLater();
            delete reader;
            auto job = saves_.find(saveId);
            if (job == saves_.end()) {
                if (!kept.id.isEmpty()) QFile::remove(utils::notefiles::pathOf(kept.id));
                return;
            }
            job->sealing.remove(f.id);
            if (kept.id.isEmpty()) job->missing.insert(f.id);
            else job->keptFiles.insert(f.id, kept);
            gatherSave(saveId);
        });
        // The reader is only read there, and deleted back here once it is done.
        watcher->setFuture(QtConcurrent::run([reader, f]() {
            utils::MessageMarkup::FileAttachment kept;
            if (reader->isOpen() || reader->open(QIODevice::ReadOnly)) {
                if (!utils::notefiles::keepFile(*reader, f.bytes, f, &kept)) kept = {};
            }
            return kept;
        }));
    }

    if (save.waiting.isEmpty() && save.sealing.isEmpty()) finishSave(saveId);
}

void NotesController::finishSave(int saveId) {
    const PendingSave save = saves_.take(saveId);

    // In the source's order; a video's poster and a sound's cover under their new ids.
    QVector<utils::MessageMarkup::Attachment> pictures;
    for (const auto& a : save.pictures)
        if (save.keptPictures.contains(a.id)) pictures.append(save.keptPictures.value(a.id));
    QVector<utils::MessageMarkup::FileAttachment> files;
    for (const auto& f : save.files) {
        if (!save.keptFiles.contains(f.id)) continue;
        utils::MessageMarkup::FileAttachment kept = save.keptFiles.value(f.id);
        kept.posterId = save.keptPictures.value(f.posterId).id;
        files.append(kept);
    }
    const int left = static_cast<int>(save.pictures.size() + save.files.size() - pictures.size() - files.size());
    const QString note = utils::MessageMarkup::withAttachments(pictures, utils::MessageMarkup::withFiles(files, save.words));
    if (pictures.isEmpty() && files.isEmpty() && save.words.trimmed().isEmpty()) {
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, text("messageBox.notesRefused.title"),
                                 text("messageBox.noteFilesMissing.body"));
        return;
    }
    // Not kept after all: what was sealed for it goes too, or it would fill the notes' room unseen.
    if (!saveInto(save.notebookId, note, save.source)) {
        dropKept(save);
        return;
    }
    if (left > 0)
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Information, text("messageBox.savedWithout.title"),
                                 text("messageBox.savedWithout.body").arg(left));
}

bool NotesController::saveInto(const QString& notebookId, const QString& note, const QJsonObject& source) {
    DmHistoryStore::MessageRecord added;
    const PersonalNotes::Result result = PersonalNotes::instance().addNote(notebookId, note, &added, source);
    if (result == PersonalNotes::Result::Empty) {
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Information, text("messageBox.notesRefused.title"),
                                 text("messageBox.nothingToSave.body"));
        return false;
    }
    if (result != PersonalNotes::Result::Ok) {
        refused(int(result));
        return false;
    }
    markFiles(added.plaintext);
    if (isOpen() && shown_ == notebookId) uiController_->getMessageModel()->addMessage(toMessage(added));
    return true;
}

void NotesController::dropKept(const PendingSave& save) {
    for (const auto& kept : save.keptPictures) QFile::remove(utils::notefiles::pathOf(kept.id));
    for (const auto& kept : save.keptFiles) QFile::remove(utils::notefiles::pathOf(kept.id));
}

void NotesController::moveNote(const QString& noteId, const QString& notebookId) {
    if (!isOpen()) return;
    const PersonalNotes::Result result = PersonalNotes::instance().moveNote(shown_, noteId, notebookId);
    if (result != PersonalNotes::Result::Ok) {
        refused(int(result));
        return;
    }
    uiController_->getMessageModel()->deleteMessage(noteId);
    refreshPanel();
}

void NotesController::exportNotebook(const QString& notebookId) {
    const PersonalNotes::Notebook* notebook = PersonalNotes::instance().notebook(notebookId);
    if (!notebook) return;
    const QString parent = QFileDialog::getExistingDirectory(uiController_->chatPage()->window(), text("dialog.exportNotebook.title"));
    if (!parent.isEmpty()) exportNotebookTo(notebookId, parent);
}

void NotesController::exportNotebookTo(const QString& notebookId, const QString& parent) {
    const PersonalNotes::Notebook* notebook = PersonalNotes::instance().notebook(notebookId);
    if (!notebook) return;
    const QString name = notebook->name;

    // A folder of its own, named after it, beside whatever is there already.
    const QString base = utils::MessageMarkup::safeFileName(name, 48);
    QString folder = QDir(parent).filePath(base.isEmpty() ? QStringLiteral("notebook") : base);
    for (int n = 2; QFileInfo::exists(folder) && n < 1000; ++n)
        folder = QDir(parent).filePath(QStringLiteral("%1 (%2)").arg(base.isEmpty() ? QStringLiteral("notebook") : base, QString::number(n)));

    // Each note's words, a saved one under the line saying where from, then its pictures and files as links.
    struct Out { bool image = false; utils::MessageMarkup::Attachment picture; utils::MessageMarkup::FileAttachment file; QString path; };
    QVector<Out> outs;
    QSet<QString> taken;
    const auto placeFor = [&taken](const QString& name) {
        const QString safe = utils::MessageMarkup::safeFileName(name, 64);
        const QFileInfo info(safe.isEmpty() ? QStringLiteral("file") : safe);
        QString candidate = info.fileName();
        for (int n = 2; taken.contains(candidate.toLower()); ++n)
            candidate = info.suffix().isEmpty() ? QStringLiteral("%1 (%2)").arg(info.completeBaseName(), QString::number(n))
                                                : QStringLiteral("%1 (%2).%3").arg(info.completeBaseName(), QString::number(n), info.suffix());
        taken.insert(candidate.toLower());
        return QStringLiteral("files/") + candidate;
    };

    QVector<utils::notebookmd::Note> notes;
    for (const auto& record : PersonalNotes::instance().notes(notebookId)) {
        if (!record.event.isEmpty()) continue;
        utils::notebookmd::Note note;
        note.text = utils::MessageMarkup::body(record.plaintext);
        note.timestampMs = record.timestampMs;
        note.pinned = record.pinnedAtMs != 0;
        note.source = record.source;
        if (!record.source.isEmpty()) {
            const QString place = record.source.value("place").toString();
            const QString server = record.source.value("server").toString();
            const qint64 sent = record.source.value("sentMs").toString().toLongLong();
            QStringList parts{ server.isEmpty() ? text("label.savedFrom").arg(place) : text("label.savedFromOn").arg(place, server) };
            if (const QString author = record.source.value("author").toString(); !author.isEmpty()) parts << author;
            if (sent > 0) parts << DateTimeFormat::instance().messageTimestamp(QDateTime::fromMSecsSinceEpoch(sent).toLocalTime());
            note.quote = parts.join(QStringLiteral(" · "));
        }

        // A video's poster and a sound's cover go with them, not as pictures of their own.
        const auto files = utils::MessageMarkup::files(record.plaintext);
        QSet<QString> posters;
        for (const auto& f : files) if (!f.posterId.isEmpty()) posters.insert(f.posterId);
        for (const auto& a : utils::MessageMarkup::attachments(record.plaintext)) {
            if (posters.contains(a.id)) continue;
            Out out{ true, a, {}, placeFor(a.name.isEmpty() ? QStringLiteral("picture.") + a.type : a.name) };
            note.files.append({ a.name.isEmpty() ? QFileInfo(out.path).fileName() : a.name, out.path, true });
            outs.append(out);
        }
        for (const auto& f : files) {
            Out out{ false, {}, f, placeFor(f.name) };
            note.files.append({ f.name.isEmpty() ? QFileInfo(out.path).fileName() : f.name, out.path, false });
            outs.append(out);
        }
        notes.append(note);
    }
    const QString markdown = utils::notebookmd::write(name, notes);

    // Written off the window's thread: the files may be large.
    auto* watcher = new QFutureWatcher<int>(this);
    connect(watcher, &QFutureWatcher<int>::finished, this, [this, watcher, folder] {
        const int failed = watcher->result();
        watcher->deleteLater();
        const bool ok = failed == 0;
        synapsys::ui::showNotice(uiController_->chatPage(), ok ? QMessageBox::Information : QMessageBox::Warning,
                                 text(ok ? "messageBox.notebookExported.title" : "messageBox.notebookNotExported.title"),
                                 ok ? text("messageBox.notebookExported.body").arg(QDir::toNativeSeparators(folder))
                                    : failed < 0 ? text("messageBox.notebookNotExported.body")
                                                 : text("messageBox.exportedWithout.body").arg(QDir::toNativeSeparators(folder), QString::number(failed)));
    });
    watcher->setFuture(QtConcurrent::run([folder, markdown, outs]() {
        // -1: nothing written; else how many of its pictures and files could not be.
        if (!QDir().mkpath(folder)) return -1;
        QSaveFile file(QDir(folder).filePath(kNotebookFile));
        if (!file.open(QIODevice::WriteOnly) || file.write(markdown.toUtf8()) < 0 || !file.commit()) return -1;
        if (!outs.isEmpty() && !QDir().mkpath(QDir(folder).filePath(QStringLiteral("files")))) return static_cast<int>(outs.size());
        int failed = 0;
        for (const Out& out : outs) {
            const QString path = QDir(folder).filePath(out.path);
            const bool written = out.image ? utils::notefiles::writeImage(out.picture, path) : utils::notefiles::writeFile(out.file, path);
            if (!written) ++failed;
        }
        return failed;
    }));
}

void NotesController::importInto(const QString& notebookId) {
    if (!PersonalNotes::instance().isOpen()) return;
    const QString path = QFileDialog::getOpenFileName(uiController_->chatPage()->window(), text("dialog.importNotebook.title"), QString(),
                                                      text("dialog.importNotebook.filter"));
    if (!path.isEmpty()) importFrom(notebookId, path);
}

void NotesController::importFrom(const QString& notebookId, const QString& path) {
    if (!PersonalNotes::instance().isOpen()) return;

    // A file within what an import reads, as plain text.
    QFile file(path);
    utils::notebookmd::Read read;
    if (QFileInfo(path).size() > utils::notebookmd::kMaxFileBytes) read.tooLarge = true;
    else if (file.open(QIODevice::ReadOnly)) read = utils::notebookmd::read(file.read(utils::notebookmd::kMaxFileBytes + 1));
    if (read.tooLarge || read.notes.isEmpty()) {
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, text("messageBox.notebookNotImported.title"),
                                 read.tooLarge ? text("messageBox.importTooLarge.body").arg(utils::notebookmd::kMaxFileBytes / (1024 * 1024))
                                               : text("messageBox.importEmpty.body"));
        return;
    }

    // Into a new notebook: named by the file's heading, else by the file or its folder.
    QString target = notebookId;
    if (target.isEmpty()) {
        QString name = read.title;
        const QFileInfo info(path);
        if (name.isEmpty()) name = info.fileName() == kNotebookFile ? info.dir().dirName() : info.completeBaseName();
        name = synapsys::text::leftCodePoints(name, PersonalNotes::kMaxNameChars);
        PersonalNotes::Result made = PersonalNotes::instance().createNotebook(name, &target);
        if (made == PersonalNotes::Result::NameInvalid) made = PersonalNotes::instance().createNotebook(text("label.importedNotebook"), &target);
        if (made != PersonalNotes::Result::Ok) {
            refused(int(made));
            return;
        }
    }

    // Their pictures and files, beside the file, sealed into the notes off the window's thread.
    struct Brought { QVector<utils::MessageMarkup::Attachment> pictures; QVector<utils::MessageMarkup::FileAttachment> files; int failed = 0; };
    const QString folder = QFileInfo(path).absolutePath();
    const QVector<utils::notebookmd::Note> notes = read.notes;
    const int skippedInFile = read.skipped;
    auto* watcher = new QFutureWatcher<QVector<Brought>>(this);
    connect(watcher, &QFutureWatcher<QVector<Brought>>::finished, this, [this, watcher, target, notes, skippedInFile] {
        const QVector<Brought> brought = watcher->result();
        watcher->deleteLater();

        QVector<PersonalNotes::Incoming> incoming;
        incoming.reserve(notes.size());
        int filesFailed = 0;
        for (qsizetype i = 0; i < notes.size(); ++i) {
            const Brought& b = brought.value(i);
            filesFailed += b.failed;
            const QString note = utils::MessageMarkup::withAttachments(b.pictures, utils::MessageMarkup::withFiles(b.files, escapeTokens(notes.at(i).text)));
            markFiles(note);
            incoming.append({ note, notes.at(i).timestampMs, notes.at(i).pinned, notes.at(i).source });
        }
        int kept = 0;
        PersonalNotes::instance().importNotes(target, incoming, &kept);

        // What did not go in takes its files with it.
        const auto all = PersonalNotes::instance().notes(target);
        QSet<QString> inNotes;
        for (const auto& note : all) for (const QString& id : utils::notefiles::idsIn(note.plaintext)) inNotes.insert(id);
        for (const auto& in : std::as_const(incoming))
            for (const QString& id : utils::notefiles::idsIn(in.text))
                if (!inNotes.contains(id)) QFile::remove(utils::notefiles::pathOf(id));

        const int skipped = skippedInFile + static_cast<int>(incoming.size()) - kept;
        open(target);
        QString said = text("messageBox.notebookImported.body").arg(kept).arg(skipped);
        if (filesFailed > 0) said += QLatin1Char(' ') + text("messageBox.importFilesFailed.body").arg(filesFailed);
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Information, text("messageBox.notebookImported.title"), said);
    });
    watcher->setFuture(QtConcurrent::run([folder, notes]() {
        QVector<Brought> out(notes.size());
        qint64 used = utils::notefiles::usedBytes();
        for (qsizetype i = 0; i < notes.size(); ++i) {
            for (const auto& link : notes.at(i).files) {
                const QFileInfo info(QDir(folder).filePath(link.path));
                // Only a file beside the notebook, under its folder, within what a note's file and the notes may be.
                const bool inside = info.canonicalFilePath().startsWith(QDir(folder).canonicalPath() + QLatin1Char('/'));
                if (!inside || !info.isFile() || info.size() > kMaxImportedFileBytes || used + info.size() > utils::notefiles::kMaxBytes) {
                    ++out[i].failed;
                    continue;
                }
                QFile file(info.absoluteFilePath());
                if (!file.open(QIODevice::ReadOnly)) {
                    ++out[i].failed;
                    continue;
                }

                // A picture as a picture, when it reads as one; anything else as a file.
                const QString name = utils::MessageMarkup::safeFileName(link.name.isEmpty() ? info.fileName() : link.name, 120);
                const QString type = utils::ImagePrep::sniff(file.peek(64));
                if (link.image && !type.isEmpty() && info.size() <= utils::ImagePrep::kMaxSourceBytes) {
                    const QByteArray bytes = file.readAll();
                    QImageReader reader(QDir(folder).filePath(link.path));
                    const QSize size = reader.size();
                    utils::MessageMarkup::Attachment like;
                    like.type = type;
                    like.width = std::clamp(size.width(), 1, 99999);
                    like.height = std::clamp(size.height(), 1, 99999);
                    like.name = name;
                    utils::MessageMarkup::Attachment kept;
                    if (size.isValid() && utils::notefiles::keepImage(bytes, like, &kept)) {
                        out[i].pictures.append(kept);
                        used += info.size();
                        continue;
                    }
                    file.seek(0);
                }
                utils::MessageMarkup::FileAttachment like;
                like.name = name;
                utils::MessageMarkup::FileAttachment kept;
                if (utils::notefiles::keepFile(file, info.size(), like, &kept)) {
                    out[i].files.append(kept);
                    used += info.size();
                } else {
                    ++out[i].failed;
                }
            }
        }
        return out;
    }));
}

void NotesController::refused(int result) {
    using R = PersonalNotes::Result;
    const char* key = nullptr;
    switch (R(result)) {
        case R::TooLong:     key = "messageBox.noteTooLong.body"; break;
        case R::Full:        key = "messageBox.notebookFull.body"; break;
        case R::TooMany:     key = "messageBox.tooManyNotebooks.body"; break;
        case R::NameInvalid: key = "messageBox.notebookNameInvalid.body"; break;
        case R::Locked:      key = "messageBox.notesLocked.body"; break;
        case R::Unreadable:  key = "messageBox.notebookUnreadable.body"; break;
        default:             return;
    }
    synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, text("messageBox.notesRefused.title"), text(key));
}

}
