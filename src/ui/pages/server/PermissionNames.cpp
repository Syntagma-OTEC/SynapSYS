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
        case CreatePosts:       return QCoreApplication::translate("RolesSection", "label.permissionCreatePosts");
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
        case CreatePosts:       return QCoreApplication::translate("RolesSection", "tooltip.permissionCreatePosts");
    }
    return QString();
}

QString synapsys::ui::permissionList(quint64 bits) {
    QStringList names;
    for (Permission p : allPermissions())
        if (bits & p) names << permissionLabel(p);
    return names.join(QStringLiteral(", "));
}
