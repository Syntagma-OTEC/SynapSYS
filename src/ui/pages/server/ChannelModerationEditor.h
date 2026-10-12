/**
 * @file ChannelModerationEditor.h
 * @brief A channel's slow mode and lock, in Server Settings › Channels › Overview.
 * @author SashexSRB
 */
#pragma once

#include <QPointer>
#include <QVector>
#include <QWidget>

#include <functional>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class RolePicker;

namespace synapsys::session { class ClientSession; }

/**
 * @class ChannelModerationEditor
 * @brief Edits one channel's slow mode and lock, saved on their own.
 *
 * Shown for a saved channel whose settings the user may change (Manage
 * Channels there). What it shows comes from the tree; what it saves is a
 * batch of set_slowmode and set_lock alone, which the server checks again.
 */
class ChannelModerationEditor : public QWidget {
    Q_OBJECT
public:
    /**
     * @param session The login: the tree's moderation state, the roles, and what the user may do.
     * @param parent Parent widget.
     */
    explicit ChannelModerationEditor(synapsys::session::ClientSession* session, QWidget* parent = nullptr);

    /**
     * @brief Shows a channel's settings as the tree has them, dropping edits not saved.
     * @param channelId The channel; 0 hides the editor.
     */
    void showFor(quint64 channelId);

    /** @return The channel shown, 0 for none. */
    quint64 channel() const { return channel_; }

    /** @return Whether something was changed and not saved. */
    bool dirty() const;

    /** @brief A save went out, or its answer came: buttons off while it is on its way. */
    void setBusy(bool busy);

    /** @brief The answer came: says whether it was saved. */
    void saved(bool ok);

    /** @brief How to name a member, for who locked the channel; empty for unknown. */
    void setNameLookup(std::function<QString(quint64)> nameOf) { nameOf_ = std::move(nameOf); }

signals:
    /**
     * @brief The user saved.
     * @param payload {ops: [set_slowmode?, set_lock?]} for MAGIC_CHANNEL_UPDATE.
     */
    void saveRequested(const QByteArray& payload);

private:
    /** @brief The exempt roles as pills, each with its X. */
    void rebuildPills();

    /** @brief Enables Save and the lock's parts for what is chosen. */
    void refreshState();

    /** @return When the lock lifts and how long that is from now, as the note says it. */
    static QString liftsAt(qint64 untilMs);

    /** @return The batch for what changed. */
    QByteArray payload() const;

    QPointer<synapsys::session::ClientSession> session_;
    quint64 channel_ = 0;
    std::function<QString(quint64)> nameOf_;

    // As the tree has them.
    int savedSlow_ = 0;
    bool savedLocked_ = false;
    qint64 savedUntil_ = 0;
    QVector<quint64> savedExempt_;
    quint64 savedBy_ = 0;

    // As edited.
    QVector<quint64> exempt_;
    bool untilTouched_ = false;

    QComboBox* slow_ = nullptr;
    QCheckBox* locked_ = nullptr;
    QWidget* lockBody_ = nullptr;
    QButtonGroup* until_ = nullptr;
    QLabel* untilNote_ = nullptr;
    QWidget* pills_ = nullptr;
    QPushButton* addRole_ = nullptr;
    QPushButton* save_ = nullptr;
    QLabel* status_ = nullptr;
    RolePicker* picker_ = nullptr;
    bool busy_ = false;
};
