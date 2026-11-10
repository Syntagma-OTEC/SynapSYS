/**
 * @file NotesController.cpp
 * @brief Implementation of NotesController.h.
 * @author SashexSRB
 */

#include "NotesController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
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
#include "ui_chatPage.h"

#include <QCoreApplication>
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
    });
    connect(session_, &session::ClientSession::cleared, this, [] { PersonalNotes::instance().lock(); });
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
    connect(list, &PersonalList::createRequested, this, &NotesController::createNotebook);
    connect(list, &PersonalList::renameRequested, this, &NotesController::renameNotebook);
    connect(list, &PersonalList::deleteRequested, this, &NotesController::deleteNotebook);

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
