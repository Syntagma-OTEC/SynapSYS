#include "ServerSettingsPage.h"

#include <QCoreApplication>

#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/base/rows/ServerIcon.h"
#include "src/ui/shell/OverlayMessages.h"
#include "AuditLogSection.h"
#include "ChannelsSection.h"
#include "src/ui/base/PlainText.h"
#include "ExpressionsSection.h"
#include "InvitesSection.h"
#include "LimitsSection.h"
#include "MembersSection.h"
#include "PlexusSection.h"
#include "HubSection.h"
#include "PlexusTabs.h"
#include "RolesSection.h"
#include "SecuritySection.h"
#include "ServerProfileSection.h"
#include "TemplateSection.h"
#include "src/ui/pages/settings/server/reflexes/ReflexesSection.h"

#include <QBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

using namespace synapsys::model;

namespace {
    /** @brief The sections' width from which a list sits beside its editor. */
    constexpr int kPanesSideBySide = 640;
}

ServerSettingsPage::ServerSettingsPage(const QString& serverName, QStandardItemModel* channels, AdminUserModel* members,
                                       synapsys::session::ClientSession* session, QWidget* parent)
    : SettingsPage(pageKey(), synapsys::ui::Scope::Session, parent), session_(session) {
    channels_ = new ChannelsSection(channels, session_, members);
    roles_    = new RolesSection(session_);
    roles_->setMembers(members);
    members_  = new MembersSection(members, session_);
    invites_  = new InvitesSection;
    reflexes_ = new ReflexesSection(channels, session_);
    BusyScope::breathe();
    plexus_   = new PlexusSection;
    plexus_->setHomeName(serverName);
    hubs_     = new HubSection;
    hubs_->setHomeName(serverName);
    plexusTabs_ = new PlexusTabs(plexus_, hubs_);
    auditLog_ = new AuditLogSection(members);
    limits_   = new LimitsSection;
    limits_->setOwner(session_ && session_->isOwner());
    security_ = new SecuritySection;
    expressions_ = new ExpressionsSection(session_);
    templates_ = new TemplateSection(session_, channels);
    profile_ = new ServerProfileSection;
    templates_->setServerName(serverName);

    // Whose settings these are, over the search field: as the board draws it.
    auto* header = new QWidget;
    header->setObjectName("navServerHeader");
    auto* headerRow = new QHBoxLayout(header);
    headerRow->setContentsMargins(6, 4, 6, 8);
    headerRow->setSpacing(10);
    badge_ = new QLabel(header);
    badge_->setFixedSize(32, 32);
    auto* names = new QVBoxLayout;
    names->setContentsMargins(0, 0, 0, 0);
    names->setSpacing(0);
    // The server's own name: shown as it is, never as markup.
    name_ = synapsys::ui::plainLabel(new QLabel(header));
    name_->setObjectName("navServerName");
    subtitle_ = new QLabel(tr("label.serverSettingsSubtitle"), header);
    subtitle_->setObjectName("navServerSubtitle");
    names->addWidget(name_);
    names->addWidget(subtitle_);
    headerRow->addWidget(badge_, 0, Qt::AlignVCenter);
    headerRow->addLayout(names, 1);
    names->setAlignment(Qt::AlignVCenter);
    setNavHeader(header);
    setServerName(serverName);
    // A list beside its editor: one under the other once the window is narrow.
    stackWhenNarrow(channels_->panes(), kPanesSideBySide);
    stackWhenNarrow(static_cast<QBoxLayout*>(roles_->layout()), kPanesSideBySide);
    stackWhenNarrow(static_cast<QBoxLayout*>(members_->layout()), kPanesSideBySide);

    // Grouped by what they are about: the server as a whole, people, channels, automation, network, safety.
    addHeading(QT_TR_NOOP("label.navGroupServer"));
    profileSection_  = addSection(profile_, QT_TR_NOOP("label.navServerProfile"), QStringLiteral("id"), QT_TR_NOOP("label.introServerProfile"));
    templateSection_ = addSection(templates_, QT_TR_NOOP("label.navTemplate"), QStringLiteral("export"));
    addHeading(QT_TR_NOOP("label.navGroupPeople"));
    membersSection_  = addSection(members_, QT_TR_NOOP("label.navMembers"), QStringLiteral("members"), QT_TR_NOOP("label.introMembers"));
    rolesSection_    = addSection(roles_, QT_TR_NOOP("label.navRoles"), QStringLiteral("roles"), QT_TR_NOOP("label.introRoles"));
    invitesSection_  = addSection(invites_, QT_TR_NOOP("label.navInvites"), QStringLiteral("ticket"));
    addHeading(QT_TR_NOOP("label.navGroupChannels"));
    channelsSection_ = addSection(channels_, QT_TR_NOOP("label.navChannels"), QStringLiteral("channel-types/text"), QT_TR_NOOP("label.introChannels"));
    expressionsSection_ = addSection(expressions_, QT_TR_NOOP("label.navExpressions"), QStringLiteral("react"));
    addHeading(QT_TR_NOOP("label.navGroupAutomation"));
    reflexesSection_ = addSection(reflexes_, QT_TR_NOOP("label.navReflexes"), QStringLiteral("bolt"));
    // The servers this one is linked with: a wide table, given all the room beside the list.
    addHeading(QT_TR_NOOP("label.navGroupNetwork"));
    plexusSection_   = addSection(plexusTabs_, QT_TR_NOOP("label.navPlexus"), QStringLiteral("plexus"));
    setSectionWide(plexusSection_);
    addHeading(QT_TR_NOOP("label.navGroupSafety"));
    securitySection_ = addSection(security_, QT_TR_NOOP("label.navSecurity"), QStringLiteral("lock"), QT_TR_NOOP("label.introSecurity"));
    auditLogSection_ = addSection(auditLog_, QT_TR_NOOP("label.navAuditLog"), QStringLiteral("history"), QT_TR_NOOP("label.introAuditLog"));
    limitsSection_   = addSection(limits_, QT_TR_NOOP("label.navLimits"), QStringLiteral("database"));

    connect(channels_, &ChannelsSection::requestChannelUpdate, this, &ServerSettingsPage::requestChannelUpdate);
    connect(roles_, &RolesSection::requestRoleManage, this, &ServerSettingsPage::requestRoleManage);
    connect(members_, &MembersSection::requestUserAction, this, &ServerSettingsPage::requestUserAction);
    connect(invites_, &InvitesSection::requestInvite, this, &ServerSettingsPage::requestInvite);
    connect(members_, &MembersSection::requestTimeout, this, &ServerSettingsPage::requestTimeout);
    connect(invites_, &InvitesSection::requestInvitePause, this, &ServerSettingsPage::requestInvitePause);
    connect(invites_, &InvitesSection::requestInviteResume, this, &ServerSettingsPage::requestInviteResume);
    connect(invites_, &InvitesSection::requestInvitePauseState, this, &ServerSettingsPage::requestInvitePauseState);
    connect(invites_, &InvitesSection::requestInviteList, this, &ServerSettingsPage::requestInviteList);
    connect(invites_, &InvitesSection::requestInviteRevoke, this, &ServerSettingsPage::requestInviteRevoke);
    connect(plexus_, &PlexusSection::requestPlexus, this, &ServerSettingsPage::requestPlexus);
    connect(hubs_, &HubSection::requestHub, this, &ServerSettingsPage::requestHub);
    connect(plexus_, &PlexusSection::countChanged, this, [this](const QString& text) { setSectionIntro(plexusSection_, text); });
    connect(auditLog_, &AuditLogSection::requestAuditLog, this, &ServerSettingsPage::requestAuditLog);
    connect(limits_, &LimitsSection::requestSettings, this, &ServerSettingsPage::requestSettings);
    connect(limits_, &LimitsSection::requestSettingUpdate, this, &ServerSettingsPage::requestSettingUpdate);
    connect(expressions_, &ExpressionsSection::requestAdd, this, &ServerSettingsPage::requestExpressionAdd);
    connect(expressions_, &ExpressionsSection::requestRename, this, &ServerSettingsPage::requestExpressionRename);
    connect(expressions_, &ExpressionsSection::requestDelete, this, &ServerSettingsPage::requestExpressionDelete);
    connect(profile_, &ServerProfileSection::requestSave, this, &ServerSettingsPage::requestServerProfileSave);

    updatePermissions();
}

bool ServerSettingsPage::updatePermissions() {
    // The same permissions the server checks for what each section sends.
    const bool in = session_ && session_->isAuthenticated();

    setSectionVisible(channelsSection_, in && (session_->can(ManageChannels) || session_->can(ManagePermissions)));
    setSectionVisible(rolesSection_, in && session_->can(ManageRoles));
    setSectionVisible(membersSection_, in && session_->mayOpenMembersPage());
    // Minting invites, or pausing them against a raid.
    setSectionVisible(invitesSection_, in && (session_->can(CreateInvites) || session_->can(BanMembers)));
    if (in) invites_->setPermissions(session_->can(CreateInvites), session_->can(BanMembers));
    setSectionVisible(reflexesSection_, in && session_->can(ManageReflexes));
    setSectionVisible(auditLogSection_, in && session_->can(ViewAuditLog));
    setSectionVisible(expressionsSection_, in && session_->can(ManageExpressions));
    setSectionVisible(limitsSection_, in && session_->can(Administrator));
    // Links to other servers: an Administrator's or the owner's, as the server holds them.
    const bool linksAllowed = in && session_->can(Administrator);
    setSectionVisible(plexusSection_, linksAllowed);
    plexus_->setAllowed(linksAllowed);
    hubs_->setAllowed(linksAllowed);
    // How the server protects what it holds: its owner's alone, Administrators included out.
    setSectionVisible(securitySection_, in && session_->isOwner());
    // The whole shape of the server at once: its owner's alone, as the server holds it.
    setSectionVisible(templateSection_, in && session_->isOwner());
    // How the server shows itself to everyone, before they sign in too: its owner's alone, as the server holds it.
    setSectionVisible(profileSection_, in && session_->isOwner());
    return hasVisibleSection();
}

void ServerSettingsPage::setServerProfile(const QString& name, const QString& motd, const QString& stillBase64,
                                          const QString& gifBase64) {
    profile_->setProfile(name, motd, stillBase64, gifBase64);
}

void ServerSettingsPage::setServerName(const QString& serverName) {
    serverName_ = serverName;
    name_->setText(serverName);
    templates_->setServerName(serverName);
    plexus_->setHomeName(serverName);
    hubs_->setHomeName(serverName);
    refreshBadge();
}

void ServerSettingsPage::setServerIcon(const QString& iconBase64) {
    serverIcon_ = iconBase64;
    refreshBadge();
}

void ServerSettingsPage::setCodesArmed(bool armed) {
    security_->setCodesArmed(armed);
}

void ServerSettingsPage::refreshBadge() {
    badge_->setPixmap(synapsys::ui::servericon::pixmap({ serverName_, {}, serverIcon_, {} }, badge_->width(), badge_->width() * 9.0 / 32, devicePixelRatioF()));
}

void ServerSettingsPage::showSection(Section section) {
    int index = -1;
    switch (section) {
        case Section::Channels: index = channelsSection_; break;
        case Section::Roles:    index = rolesSection_;    break;
        case Section::Members:  index = membersSection_;  break;
        case Section::Invites:  index = invitesSection_;  break;
        case Section::Reflexes: index = reflexesSection_; break;
        case Section::Plexus:   index = plexusSection_;   break;
        case Section::Security: index = securitySection_; break;
        case Section::AuditLog: index = auditLogSection_; break;
        case Section::Limits:   index = limitsSection_;   break;
        case Section::Expressions: index = expressionsSection_; break;
        case Section::Template: index = templateSection_; break;
        case Section::ServerProfile: index = profileSection_; break;
    }

    if (index >= 0 && isSectionVisible(index)) setCurrentSection(index);
}

bool ServerSettingsPage::canClose() {
    if (leaveConfirmed_ || !hasUnsavedChanges()) return true;

    synapsys::ui::askToConfirm(this, tr("messageBox.unsavedChanges.title"), tr("messageBox.unsavedChanges.body"), [this] {
        leaveConfirmed_ = true;
        requestClose();
    });
    return false;
}

void ServerSettingsPage::retranslate() {
    subtitle_->setText(tr("label.serverSettingsSubtitle"));
    retranslateNav();
}
