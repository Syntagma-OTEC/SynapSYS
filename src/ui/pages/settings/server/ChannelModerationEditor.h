/**
 * @file ChannelModerationEditor.h
 * @brief A channel's slow mode and lock, in Server Settings › Channels › Overview.
 * @author SashexSRB
 */
#pragma once

#include "src/ui/pages/settings/SettingsCard.h"

#include <QPointer>
#include <QVector>

#include <functional>

class QAbstractButton;
class QButtonGroup;
class QComboBox;
class QLabel;
class QPushButton;
class RolePicker;

namespace synapsys::session { class ClientSession; }

/**
 * @class ChannelModerationEditor
 * @brief The Moderation card: one channel's slow mode and lock.
 *
 * Shown for a saved channel whose settings the user may change (Manage
 * Channels there). What it shows comes from the tree; what it saves is a
 * batch of set_slowmode and set_lock alone, which the server checks again.
 * The section's save bar saves it, with the rest of the section's changes.
 */
class ChannelModerationEditor : public synapsys::ui::SettingsCard {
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

    /** @return Whether something was changed and not saved; never while the card is hidden. */
    bool dirty() const;

    /** @brief Puts back what the tree has, dropping the edits. */
    void discard() { showFor(channel_); }

    /**
     * @brief Sends what was changed, as saveRequested().
     * @return false when nothing would change, so nothing was sent.
     */
    bool save();

    /** @brief A save went out, or its answer came: its controls off while it is on its way. */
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

    /** @brief What is shown changed, by the user or from the tree: whether something is unsaved may have changed. */
    void changed();

private:
    /** @brief The exempt roles as pills, each with its X. */
    void rebuildPills();

    /** @brief Shows the lock's parts and its note for what is chosen. */
    void refreshState();

    /** @brief The names in front of the lengths and the roles, as wide as each other, so what follows lines up. */
    void alignNames();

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
    QAbstractButton* locked_ = nullptr;
    QWidget* lockBody_ = nullptr;
    QLabel* untilName_ = nullptr;
    QLabel* openToName_ = nullptr;
    QButtonGroup* until_ = nullptr;
    QLabel* untilNote_ = nullptr;
    QWidget* pills_ = nullptr;
    QPushButton* addRole_ = nullptr;
    QLabel* status_ = nullptr;
    RolePicker* picker_ = nullptr;
    bool busy_ = false;
};
