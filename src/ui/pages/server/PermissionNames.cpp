#include "PermissionNames.h"

#include <QCoreApplication>
#include <QStringList>

using namespace synapsys::model;

// In the role editor's context, where they were first translated.
QString synapsys::ui::permissionLabel(Permission p) {
    switch (p) {
        case Administrator:     return QCoreApplication::translate("RolesSection", "label.permissionAdministrator");
        case ManageRoles:       return QCoreApplication::translate("RolesSection", "label.permissionManageRoles");
        case ManageChannels:    return QCoreApplication::translate("RolesSection", "label.permissionManageChannels");
        case ManagePermissions: return QCoreApplication::translate("RolesSection", "label.permissionManagePermissions");
        case CreateInvites:     return QCoreApplication::translate("RolesSection", "label.permissionCreateInvites");
        case KickMembers:       return QCoreApplication::translate("RolesSection", "label.permissionKickMembers");
        case BanMembers:        return QCoreApplication::translate("RolesSection", "label.permissionBanMembers");
        case TimeoutMembers:    return QCoreApplication::translate("RolesSection", "label.permissionTimeoutMembers");
        case ManageReflexes:    return QCoreApplication::translate("RolesSection", "label.permissionManageReflexes");
        case DeleteAccounts:    return QCoreApplication::translate("RolesSection", "label.permissionDeleteAccounts");
        case ViewAccountIds:    return QCoreApplication::translate("RolesSection", "label.permissionViewAccountIds");
        case ViewAuditLog:      return QCoreApplication::translate("RolesSection", "label.permissionViewAuditLog");
        case ManageExpressions: return QCoreApplication::translate("RolesSection", "label.permissionManageExpressions");
        case ViewChannel:       return QCoreApplication::translate("RolesSection", "label.permissionViewChannel");
        case SendMessages:      return QCoreApplication::translate("RolesSection", "label.permissionSendMessages");
        case AttachFiles:       return QCoreApplication::translate("RolesSection", "label.permissionAttachFiles");
        case MentionEveryone:   return QCoreApplication::translate("RolesSection", "label.permissionMentionEveryone");
        case ManageMessages:    return QCoreApplication::translate("RolesSection", "label.permissionManageMessages");
        case PinMessages:       return QCoreApplication::translate("RolesSection", "label.permissionPinMessages");
        case CreateAnnouncements: return QCoreApplication::translate("RolesSection", "label.permissionCreateAnnouncements");
        case ManageAnnouncements: return QCoreApplication::translate("RolesSection", "label.permissionManageAnnouncements");
        case CreateForumPosts: return QCoreApplication::translate("RolesSection", "label.permissionCreateForumPosts");
        case ManageForumPosts: return QCoreApplication::translate("RolesSection", "label.permissionManageForumPosts");
        case CreateListItems: return QCoreApplication::translate("RolesSection", "label.permissionCreateListItems");
        case ManageListItems: return QCoreApplication::translate("RolesSection", "label.permissionManageListItems");
        case CreatePages: return QCoreApplication::translate("RolesSection", "label.permissionCreatePages");
        case ManagePages: return QCoreApplication::translate("RolesSection", "label.permissionManagePages");
        case CreateMedia: return QCoreApplication::translate("RolesSection", "label.permissionCreateMedia");
        case ManageMedia: return QCoreApplication::translate("RolesSection", "label.permissionManageMedia");
        case CreateEvents: return QCoreApplication::translate("RolesSection", "label.permissionCreateEvents");
        case ManageEvents: return QCoreApplication::translate("RolesSection", "label.permissionManageEvents");
        case Connect: return QCoreApplication::translate("RolesSection", "label.permissionConnect");
        case Speak: return QCoreApplication::translate("RolesSection", "label.permissionSpeak");
        case UseVoiceActivity: return QCoreApplication::translate("RolesSection", "label.permissionUseVoiceActivity");
        case Whisper: return QCoreApplication::translate("RolesSection", "label.permissionWhisper");
        case Broadcast: return QCoreApplication::translate("RolesSection", "label.permissionBroadcast");
        case PrioritySpeaker: return QCoreApplication::translate("RolesSection", "label.permissionPrioritySpeaker");
        case CreateRooms: return QCoreApplication::translate("RolesSection", "label.permissionCreateRooms");
        case MoveMembers: return QCoreApplication::translate("RolesSection", "label.permissionMoveMembers");
        case MuteMembers: return QCoreApplication::translate("RolesSection", "label.permissionMuteMembers");
        case DeafenMembers: return QCoreApplication::translate("RolesSection", "label.permissionDeafenMembers");
        case ShareScreen: return QCoreApplication::translate("RolesSection", "label.permissionShareScreen");
        case Camera: return QCoreApplication::translate("RolesSection", "label.permissionCamera");
        case ManagePublicThreads: return QCoreApplication::translate("RolesSection", "label.permissionManagePublicThreads");
        case ManagePrivateThreads: return QCoreApplication::translate("RolesSection", "label.permissionManagePrivateThreads");
    }
    return QString();
}

QString synapsys::ui::permissionHint(Permission p) {
    switch (p) {
        case Administrator:     return QCoreApplication::translate("RolesSection", "tooltip.permissionAdministrator");
        case ManageRoles:       return QCoreApplication::translate("RolesSection", "tooltip.permissionManageRoles");
        case ManageChannels:    return QCoreApplication::translate("RolesSection", "tooltip.permissionManageChannels");
        case ManagePermissions: return QCoreApplication::translate("RolesSection", "tooltip.permissionManagePermissions");
        case CreateInvites:     return QCoreApplication::translate("RolesSection", "tooltip.permissionCreateInvites");
        case KickMembers:       return QCoreApplication::translate("RolesSection", "tooltip.permissionKickMembers");
        case BanMembers:        return QCoreApplication::translate("RolesSection", "tooltip.permissionBanMembers");
        case TimeoutMembers:    return QCoreApplication::translate("RolesSection", "tooltip.permissionTimeoutMembers");
        case ManageReflexes:    return QCoreApplication::translate("RolesSection", "tooltip.permissionManageReflexes");
        case DeleteAccounts:    return QCoreApplication::translate("RolesSection", "tooltip.permissionDeleteAccounts");
        case ViewAccountIds:    return QCoreApplication::translate("RolesSection", "tooltip.permissionViewAccountIds");
        case ViewAuditLog:      return QCoreApplication::translate("RolesSection", "tooltip.permissionViewAuditLog");
        case ManageExpressions: return QCoreApplication::translate("RolesSection", "tooltip.permissionManageExpressions");
        case ViewChannel:       return QCoreApplication::translate("RolesSection", "tooltip.permissionViewChannel");
        case SendMessages:      return QCoreApplication::translate("RolesSection", "tooltip.permissionSendMessages");
        case AttachFiles:       return QCoreApplication::translate("RolesSection", "tooltip.permissionAttachFiles");
        case MentionEveryone:   return QCoreApplication::translate("RolesSection", "tooltip.permissionMentionEveryone");
        case ManageMessages:    return QCoreApplication::translate("RolesSection", "tooltip.permissionManageMessages");
        case PinMessages:       return QCoreApplication::translate("RolesSection", "tooltip.permissionPinMessages");
        case CreateAnnouncements: return QCoreApplication::translate("RolesSection", "tooltip.permissionCreateAnnouncements");
        case ManageAnnouncements: return QCoreApplication::translate("RolesSection", "tooltip.permissionManageAnnouncements");
        case CreateForumPosts: return QCoreApplication::translate("RolesSection", "tooltip.permissionCreateForumPosts");
        case ManageForumPosts: return QCoreApplication::translate("RolesSection", "tooltip.permissionManageForumPosts");
        case CreateListItems: return QCoreApplication::translate("RolesSection", "tooltip.permissionCreateListItems");
        case ManageListItems: return QCoreApplication::translate("RolesSection", "tooltip.permissionManageListItems");
        case CreatePages: return QCoreApplication::translate("RolesSection", "tooltip.permissionCreatePages");
        case ManagePages: return QCoreApplication::translate("RolesSection", "tooltip.permissionManagePages");
        case CreateMedia: return QCoreApplication::translate("RolesSection", "tooltip.permissionCreateMedia");
        case ManageMedia: return QCoreApplication::translate("RolesSection", "tooltip.permissionManageMedia");
        case CreateEvents: return QCoreApplication::translate("RolesSection", "tooltip.permissionCreateEvents");
        case ManageEvents: return QCoreApplication::translate("RolesSection", "tooltip.permissionManageEvents");
        case Connect: return QCoreApplication::translate("RolesSection", "tooltip.permissionConnect");
        case Speak: return QCoreApplication::translate("RolesSection", "tooltip.permissionSpeak");
        case UseVoiceActivity: return QCoreApplication::translate("RolesSection", "tooltip.permissionUseVoiceActivity");
        case Whisper: return QCoreApplication::translate("RolesSection", "tooltip.permissionWhisper");
        case Broadcast: return QCoreApplication::translate("RolesSection", "tooltip.permissionBroadcast");
        case PrioritySpeaker: return QCoreApplication::translate("RolesSection", "tooltip.permissionPrioritySpeaker");
        case CreateRooms: return QCoreApplication::translate("RolesSection", "tooltip.permissionCreateRooms");
        case MoveMembers: return QCoreApplication::translate("RolesSection", "tooltip.permissionMoveMembers");
        case MuteMembers: return QCoreApplication::translate("RolesSection", "tooltip.permissionMuteMembers");
        case DeafenMembers: return QCoreApplication::translate("RolesSection", "tooltip.permissionDeafenMembers");
        case ShareScreen: return QCoreApplication::translate("RolesSection", "tooltip.permissionShareScreen");
        case Camera: return QCoreApplication::translate("RolesSection", "tooltip.permissionCamera");
        case ManagePublicThreads: return QCoreApplication::translate("RolesSection", "tooltip.permissionManagePublicThreads");
        case ManagePrivateThreads: return QCoreApplication::translate("RolesSection", "tooltip.permissionManagePrivateThreads");
    }
    return QString();
}

QString synapsys::ui::permissionList(quint64 bits) {
    QStringList names;
    for (Permission p : allPermissions())
        if (bits & p) names << permissionLabel(p);
    return names.join(QStringLiteral(", "));
}
