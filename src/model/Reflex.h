/**
 * @file Reflex.h
 * @brief A reflex's trigger and step kinds, typed, with the keys a server writes for them.
 * @author SashexSRB
 */

#pragma once

#include <QString>

#include <iterator>

namespace synapsys::model::reflex {

    /** @brief What sets a reflex off, in the server's order; Unknown for a key this client does not know. */
    enum class Trigger { MemberJoin, MemberLeave, RoleGiven, RoleTaken, Command, MessageAction, MemberAction,
                         Schedule, Message, Reaction, Flood, Mentions, NewLinks, JoinWave, EventSoon, RolePicked, RoleDropped,
                         ListItemAdded, ListItemMoved, ListItemDone, PostPublished, Unknown };

    /** @brief What one step does, in the server's order; Unknown for a key this client does not know. */
    enum class StepKind { Post, GiveRole, TakeRole, Reply, If, Wait, ChangeValue, AddLine, Timeout,
                          AskForm, Mark, SlowMode, Lock, PauseInvites, Delete,
                          CreateThread, CreatePoll, CreateEvent, CreateListItem, CreateForumPost,
                          CreateChannel, DeleteChannel, MoveListItem, LockThread, ArchiveThread, Unknown };

    inline constexpr const char* kTriggerKeys[] = {
        "member_join", "member_leave", "role_given", "role_taken", "command", "message_action", "member_action",
        "schedule", "message", "reaction", "flood", "mentions", "new_links", "join_wave", "event_soon", "role_picked",
        "role_dropped", "list_item_added", "list_item_moved", "list_item_done", "post_published" };

    inline constexpr const char* kStepKeys[] = {
        "post", "give_role", "take_role", "reply", "if", "wait", "change_value", "add_line", "timeout",
        "ask_form", "mark", "slow_mode", "lock", "pause_invites", "delete",
        "create_thread", "create_poll", "create_event", "create_list_item", "create_forum_post",
        "create_channel", "delete_channel", "move_list_item", "lock_thread", "archive_thread" };

    static_assert(std::size(kTriggerKeys) == static_cast<int>(Trigger::Unknown));
    static_assert(std::size(kStepKeys) == static_cast<int>(StepKind::Unknown));

    template <typename Kind, std::size_t N>
    Kind kindOf(const char* const (&keys)[N], const QString& key) {
        for (std::size_t i = 0; i < N; ++i)
            if (key == QLatin1String(keys[i])) return static_cast<Kind>(i);
        return Kind::Unknown;
    }

    inline Trigger triggerOf(const QString& key) { return kindOf<Trigger>(kTriggerKeys, key); }
    inline StepKind stepOf(const QString& key) { return kindOf<StepKind>(kStepKeys, key); }

    inline QString keyOf(Trigger kind) { return kind == Trigger::Unknown ? QString() : QLatin1String(kTriggerKeys[static_cast<int>(kind)]); }
    inline QString keyOf(StepKind kind) { return kind == StepKind::Unknown ? QString() : QLatin1String(kStepKeys[static_cast<int>(kind)]); }

}
