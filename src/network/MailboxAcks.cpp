/**
 * @file MailboxAcks.cpp
 * @brief Tells the server which frames from its mailbox are handled, so it deletes their rows.
 * @author SashexSRB
 */
#include "MailboxAcks.h"

#include "SocketManager.h"
#include "src/store/dm/DmHistoryStore.h"
#include "src/store/dm/DmSessionStore.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>

namespace synapsys::network {

namespace {
    constexpr quint64 kControlsBit = quint64(1) << 63;
}

MailboxAcks::Mark MailboxAcks::markOf(quint32 magic, const QByteArray& body) {
    Mark mark;
    if (magic != MAGIC_DM_MESSAGE_RECEIVE && magic != MAGIC_DM_MESSAGE_EDIT_RECEIVE && magic != MAGIC_DM_REQUEST
        && magic != MAGIC_DM_MESSAGE_SENT_COPY
        && magic != MAGIC_DM_REQUEST_ACCEPT && magic != MAGIC_DM_REQUEST_REJECT && magic != MAGIC_DM_SESSION_END)
        return mark;

    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    const QString idText = obj.value("mailboxId").toString();
    const QString table = obj.value("mailbox").toString();

    // Decimal and plausible, or the frame is treated as one from no mailbox.
    static const QRegularExpression decimal(QStringLiteral("\\A[1-9][0-9]{0,17}\\z"));
    if (!decimal.match(idText).hasMatch()) return mark;
    if (table == QLatin1String("messages")) mark.table = Table::Messages;
    else if (table == QLatin1String("controls")) mark.table = Table::Controls;
    else return mark;

    mark.id = idText.toULongLong();
    return mark;
}

MailboxAcks::Mark MailboxAcks::markOf(quint64 token) {
    return { (token & kControlsBit) ? Table::Controls : Table::Messages, token & ~kControlsBit };
}

void MailboxAcks::handle(quint32 magic, const QByteArray& body, controller::MessageController& messages) {
    // A frame from the server's mailbox is told of once it is handled,
    // dropped as bad or as one seen already included; its row goes then.
    const Mark mark = markOf(magic, body);
    if (mark.id != 0 && acks_[int(mark.table)].seen.count(mark.id)) return;

    const quint64 epoch = epoch_;
    current_ = mark;
    messages.processMessage(body, magic);
    current_ = Mark();
    if (mark.id != 0 && epoch == epoch_) noteHandled(mark);
}

bool MailboxAcks::replay(quint64 token, const std::function<void()>& handle) {
    // Handled again under its own mark: a handler that holds it holds this very frame (see hold()).
    const Mark before = current_;
    const bool heldBefore = replayHeld_;
    current_ = markOf(token);
    replayHeld_ = false;
    handle();
    const bool held = replayHeld_ && token != 0;
    current_ = before;
    replayHeld_ = heldBefore;
    return held;
}

quint64 MailboxAcks::hold() {
    replayHeld_ = true;
    if (current_.id == 0) return 0;

    acks_[int(current_.table)].held.insert(current_.id);
    return current_.id | (current_.table == Table::Controls ? kControlsBit : 0);
}

void MailboxAcks::release(quint64 token) {
    if (token == 0) return;

    const Mark mark = markOf(token);
    if (acks_[int(mark.table)].held.remove(mark.id)) kick();
}

void MailboxAcks::noteHandled(const Mark& mark) {
    // Nothing was done with it: the row stays for the next sign-in. The
    // acknowledgement counts everything up to an id, so one such frame also
    // keeps the later ones from being told of.
    if (!identityOpen_) {
        blocked_ = true;
        return;
    }

    Ack& a = acks_[int(mark.table)];
    if (mark.id > a.handled) a.handled = mark.id;

    // A row held while this connection was still draining the mailbox comes
    // live and again with the next page; the copy would meet a used ratchet key.
    constexpr std::size_t kSeenIds = 4096;
    a.seen.insert(mark.id);
    if (a.seen.size() > kSeenIds) a.seen.erase(a.seen.begin());
}

quint64 MailboxAcks::level(Table table) const {
    const Ack& a = acks_[int(table)];
    quint64 level = a.handled;
    for (quint64 id : a.held)
        if (id - 1 < level) level = id - 1;
    return level;
}

void MailboxAcks::kick() {
    constexpr int kAckMs = 300;
    if (inFlight_ || !socket_.canSend() || blocked_) return;

    bool due = false;
    for (Table t : { Table::Messages, Table::Controls })
        if (level(t) > acks_[int(t)].acked) due = true;
    if (!due) return;

    // At most every kAckMs, the rest waiting for the one after it.
    const qint64 since = since_.isValid() ? since_.elapsed() : kAckMs;
    if (since >= kAckMs) {
        send();
        return;
    }

    if (!timer_) {
        timer_ = new QTimer(this);
        timer_->setSingleShot(true);
        connect(timer_, &QTimer::timeout, this, &MailboxAcks::kick);
    }
    if (!timer_->isActive()) timer_->start(int(kAckMs - since));
}

void MailboxAcks::send() {
    const quint64 messages = level(Table::Messages);
    const quint64 controls = level(Table::Controls);
    const quint64 epoch = epoch_;
    inFlight_ = true;

    // Told only once what the handled frames changed is on disk: a row the
    // server has deleted is not sent again, and a ratchet step, or a message,
    // still in memory when the app ends would be lost with it. The session
    // files go first, then the histories, each on the thread that writes them.
    DmSessionStore::whenDurable(this, [this, epoch, messages, controls](bool sessionsOk) {
        DmHistoryStore::whenDurable(this, [this, epoch, messages, controls, sessionsOk](bool historyOk) {
            // The connection it was for has gone: its rows stay, and come again at the next sign-in.
            if (epoch != epoch_) return;
            inFlight_ = false;

            // Nothing is told of what could not be written: it is handled again from the server's copy next time.
            if (!sessionsOk || !historyOk) {
                qWarning() << "Not acknowledging the mailbox: what it held could not be written";
                return;
            }

            Ack& m = acks_[int(Table::Messages)];
            Ack& c = acks_[int(Table::Controls)];
            QJsonObject ack;
            if (messages > m.acked) ack["messages"] = QString::number(messages);
            if (controls > c.acked) ack["controls"] = QString::number(controls);
            if (!ack.isEmpty() && socket_.sendRequest(MAGIC_DM_MAILBOX_ACK, ack)) {
                m.acked = std::max(m.acked, messages);
                c.acked = std::max(c.acked, controls);
                since_.restart();
            }

            // More came while this waited.
            kick();
        });
    });
}

void MailboxAcks::reset() {
    ++epoch_;
    acks_[0] = Ack();
    acks_[1] = Ack();
    current_ = Mark();
    inFlight_ = false;
    identityOpen_ = false;
    blocked_ = false;
    since_.invalidate();
    if (timer_) timer_->stop();
}

}
