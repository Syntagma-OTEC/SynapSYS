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
#include "src/network/PersonalNotes.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/components/elements/Notes/NotebookPanel.h"
#include "src/ui/components/elements/Sidebar/PersonalList.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/Menu.h"
#include "src/utils/DateTimeFormat.h"
#include "src/utils/MessageMarkup.h"
#include "src/utils/NotebookMarkdown.h"
#include "src/utils/TextSanitize.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardItemModel>
#include <QTimer>

#include <algorithm>

using synapsys::model::Message;
using synapsys::network::DmHistoryStore;
using synapsys::network::PersonalNotes;

namespace synapsys::controller {

namespace {

    /** @brief Most notes a search lists; the newest first. */
    constexpr int kMostFound = 50;

    /** @brief How many notes above one jumped to are shown with it. */
    constexpr int kAboveJumped = 50;

    /** @brief What a notebook's file is called in the folder it is exported to. */
    const QString kNotebookFile = QStringLiteral("notebook.md");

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
        PersonalNotes::instance().lock();
        refreshForwardable();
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
    // Words only, for now: nothing is uploaded from a notebook.
    if (auto* edit = qobject_cast<DynQTextEdit*>(ui_->inputMessage)) {
        edit->setAttachmentsEnabled(false);
        edit->setGifEnabled(false);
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

    // The pinned ones, the last pinned first.
    QVector<DmHistoryStore::MessageRecord> all = PersonalNotes::instance().notes(shown_);
    std::stable_sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.pinnedAtMs > b.pinnedAtMs; });
    QVector<NotebookPanel::Row> pinned;
    for (const auto& note : all) {
        if (note.pinnedAtMs == 0) break;
        pinned.append({ note.id, note.plaintext, QDateTime::fromMSecsSinceEpoch(note.timestampMs) });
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
        if (note.plaintext.contains(query, Qt::CaseInsensitive))
            found.append({ note.id, note.plaintext, QDateTime::fromMSecsSinceEpoch(note.timestampMs) });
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
        if (PersonalNotes::instance().deleteNote(notebook, noteId) == PersonalNotes::Result::Ok)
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
                               text("messageBox.deleteNotebook.body").arg(notebook->name).arg(notebook->count), [notebookId] {
        PersonalNotes::instance().deleteNotebook(notebookId);
    });
}

void NotesController::setSources(SavedController* saved, std::function<QPair<QString, QString>()> server) {
    saved_ = saved;
    server_ = std::move(server);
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

    const QPair<QString, QString> server = server_ ? server_() : QPair<QString, QString>();
    const QJsonObject source{
        { "server", server.second }, { "serverId", server.first },
        { "place", entry.dm ? QStringLiteral("@") + entry.where : entry.where }, { "placeId", entry.placeId },
        { "messageId", entry.messageId }, { "authorId", entry.authorId }, { "author", entry.author },
        { "sentMs", QString::number(entry.sentMs) }, { "dm", entry.dm } };
    const QString kept = fitted(words);

    if (!notebookId.isEmpty()) {
        saveInto(notebookId, kept, source);
        return;
    }
    // Into a new one, named first.
    synapsys::ui::askForText(uiController_->chatPage(), text("dialog.newNotebook.title"), text("label.notebookName"), QString(),
                             [this, kept, source](const QString& name) {
        QString id;
        const PersonalNotes::Result result = PersonalNotes::instance().createNotebook(name, &id);
        if (result != PersonalNotes::Result::Ok) {
            refused(int(result));
            return;
        }
        saveInto(id, kept, source);
    });
}

void NotesController::saveInto(const QString& notebookId, const QString& note, const QJsonObject& source) {
    DmHistoryStore::MessageRecord added;
    const PersonalNotes::Result result = PersonalNotes::instance().addNote(notebookId, note, &added, source);
    if (result == PersonalNotes::Result::Empty) {
        synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Information, text("messageBox.notesRefused.title"),
                                 text("messageBox.nothingToSave.body"));
        return;
    }
    if (result != PersonalNotes::Result::Ok) {
        refused(int(result));
        return;
    }
    if (isOpen() && shown_ == notebookId) uiController_->getMessageModel()->addMessage(toMessage(added));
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
    const QString name = notebook->name;
    const QString parent = QFileDialog::getExistingDirectory(uiController_->chatPage()->window(), text("dialog.exportNotebook.title"));
    if (parent.isEmpty()) return;

    // A folder of its own, named after it, beside whatever is there already.
    const QString base = utils::MessageMarkup::safeFileName(name, 48);
    QString folder = QDir(parent).filePath(base.isEmpty() ? QStringLiteral("notebook") : base);
    for (int n = 2; QFileInfo::exists(folder) && n < 1000; ++n)
        folder = QDir(parent).filePath(QStringLiteral("%1 (%2)").arg(base.isEmpty() ? QStringLiteral("notebook") : base).arg(n));

    // Each note as written, a saved one under the line saying where from.
    QVector<utils::notebookmd::Note> notes;
    for (const auto& record : PersonalNotes::instance().notes(notebookId)) {
        if (!record.event.isEmpty()) continue;
        utils::notebookmd::Note note;
        note.text = record.plaintext;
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
        notes.append(note);
    }

    QSaveFile file(QDir(folder).filePath(kNotebookFile));
    const bool ok = QDir().mkpath(folder) && file.open(QIODevice::WriteOnly)
                    && file.write(utils::notebookmd::write(name, notes).toUtf8()) >= 0 && file.commit();
    synapsys::ui::showNotice(uiController_->chatPage(), ok ? QMessageBox::Information : QMessageBox::Warning,
                             text(ok ? "messageBox.notebookExported.title" : "messageBox.notebookNotExported.title"),
                             ok ? text("messageBox.notebookExported.body").arg(QDir::toNativeSeparators(folder))
                                : text("messageBox.notebookNotExported.body"));
}

void NotesController::importInto(const QString& notebookId) {
    if (!PersonalNotes::instance().isOpen()) return;
    const QString path = QFileDialog::getOpenFileName(uiController_->chatPage()->window(), text("dialog.importNotebook.title"), QString(),
                                                      text("dialog.importNotebook.filter"));
    if (path.isEmpty()) return;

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

    QVector<PersonalNotes::Incoming> incoming;
    incoming.reserve(read.notes.size());
    for (const auto& note : std::as_const(read.notes)) incoming.append({ note.text, note.timestampMs, note.pinned, note.source });
    int kept = 0;
    PersonalNotes::instance().importNotes(target, incoming, &kept);
    const int skipped = read.skipped + static_cast<int>(incoming.size()) - kept;

    open(target);
    synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Information, text("messageBox.notebookImported.title"),
                             text("messageBox.notebookImported.body").arg(kept).arg(skipped));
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
        default:             return;
    }
    synapsys::ui::showNotice(uiController_->chatPage(), QMessageBox::Warning, text("messageBox.notesRefused.title"), text(key));
}

}
