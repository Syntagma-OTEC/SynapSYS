/**
 * @file ClientSession.h
 * @brief Single owner of all per-login session state.
 * @author SashexSRB
 *
 * The one place session state lives: who is logged in, what is on screen, and
 * the account's DM identity. It is read-only from the outside except through
 * explicit setters, and notifies interested controllers by signal, so that
 * controllers depend on it rather than on each other.
 *
 * The DM ephemeral-message cache and the pending outgoing-request modes
 * live here for the same reason: more than one of the
 * four DM controllers reads and writes them, and none of them may hold a
 * pointer to another.
 */

#pragma once

#include <QObject>
#include <QString>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QSet>
#include <functional>

#include "src/model/User.h"
#include "src/model/Message.h"
#include "src/model/Presence.h"
#include "src/model/Role.h"
#include "src/model/ChannelType.h"
#include "src/model/Place.h"

#include <optional>

namespace synapsys::session {

/**
 * @struct DmIdentity
 * @brief Long-lived DM identity key material for the logged-in account.
 *
 * @warning The private key members and @ref ClientSession::dmMasterKey are
 *          plain QByteArray and therefore implicitly shared and not reliably
 *          zeroable. This struct exists so that replacing them with a
 *          locked-page type later means changing one type.
 */
struct DmIdentity {
    QByteArray dhPublicKey;    ///< X25519 public half.
    QByteArray dhPrivateKey;   ///< X25519 private half.
    QByteArray signPublicKey;  ///< Ed25519 public half.
    QByteArray signPrivateKey; ///< Ed25519 private half.

    /**
     * @brief Whether this identity was unsealed successfully.
     * @return true if both private halves are present.
     */
    bool isValid() const { return !dhPrivateKey.isEmpty() && !signPrivateKey.isEmpty(); }

    /** @brief Drops every key held. */
    void clear();
};

/**
 * @class ClientSession
 * @brief Holds the identity and navigation state of the current login.
 *
 * Constructed once by the composition root and outlives every controller.
 * @ref clear is called on logout rather than destroying the object, so existing
 * signal connections stay valid.
 */
class ClientSession : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Builds an empty, logged-out session.
     * @param parent Qt parent object.
     */
    explicit ClientSession(QObject* parent = nullptr);

    // --- Authenticated user ---------------------------------------------------

    /**
     * @brief The currently authenticated user.
     * @return The user, default-constructed when logged out.
     */
    const model::User& user() const { return user_; }

    /**
     * @brief Whether anyone is logged in.
     * @return true once @ref setUser has been called.
     */
    bool isAuthenticated() const { return authenticated_; }

    /**
     * @brief Replaces the current user and emits @ref userChanged.
     * @param user The account now logged in.
     */
    void setUser(const model::User& user);

    // --- Presence ---------------------------------------------------------------

    /** @return The presence the account chose; see Presence.h. */
    model::Presence presenceChoice() const { return presenceChoice_; }

    /** @return Whether this device has been left alone for model::kIdleAfterSeconds. */
    bool isAway() const { return away_; }

    /**
     * @brief What this session shows of itself, as the account sees it.
     * @return The choice; Idle for Online while away.
     */
    model::Presence shownPresence() const {
        return presenceChoice_ == model::Presence::Online && away_ ? model::Presence::Idle : presenceChoice_;
    }

    /**
     * @brief Notes the presence the account chose, and emits @ref presenceChanged.
     * @param choice The choice, as the server keeps it.
     */
    void setPresenceChoice(model::Presence choice);

    /**
     * @brief Notes whether this device has been left alone, and emits @ref presenceChanged.
     * @param away true once it has.
     */
    void setAway(bool away);

    // --- Server limits ----------------------------------------------------------

    /**
     * @brief One of the limits the server said it keeps, such as pins per channel.
     * @param name The setting.
     * @param fallback What to assume if the server has not said.
     * @return Its value.
     */
    int limit(const QString& name, int fallback) const { return limits_.value(name, fallback); }

    /**
     * @brief Notes the server's limits, at login and when one changes.
     * @param limits Setting name to value.
     */
    void setLimits(const QHash<QString, int>& limits) { limits_ = limits; emit limitsChanged(); }

    // --- Channel navigation ---------------------------------------------------

    /**
     * @brief The text channel on screen.
     * @return Its id, or 0 when none is selected.
     */
    quint64 currentChannelId() const { return currentChannelId_; }

    /**
     * @brief Selects a channel.
     * @param channelId The channel to open, or 0 for none.
     */
    void setCurrentChannelId(quint64 channelId);

    /**
     * @brief Whether a server-named channel is the one on screen.
     *
     * Never true while a conversation is open or no channel is: the message
     * list is shared with DMs, so "0", "" or a malformed id must not reach it.
     * @param channelId The id as the server sent it.
     * @return true only for the open channel's own decimal id.
     */
    bool isOpenChannel(const QString& channelId) const {
        return currentDmPeerId_.isEmpty() && currentChannelId_ != 0
            && channelId == QString::number(currentChannelId_);
    }

    // --- DM navigation --------------------------------------------------------

    /**
     * @brief The DM conversation on screen.
     * @return The peer's user id, empty when a channel is open instead.
     */
    const QString& currentDmPeerId() const { return currentDmPeerId_; }

    /**
     * @brief Whether the message view is showing a DM.
     * @return true when a DM peer is selected.
     */
    bool isInDmConversation() const { return !currentDmPeerId_.isEmpty(); }

    /** @return The personal notebook on screen; empty for none. A channel or a conversation opened closes it. */
    const QString& currentNotebookId() const { return currentNotebookId_; }

    /** @brief Shows a personal notebook, or none; not a channel nor a conversation then. */
    void setCurrentNotebookId(const QString& notebookId);

    /** @return Whether My calendar is on screen. A channel, a conversation or a notebook opened closes it. */
    bool myCalendarOpen() const { return myCalendarOpen_; }

    /** @brief Shows My calendar, or closes it; no notebook then. */
    void setMyCalendarOpen(bool open);

    /** @brief No channel, conversation, notebook or My calendar open. */
    void clearPlace();

    /**
     * @brief Switches the DM peer.
     * @param peerUserId The peer to open, empty to leave the conversation.
     */
    void setCurrentDmPeerId(const QString& peerUserId);

    /** @brief Shows a hub's channel, or none (both empty); a channel, a conversation or a notebook of this server closes it. */
    void setCurrentHubChannel(const QString& hubKey, const QString& channelId);

    /** @return Where the user is: a notebook, a hub channel, a conversation or a channel, in that order; an invalid Place while My calendar is open or nothing is. */
    model::Place currentPlace() const;

    // --- DM identity ----------------------------------------------------------

    /**
     * @brief Account id keying the on-disk DM stores.
     * @return The id, empty before DM identity is provisioned.
     */
    const QString& dmAccountId() const { return dmAccountId_; }

    /**
     * @brief The root secret every local DM store is sealed under.
     *
     * Comes from LocalVault::unlock(), not from the password. A password
     * change replaces it (LocalVault::beginRotation); see replaceDmMasterKey().
     *
     * @return The master key, empty before the vault is opened.
     */
    const QByteArray& dmMasterKey() const { return dmMasterKey_; }

    /**
     * @brief The unsealed DM identity keys for this session.
     * @return The identity, invalid before it is provisioned.
     */
    const DmIdentity& dmIdentity() const { return dmIdentity_; }

    /**
     * @brief Whether DM identity is available this session.
     * @return true once it has been generated or loaded.
     */
    bool hasDmIdentity() const { return !dmAccountId_.isEmpty() && dmIdentity_.isValid(); }

    /**
     * @brief Installs the unsealed DM identity for this session.
     * @param accountId  Store key for this account.
     * @param masterKey  The account's master key, from LocalVault::unlock().
     * @param identity   The unsealed key material.
     */
    void setDmIdentity(const QString& accountId,
                       const QByteArray& masterKey,
                       const DmIdentity& identity);

    /**
     * @brief Puts a rotation's new master key in place of the one held, which is wiped.
     * @param masterKey The vault's new current key.
     */
    void replaceDmMasterKey(const QByteArray& masterKey);

    /**
     * @brief This device's id for the account (DeviceIdentity), 32 lower-case hex digits.
     * @return It, empty before the vault is open.
     */
    const QString& dmDeviceId() const { return dmDeviceId_; }

    /** @brief Sets this device's id; see dmDeviceId(). */
    void setDmDeviceId(const QString& deviceId) { dmDeviceId_ = deviceId; }

    /**
     * @brief Whether the server took this connection as one of the account's listed devices.
     *
     * Only then are DM frames allowed on it (DEVICE_HELLO "linked", or a first
     * device once it published its list).
     */
    bool isDmDeviceLinked() const { return dmDeviceLinked_; }

    /** @brief Sets whether this device is linked on this connection; see isDmDeviceLinked(). */
    void setDmDeviceLinked(bool linked) { dmDeviceLinked_ = linked; }

    // --- Roles and permissions --------------------------------------------------

    /** @return Every role on the server, highest first, as last pushed. */
    const QVector<model::RoleDef>& roles() const { return roles_; }

    /**
     * @brief Replaces the role list and emits rolesChanged and permissionsChanged.
     * @param roles The list as the server sent it.
     */
    void setRoles(const QVector<model::RoleDef>& roles);

    /**
     * @brief One role by id.
     * @param id The role.
     * @return The role, or nothing.
     */
    std::optional<model::RoleDef> role(quint64 id) const;

    /** @return Whether the logged-in account is the owner. */
    bool isOwner() const { return user_.roles().contains(model::kOwnerRoleId); }

    /** @return The logged-in account's server-wide permissions, from its roles. */
    quint64 serverPermissions() const;

    /**
     * @brief Whether the logged-in account holds a server-wide permission.
     * @param p The permission.
     * @return true if held, or if the account is an administrator or the owner.
     */
    bool can(model::Permission p) const { return model::hasPermission(serverPermissions(), p); }

    /**
     * @brief The logged-in account's permissions in a channel, as the server sent them with the tree.
     * @param channelId The channel.
     * @return The permission set, or 0 for a channel the tree did not carry.
     */
    quint64 channelPermissions(quint64 channelId) const {
        // A thread has none of its own: its channel's hold in it.
        return channelPermissions_.value(channelId, channelPermissions_.value(threadParents_.value(channelId), 0));
    }

    /**
     * @brief Whether the logged-in account holds a permission in a channel.
     * @param channelId The channel.
     * @param p The permission.
     * @return true if held there.
     */
    bool canIn(quint64 channelId, model::Permission p) const { return model::hasPermission(channelPermissions(channelId), p); }

    /** @return The kind a channel is, as the tree said; text for one it did not carry. */
    model::ChannelType channelType(quint64 channelId) const {
        return channelTypes_.value(channelId, channelTypes_.value(threadParents_.value(channelId), model::ChannelType::Text));
    }

    /** @brief Records the kind of each channel, as the tree said. */
    void setChannelTypes(const QHash<quint64, model::ChannelType>& types) { channelTypes_ = types; }

    /** @brief A channel's slow mode and lock, as the tree said. */
    struct ChannelModeration {
        int slowSeconds = 0;       ///< 0 when off.
        bool locked = false;       ///< The tree carries a lock only while it holds.
        qint64 lockUntilMs = 0;    ///< When it lifts by itself; 0 for not until someone lifts it.
        quint64 lockedBy = 0;      ///< Who locked it.
        QVector<quint64> exempt;   ///< The roles it leaves the channel open to.

        /** @return Whether the lock holds at a moment. */
        bool lockActive(qint64 nowMs) const { return locked && (lockUntilMs == 0 || lockUntilMs > nowMs); }
    };

    /** @return A channel's slow mode and lock; a thread's are its channel's. */
    ChannelModeration moderation(quint64 channelId) const {
        return moderation_.value(channelId, moderation_.value(threadParents_.value(channelId)));
    }

    /** @brief Records each channel's slow mode and lock, as the tree said. */
    void setModeration(const QHash<quint64, ChannelModeration>& moderation) { moderation_ = moderation; }

    /** @return Until when this account is timed out, in milliseconds since the epoch; 0 when it is not. */
    qint64 timedOutUntil() const;

    /** @return Whether this account is timed out now. */
    bool isTimedOut() const { return timedOutUntil() != 0; }

    /** @brief Records this account's time-out, from the roster; tells permissionsChanged when it moves. */
    void setTimedOutUntil(qint64 untilMs);

    /** @return The server's channels this account sees, threads aside, in no particular order. */
    QList<quint64> channelIds() const { return channelTypes_.keys(); }

    /** @brief Where the server's rules stand, and this account with them. */
    struct RulesState {
        quint64 channel = 0;   ///< The rules channel; 0 for none.
        int     version = 0;   ///< The current version; 0 while nothing is saved.
        int     required = 0;  ///< The version members must have agreed to; 0 for none.
        int     agreed = 0;    ///< The version this account last agreed to.
    };

    /** @return Where the rules stand. */
    const RulesState& rules() const { return rules_; }

    /** @brief Records where the rules stand, and emits rulesChanged(). */
    void setRules(const RulesState& state) { rules_ = state; emit rulesChanged(); }

    /**
     * @return Whether this account writes nowhere until it agrees to the rules, as the server holds it:
     *         there is a version to agree to that it can read and has not agreed to, and it neither
     *         owns the server nor manages its channels.
     */
    bool mustAgreeToRules() const {
        return rules_.required > 0 && rules_.agreed < rules_.required && !isOwner() && !can(model::ManageChannels)
            && model::hasPermission(channelPermissions(rules_.channel), model::ViewChannel);
    }

    /** @return The channel a thread belongs to; 0 for a channel, or for a thread not known. */
    quint64 threadParent(quint64 threadId) const { return threadParents_.value(threadId, 0); }

    /** @brief Records which channel a thread belongs to, for what may be done in it; a channel is never taken for a thread. */
    void noteThread(quint64 threadId, quint64 channelId) {
        if (threadId != 0 && channelId != 0 && threadId != channelId && !channelPermissions_.contains(threadId))
            threadParents_.insert(threadId, channelId);
    }

    /** @brief Forgets a thread that is gone. */
    void forgetThread(quint64 threadId) { threadParents_.remove(threadId); }

    /**
     * @brief Records what the tree said about each channel and emits permissionsChanged.
     * @param permissions Permission set per channel id.
     * @param overwrites Overwrites per target, keyed as overwriteKey() makes them.
     * @param ownSets The channels the tree says hold a set of their own; every other one follows its category.
     * @param categories The category each channel is in.
     */
    void setChannelPermissions(const QHash<quint64, quint64>& permissions,
                               const QHash<QString, QVector<model::Overwrite>>& overwrites,
                               const QSet<quint64>& ownSets, const QHash<quint64, quint64>& categories);

    /**
     * @brief The overwrites the tree carried for a channel or category, as it holds them itself.
     * @param targetId The channel or category.
     * @param category true for a category.
     * @return The overwrites, possibly empty; empty for a synced channel.
     */
    QVector<model::Overwrite> overwritesFor(quint64 targetId, bool category) const {
        return overwrites_.value(overwriteKey(targetId, category));
    }

    /**
     * @brief Whether a channel follows its category's overwrites. Only managers are told; for anyone else, true.
     * @param channelId The channel.
     */
    bool channelSynced(quint64 channelId) const { return !ownSets_.contains(channelId); }

    /** @brief Records which reflex made each channel it did; only managers are told. */
    void setReflexChannels(const QHash<quint64, quint64>& made) { reflexChannels_ = made; }

    /** @return The reflex that made a channel: 0 for one nobody made for it, or one taken over. */
    quint64 reflexOfChannel(quint64 channelId) const { return reflexChannels_.value(channelId, 0); }

    /** @return The category a channel is in, as the tree said; 0 for one not known. */
    quint64 categoryOfChannel(quint64 channelId) const { return channelCategories_.value(channelId, 0); }

    /**
     * @brief The overwrites that apply in a channel: its category's while it is synced, else its own.
     * @param channelId The channel.
     */
    QVector<model::Overwrite> effectiveOverwritesFor(quint64 channelId) const {
        return channelSynced(channelId) ? overwritesFor(categoryOfChannel(channelId), true) : overwritesFor(channelId, false);
    }

    /** @brief Key for the overwrite map. */
    static QString overwriteKey(quint64 targetId, bool category) {
        return (category ? QStringLiteral("c") : QStringLiteral("h")) + QString::number(targetId);
    }

    /**
     * @brief The highest role among a set, for colour and grouping.
     * @param held Role ids some user holds.
     * @return The role; @everyone if none of them is known.
     */
    model::RoleDef topRoleOf(const QVector<quint64>& held) const {
        return model::topRole(roles_, held, held.contains(model::kOwnerRoleId));
    }

    /**
     * @brief The position of the highest role among a set.
     * @param held Role ids some user holds.
     * @return The position; kOwnerPosition for the owner.
     */
    int topPositionOf(const QVector<quint64>& held) const {
        return model::topPosition(roles_, held, held.contains(model::kOwnerRoleId));
    }

    /** @return The logged-in account's top position. */
    int topPosition() const { return topPositionOf(user_.roles()); }

    /**
     * @brief Whether the logged-in account may act on another, on hierarchy grounds.
     * @param theirRoles The other account's roles.
     * @return true if canTarget allows it.
     */
    bool outranks(const QVector<quint64>& theirRoles) const {
        return model::canTarget(topPosition(), isOwner(), topPositionOf(theirRoles), theirRoles.contains(model::kOwnerRoleId));
    }

    /**
     * @brief Whether the logged-in account may manage or assign a role.
     * @param role The role.
     * @return true if it is below the account's top and not the owner role.
     */
    bool canManage(const model::RoleDef& role) const { return model::canManageRole(topPosition(), isOwner(), role); }

    /**
     * @brief Whether the logged-in account may give or take a member's roles at all.
     *
     * As the server decides it: Manage Roles, and a top role above the
     * member's, unless the member is the account itself.
     *
     * @param userId The member.
     * @param theirRoles The roles they hold.
     * @return true if some of their roles may change.
     */
    bool mayChangeRolesOf(quint64 userId, const QVector<quint64>& theirRoles) const {
        if (!can(model::ManageRoles)) return false;
        return static_cast<qint64>(userId) == user_.userId() || outranks(theirRoles);
    }

    /**
     * @brief Whether the logged-in account may take a role from a member whose roles it may change.
     * @param role The role.
     * @return true for a role that can be held and is below the account's top.
     */
    bool mayTake(const model::RoleDef& role) const { return model::isAssignable(role) && canManage(role); }

    /**
     * @brief Whether the logged-in account may give a role to a member whose roles it may change.
     *
     * Only roles it may take, and only ones whose permissions it holds
     * itself. What the role's overwrites allow in channels is the server's
     * to check: the tree carries only the channels this account sees.
     *
     * @param role The role.
     * @return true if the server would let it be given.
     */
    bool mayGive(const model::RoleDef& role) const {
        return mayTake(role) && model::canGrant(serverPermissions(), role.permissions);
    }

    /**
     * @brief Whether the logged-in account may open the server settings' Members page.
     *
     * Any permission something there needs will do: to kick, ban, delete
     * accounts, give roles or see account ids. Whoever may is a moderator,
     * and sees the moderators' extras elsewhere too.
     *
     * @return true if signed in and holding one of them.
     */
    bool mayOpenMembersPage() const {
        return isAuthenticated() && (can(model::KickMembers) || can(model::BanMembers) || can(model::DeleteAccounts)
                                     || can(model::ManageRoles) || can(model::ViewAccountIds));
    }

    // --- DM ephemeral conversation state ---------------------------------------

    /**
     * @brief Every in-memory-only message cached for one ephemeral session.
     * @param peerUserId The conversation's peer.
     * @return The cached messages, oldest first.
     */
    QList<model::Message> ephemeralMessages(const QString& peerUserId) const;

    /**
     * @brief Appends a message to a peer's ephemeral cache.
     * @param peerUserId The conversation's peer.
     * @param message The message to cache.
     */
    void appendEphemeralMessage(const QString& peerUserId, const model::Message& message);

    /**
     * @brief Mutates one cached message in place.
     * @param peerUserId The conversation's peer.
     * @param messageId The message to change.
     * @param mutator Applied to the first message with a matching id.
     */
    void updateEphemeralMessage(const QString& peerUserId, const QString& messageId,
                                 const std::function<void(model::Message&)>& mutator);

    /**
     * @brief Drops all cached ephemeral messages for a peer.
     * @param peerUserId The conversation's peer.
     */
    void clearEphemeralMessages(const QString& peerUserId);

    // --- DM pending-outgoing-request mode ---------------------------------------

    /**
     * @brief Whether a mode is stored for an outgoing request.
     * @param peerUserId The peer the request went to.
     * @return true if a request is pending for them.
     */
    bool hasPendingOutgoingDmMode(const QString& peerUserId) const;

    /**
     * @brief The mode an outgoing request asked for.
     * @param peerUserId The peer the request went to.
     * @return true if it asked for an ephemeral conversation.
     */
    bool pendingOutgoingDmMode(const QString& peerUserId) const;

    /**
     * @brief Records the mode of an outgoing request.
     * @param peerUserId The peer the request went to.
     * @param ephemeral true if it asked for an ephemeral conversation.
     */
    void setPendingOutgoingDmMode(const QString& peerUserId, bool ephemeral);

    /**
     * @brief Reads and removes the stored mode.
     * @param peerUserId The peer the request went to.
     * @return The mode, or false if none was stored.
     */
    bool takePendingOutgoingDmMode(const QString& peerUserId);

    /**
     * @brief Forgets an outgoing request's mode.
     * @param peerUserId The peer the request went to.
     */
    void clearPendingOutgoingDmMode(const QString& peerUserId);

    // --- Lifecycle ------------------------------------------------------------

    /**
     * @brief Drops all session state and scrubs what can be scrubbed.
     *
     * Emits @ref cleared last, so handlers observe a fully logged-out session.
     */
    void clear();

signals:
    /**
     * @brief The logged-in account changed.
     * @param user The account now logged in.
     */
    void userChanged(const synapsys::model::User& user);

    /**
     * @brief A different channel was selected.
     * @param channelId The channel now open, or 0 for none.
     */
    void currentChannelChanged(quint64 channelId);

    /**
     * @brief A different DM conversation was selected.
     * @param peerUserId The peer now on screen, empty for none.
     */
    void currentDmPeerChanged(const QString& peerUserId);

    /** @brief A different personal notebook is on screen; empty for none. */
    void currentNotebookChanged(const QString& notebookId);

    /** @brief My calendar was opened or closed. */
    void myCalendarOpenChanged(bool open);

    /** @brief currentPlace() changed; once per change, after every field it touches is set. */
    void placeChanged(const synapsys::model::Place& place);

    /** @brief DM identity was installed or dropped. */
    void dmIdentityChanged();

    /** @brief The role list was replaced. */
    void rolesChanged();

    /** @brief What the account may do, server-wide or per channel, may have changed. */
    void permissionsChanged();

    /** @brief Where the rules stand changed; see rules(). */
    void rulesChanged();

    /** @brief The server's limits changed: at login, or an administrator changed one. */
    void limitsChanged();

    /** @brief The presence chosen, or whether this device is away, changed. */
    void presenceChanged();

    /** @brief The session was reset; everything is logged out. */
    void cleared();

private:
    /** @brief The logged-in account. */
    model::User user_;

    /** @brief True between setUser() and clear(). */
    bool        authenticated_ = false;

    /** @brief See presenceChoice(). */
    model::Presence presenceChoice_ = model::Presence::Online;

    /** @brief See isAway(). */
    bool away_ = false;

    /** @brief See limit(). */
    QHash<QString, int> limits_;

    /** @brief The channel on screen, 0 for none. */
    quint64 currentChannelId_ = 0;

    /** @brief The DM peer on screen, empty for none. */
    QString currentDmPeerId_;
    QString currentNotebookId_;
    bool myCalendarOpen_ = false;

    /** @brief The hub channel on screen; invalid for none. */
    model::Place currentHubChannel_;

    /** @brief What placeChanged() last said, and how deep the setters are nested (it is said at depth 0 only). */
    model::Place lastPlace_;
    int placeDepth_ = 0;

    /** @brief Holds placeChanged() until the outermost setter is done. */
    struct PlaceTurn {
        explicit PlaceTurn(ClientSession* s) : s(s) { ++s->placeDepth_; }
        ~PlaceTurn();
        ClientSession* s;
    };

    /** @brief Account id keying the on-disk DM stores. */
    QString    dmAccountId_;

    /** @brief The root secret every local DM store is sealed under. */
    QByteArray dmMasterKey_;

    /** @brief The unsealed DM identity keys. */
    DmIdentity dmIdentity_;

    /** @brief See dmDeviceId(). */
    QString dmDeviceId_;

    /** @brief See isDmDeviceLinked(). */
    bool dmDeviceLinked_ = false;

    /** @brief Most messages kept per ephemeral conversation; the oldest go first. */
    static constexpr qsizetype kMaxEphemeralMessages = 5000;

    /** @brief Messages of ephemeral conversations, which never reach disk. */
    QHash<QString, QList<model::Message>> ephemeralMessageCache_;

    /** @brief Mode asked for by each outgoing request still awaiting an answer. */
    QHash<QString, bool> pendingOutgoingDmMode_;

    /** @brief Every role, as last pushed. */
    QVector<model::RoleDef> roles_;

    /** @brief The account's permissions per channel, from the tree. */
    QHash<quint64, quint64> channelPermissions_;
    QHash<quint64, ChannelModeration> moderation_; ///< Channels with a slow mode or a lock, from the tree.
    qint64 timedOutUntil_ = 0;                     ///< See timedOutUntil().
    QHash<quint64, model::ChannelType> channelTypes_;

    /** @brief The channel of each thread known; see noteThread(). */
    QHash<quint64, quint64> threadParents_;

    /** @brief See rules(). */
    RulesState rules_;

    /** @brief Overwrites per channel and category, from the tree. */
    QHash<QString, QVector<model::Overwrite>> overwrites_;
    QSet<quint64> ownSets_;                        ///< Channels the tree says hold a set of their own.
    QHash<quint64, quint64> reflexChannels_;       ///< Channel → the reflex that made it, as the tree said.
    QHash<quint64, quint64> channelCategories_;    ///< Each channel's category, as the tree said.
};

} // namespace synapsys::session
