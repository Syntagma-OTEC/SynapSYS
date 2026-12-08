/**
 * @file ServerSettingsPage.h
 * @brief The server's channels, roles, members, invites, links to other servers and audit log, as a page.
 * @author SashexSRB
 */

#pragma once

class QLabel;

#include "src/ui/pages/settings/SettingsPage.h"

#include <QHash>
#include <QJsonObject>

enum class Magic : quint32;

namespace synapsys::session { class ClientSession; }
class AdminUserModel;
class AuditLogSection;
class LimitsSection;
class SecuritySection;
class ExpressionsSection;
class ChannelsSection;
class InvitesSection;
class ReflexesSection;
class MembersSection;
class PlexusSection;
class HubSection;
class PlexusTabs;
class QStandardItemModel;
class RolesSection;
class TemplateSection;
class ServerProfileSection;

/** @brief Server administration in five sections, each behind the permission it needs. */
class ServerSettingsPage : public synapsys::ui::SettingsPage
{
    Q_OBJECT

public:
    /** @return The key the page is opened under, so it is brought forward rather than opened twice. */
    static QString pageKey() { return QStringLiteral("serverSettings"); }

    /** @brief Builds the page. */
    ServerSettingsPage(const QString& serverName, QStandardItemModel* channels, AdminUserModel* members,
                       synapsys::session::ClientSession* session, QWidget* parent = nullptr);

    /** @brief Lists the sections the session's permissions allow, and only those. */
    bool updatePermissions();

    /** @brief Renames the header over the list. */
    void setServerName(const QString& serverName);

    /** @brief Shows the server's picture in the header over the list. */
    void setServerIcon(const QString& iconBase64);

    /** @brief Whether the server said at connect that its Apoptosis Codes are armed, for Security. */
    void setCodesArmed(bool armed);

    /** @brief The sections, which the server's answers are passed on to. */
    ChannelsSection* channels() const { return channels_; }
    RolesSection*    roles()    const { return roles_; }
    MembersSection*  members()  const { return members_; }
    InvitesSection*  invites()  const { return invites_; }
    ReflexesSection* reflexes() const { return reflexes_; }
    PlexusSection*   plexus()   const { return plexus_; }
    /** @return Settings › Plexus › Hubs. */
    HubSection*      hubs()     const { return hubs_; }
    /** @return Settings › Plexus's tabs. */
    PlexusTabs*      plexusTabs() const { return plexusTabs_; }
    AuditLogSection* auditLog() const { return auditLog_; }
    LimitsSection*   limits()   const { return limits_; }
    SecuritySection* security() const { return security_; }
    ExpressionsSection* expressions() const { return expressions_; }
    TemplateSection* templates() const { return templates_; }
    ServerProfileSection* profile() const { return profile_; }

    /** @brief The server's profile as it is now, for the owner's Server profile section. */
    void setServerProfile(const QString& name, const QString& motd, const QString& stillBase64, const QString& gifBase64);

    /** @brief The sections, for opening the page at one. */
    enum class Section { Channels, Roles, Members, Invites, Reflexes, Plexus, Security, AuditLog, Limits, Expressions, Template, ServerProfile };

    /** @brief Shows a section, if this account may see it. */
    void showSection(Section section);

    /** @brief Asks before closing while a section has changes not yet saved. */
    bool canClose() override;

signals:
    /** @brief See ChannelsSection::requestChannelUpdate(). */
    void requestChannelUpdate(const QByteArray& payload);

    /** @brief See RolesSection::requestRoleManage(). */
    void requestRoleManage(const QJsonObject& body);

    /** @brief See MembersSection::requestUserAction(). */
    void requestUserAction(const QString& action, quint64 userId, const QString& roleId);

    /** @brief See InvitesSection::requestInvite(). */
    void requestInvite(int hours);

    /** @brief See MembersSection::requestTimeout(). */
    void requestTimeout(quint64 userId, int seconds, const QString& reason);

    /** @brief See InvitesSection::requestInvitePause(). */
    void requestInvitePause(int minutes);

    /** @brief See InvitesSection::requestInviteResume(). */
    void requestInviteResume();

    /** @brief See InvitesSection::requestInvitePauseState(). */
    void requestInvitePauseState();

    /** @brief See InvitesSection::requestInviteList(). */
    void requestInviteList();

    /** @brief See InvitesSection::requestInviteRevoke(). */
    void requestInviteRevoke(const QString& code);

    /** @brief See AuditLogSection::requestAuditLog(). */
    void requestAuditLog(const QJsonObject& query);

    /** @brief See PlexusSection::requestPlexus(). */
    void requestPlexus(Magic magic, const QJsonObject& body);

    /** @brief See HubSection::requestHub(). */
    void requestHub(Magic magic, const QJsonObject& body);

    /** @brief See LimitsSection::requestSettings(). */
    void requestSettings();

    /** @brief See LimitsSection::requestSettingUpdate(). */
    void requestSettingUpdate(const QString& name, int value);

    /** @brief See ServerProfileSection::requestSave(). */
    void requestServerProfileSave(const QJsonObject& changes);

    /** @brief The emoji and stickers section adds one: see Magic::ExpressionAdd. */
    void requestExpressionAdd(const QString& kind, const QString& name, const QString& imageBase64);
    /** @brief It renames one. */
    void requestExpressionRename(quint64 id, const QString& name);
    /** @brief It removes one. */
    void requestExpressionDelete(quint64 id);

protected:
    /** @brief Re-reads the list's names after a language switch. */
    void retranslate() override;

private:
    /** @brief The login. */
    synapsys::session::ClientSession* session_;

    ChannelsSection* channels_ = nullptr;
    RolesSection*    roles_    = nullptr;
    MembersSection*  members_  = nullptr;
    InvitesSection*  invites_  = nullptr;
    ReflexesSection* reflexes_ = nullptr;
    PlexusSection*   plexus_   = nullptr;
    HubSection*      hubs_     = nullptr;
    PlexusTabs*      plexusTabs_ = nullptr;
    AuditLogSection* auditLog_ = nullptr;
    LimitsSection*   limits_   = nullptr;
    SecuritySection* security_ = nullptr;
    ExpressionsSection* expressions_ = nullptr;
    TemplateSection* templates_ = nullptr;
    ServerProfileSection* profile_ = nullptr;

    /** @brief Over the search field: the server's badge, its name and "Server settings". */
    QLabel* badge_    = nullptr;
    QLabel* name_     = nullptr;
    QLabel* subtitle_ = nullptr;
    QString serverName_;
    QString serverIcon_;

    /** @brief Draws the badge again, for a new name, picture or screen. */
    void refreshBadge();

    int channelsSection_ = -1;
    int rolesSection_    = -1;
    int membersSection_  = -1;
    int invitesSection_  = -1;
    int reflexesSection_ = -1;
    int plexusSection_   = -1;
    int auditLogSection_ = -1;
    int limitsSection_ = -1;
    int securitySection_ = -1;
    int expressionsSection_ = -1;
    int templateSection_ = -1;
    int profileSection_ = -1;

    /** @brief True once leaving without saving was confirmed, so the next close goes through. */
    bool leaveConfirmed_ = false;
};
