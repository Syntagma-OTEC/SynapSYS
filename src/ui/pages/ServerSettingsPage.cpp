#include "ServerSettingsPage.h"

#include <QCoreApplication>

#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/pages/server/AuditLogSection.h"
#include "src/ui/pages/server/ChannelsSection.h"
#include "src/ui/components/elements/ServerBadge/ServerBadge.h"
#include "src/ui/PlainText.h"
#include "src/ui/pages/server/ExpressionsSection.h"
#include "src/ui/pages/server/InvitesSection.h"
#include "src/ui/pages/server/LimitsSection.h"
#include "src/ui/pages/server/MembersSection.h"
#include "src/ui/pages/server/PlexusSection.h"
#include "src/ui/pages/server/HubSection.h"
#include "src/ui/pages/server/PlexusTabs.h"
#include "src/ui/pages/server/RolesSection.h"
#include "src/ui/pages/server/SecuritySection.h"
#include "src/ui/pages/server/ServerProfileSection.h"
#include "src/ui/pages/server/TemplateSection.h"
#include "src/ui/pages/server/reflexes/ReflexesSection.h"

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

    // Grouped by what they are about: the server as a whole, people, channels, automation, safety.
    serverHeading_   = addHeading(tr("label.navGroupServer"));
    profileSection_  = addSection(profile_, tr("label.navServerProfile"), QStringLiteral("id"));
    templateSection_ = addSection(templates_, tr("label.navTemplate"), QStringLiteral("export"));
    peopleHeading_   = addHeading(tr("label.navGroupPeople"));
    membersSection_  = addSection(members_, tr("label.navMembers"), QStringLiteral("members"));
    rolesSection_    = addSection(roles_, tr("label.navRoles"), QStringLiteral("roles"));
    invitesSection_  = addSection(invites_, tr("label.navInvites"), QStringLiteral("ticket"));
    channelsHeading_ = addHeading(tr("label.navGroupChannels"));
    channelsSection_ = addSection(channels_, tr("label.navChannels"), QStringLiteral("channel-types/text"));
    expressionsSection_ = addSection(expressions_, tr("label.navExpressions"), QStringLiteral("react"));
    automationHeading_ = addHeading(tr("label.navGroupAutomation"));
    reflexesSection_ = addSection(reflexes_, tr("label.navReflexes"), QStringLiteral("bolt"));
    // The servers this one is linked with: a wide table, given all the room beside the list.
    networkHeading_  = addHeading(tr("label.navGroupNetwork"));
    plexusSection_   = addSection(plexusTabs_, tr("label.navPlexus"), QStringLiteral("plexus"));
    setSectionWide(plexusSection_);
    safetyHeading_   = addHeading(tr("label.navGroupSafety"));
    securitySection_ = addSection(security_, tr("label.navSecurity"), QStringLiteral("lock"));
    auditLogSection_ = addSection(auditLog_, tr("label.navAuditLog"), QStringLiteral("history"));
    limitsSection_   = addSection(limits_, tr("label.navLimits"), QStringLiteral("database"));
    refreshIntros();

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

void ServerSettingsPage::onConnectionEnded() {
    channels_->onConnectionEnded();
    invites_->onConnectionEnded();
    limits_->onConnectionEnded();
    reflexes_->onConnectionEnded();
    plexus_->onConnectionEnded();
    hubs_->onConnectionEnded();
    profile_->onConnectionEnded();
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
    badge_->setPixmap(synapsys::ui::serverBadge(serverName_, serverIcon_, badge_->width(), devicePixelRatioF()));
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
    if (leaveConfirmed_ || !(channels_->hasUnsavedChanges() || roles_->hasUnsavedChanges() || reflexes_->hasUnsavedChanges()
                             || limits_->hasUnsavedChanges() || profile_->hasUnsavedChanges())) return true;

    synapsys::ui::askToConfirm(this, tr("messageBox.unsavedChanges.title"), tr("messageBox.unsavedChanges.body"), [this] {
        leaveConfirmed_ = true;
        requestClose();
    });
    return false;
}

void ServerSettingsPage::retranslate() {
    setSectionTitle(channelsSection_, tr("label.navChannels"));
    setSectionTitle(rolesSection_, tr("label.navRoles"));
    setSectionTitle(membersSection_, tr("label.navMembers"));
    setSectionTitle(invitesSection_, tr("label.navInvites"));
    setSectionTitle(reflexesSection_, tr("label.navReflexes"));
    setSectionTitle(plexusSection_, tr("label.navPlexus"));
    plexus_->retranslate();
    setSectionTitle(auditLogSection_, tr("label.navAuditLog"));
    setSectionTitle(expressionsSection_, tr("label.navExpressions"));
    setSectionTitle(limitsSection_, tr("label.navLimits"));
    setSectionTitle(securitySection_, tr("label.navSecurity"));
    setSectionTitle(templateSection_, tr("label.navTemplate"));
    setSectionTitle(profileSection_, tr("label.navServerProfile"));
    profile_->retranslate();

    setHeadingText(peopleHeading_, tr("label.navGroupPeople"));
    setHeadingText(channelsHeading_, tr("label.navGroupChannels"));
    setHeadingText(automationHeading_, tr("label.navGroupAutomation"));
    setHeadingText(networkHeading_, tr("label.navGroupNetwork"));
    setHeadingText(safetyHeading_, tr("label.navGroupSafety"));
    setHeadingText(serverHeading_, tr("label.navGroupServer"));
    subtitle_->setText(tr("label.serverSettingsSubtitle"));
    refreshIntros();
    retranslateSearch();
}

void ServerSettingsPage::refreshIntros() {
    // The sections that say what they are for themselves keep their own line.
    setSectionIntro(membersSection_, tr("label.introMembers"));
    setSectionIntro(rolesSection_, tr("label.introRoles"));
    setSectionIntro(channelsSection_, tr("label.introChannels"));
    setSectionIntro(auditLogSection_, tr("label.introAuditLog"));
    setSectionIntro(reflexesSection_, ReflexesSection::introText());
    setSectionIntro(plexusSection_, plexus_->countText());
    setSectionIntro(securitySection_, tr("label.introSecurity"));
    setSectionIntro(profileSection_, tr("label.introServerProfile"));

    // Pages that said what they are for in a line of their own say it here, in their own words.
    setSectionIntro(invitesSection_, QCoreApplication::translate("InvitesSection", "label.inviteSingleUse"));
    setSectionIntro(expressionsSection_, QCoreApplication::translate("ExpressionsSection", "label.expressionsIntro"));
    setSectionIntro(limitsSection_, QCoreApplication::translate("LimitsSection", "label.limitsIntro"));
    setSectionIntro(templateSection_, QCoreApplication::translate("TemplateSection", "label.templateIntro"));
}
