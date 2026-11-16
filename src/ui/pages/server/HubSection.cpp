/**
 * @file HubSection.cpp
 * @brief Implementation of HubSection.h.
 * @author SashexSRB
 */

#include "HubSection.h"

#include "src/network/PlexusPeersStore.h"
#include "src/network/SecureProtocol.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/components/elements/Hub/HubBadgeIcon.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/server/HubDialogs.h"

#include <QComboBox>
#include <QDateTime>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace synapsys::controller;

namespace {
    QLabel* words(const QString& text, const char* name, QWidget* parent, bool wrap = false) {
        auto* l = synapsys::ui::plainLabel(new QLabel(text, parent));
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(wrap);
        if (wrap) l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        return l;
    }

    /** @return A name on one line, cut short with an ellipsis where the room ends. */
    QLabel* elided(const QString& text, const char* name, QWidget* parent) {
        auto* l = new ElidedLabel(parent);
        l->setObjectName(QLatin1String(name));
        l->setFullText(text);
        l->setToolTip(synapsys::ui::plainToolTip(text));
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        return l;
    }

    QFrame* card(const char* name, QWidget* parent) {
        auto* f = new QFrame(parent);
        f->setObjectName(QLatin1String(name));
        f->setAttribute(Qt::WA_StyledBackground, true);
        return f;
    }

    /** @return A button of the page, styled by @p name (template.qss, board HubSettings). */
    QPushButton* button(const QString& text, const char* name, QWidget* parent) {
        auto* b = new QPushButton(text, parent);
        b->setObjectName(QLatin1String(name));
        b->setCursor(Qt::PointingHandCursor);
        b->setAutoDefault(false);
        return b;
    }

    /** @return A server's key and icon for its badge: this server's, a linked one's from PEERS; empty otherwise. */
    QPair<QByteArray, QString> badgeOf(const QString& fp, const QByteArray& ownKey) {
        if (fp.isEmpty()) return { ownKey, QString() };
        if (const auto s = synapsys::network::PlexusPeersStore::instance().byFingerprint(fp)) return { s->key, s->iconHash };
        return {};
    }
}

HubSection::HubSection(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("hubSection"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(14);

    auto* body = new QWidget(this);
    body->setObjectName(QStringLiteral("hubSectionBody"));
    body_ = new QVBoxLayout(body);
    body_->setContentsMargins(0, 0, 0, 0);
    body_->setSpacing(8);
    v->addWidget(body);
    v->addStretch(1);

    // The console's commands, as the links' page has them.
    auto* footer = card("hubFooter", this);
    auto* f = new QHBoxLayout(footer);
    f->setContentsMargins(12, 10, 12, 10);
    f->setSpacing(10);
    footerLead_ = words(QString(), "hubFooterText", footer);
    footerCommands_ = words(QString(), "hubFooterCommands", footer, true);
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPixelSize(synapsys::theme::textSize(synapsys::theme::Text::Meta));
    footerCommands_->setFont(mono);
    footerCommands_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    f->addWidget(footerLead_, 0, Qt::AlignTop);
    f->addWidget(footerCommands_, 1);
    v->addWidget(footer);

    changeEvent(nullptr);
}

HubNewDialog* HubSection::newDialog() const {
    return newDialog_.data();
}

HubChannelsDialog* HubSection::channelsDialog() const {
    return channelsDialog_.data();
}

HubRolesDialog* HubSection::rolesDialog() const {
    return rolesDialog_.data();
}

void HubSection::setAllowed(bool allowed) {
    allowed_ = allowed;
    if (allowed && isVisible() && stale_) fetch();
}

void HubSection::setHomeName(const QString& home) {
    if (home == home_) return;
    home_ = home;
    rebuild();
}

void HubSection::setInvitable(const QStringList& aliases) {
    if (aliases == invitable_) return;
    invitable_ = aliases;
    rebuild();
}

int HubSection::count() const {
    return int(admin_.invites.size() + admin_.taking.size() + admin_.hosted.size());
}

void HubSection::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (allowed_ && stale_) fetch();
}

void HubSection::changeEvent(QEvent* event) {
    if (!event || event->type() == QEvent::LanguageChange) {
        footerLead_->setText(tr("label.hubConsole"));
        footerCommands_->setText(QStringLiteral("/plexus hub new | invite | accept | decline | leave | remove-server | close | channel | role | kick"
                                                " | ban | status"));
        if (event) rebuild();
    }
    if (event) QWidget::changeEvent(event);
}

void HubSection::onConnectionEnded() {
    stale_ = true;
    if (rolesDialog_) rolesDialog_->onConnectionEnded();
    fetching_ = false;
    busy_.clear();
    if (newDialog_) newDialog_->setBusy(false);
}

void HubSection::fetch() {
    if (fetching_ || !allowed_) return;
    fetching_ = true;
    send(MAGIC_HUB_ADMIN_FETCH, QJsonObject());
}

void HubSection::send(quint32 magic, const QJsonObject& body) {
    emit requestHub(magic, body);
}

QString HubSection::errorText(const QString& word) const {
    if (word == QLatin1String("HUBS_FULL")) return tr("error.hubsFull").arg(admin_.maxHosted);
    if (word == QLatin1String("SERVERS_FULL")) return tr("error.hubServersFull");
    if (word == QLatin1String("NOT_LINKED")) return tr("error.hubNotLinked");
    if (word == QLatin1String("NOT_SUPPORTED")) return tr("error.hubNotSupported");
    if (word == QLatin1String("TOO_LONG") || word == QLatin1String("INVALID_FORMAT")) return tr("error.hubInvalid");
    if (word == QLatin1String("NO_PERMISSION")) return tr("error.hubNoPermission");
    if (word == QLatin1String("NOT_ALLOWED")) return tr("error.hubNotAllowedHere");
    if (word == QLatin1String("RATE_LIMITED")) return tr("error.hubSlowDown");
    // One call: a word holding "%2" stays a word.
    return tr("error.hubSettingsOther").arg(word.isEmpty() ? QStringLiteral("SERVER_ERROR") : word);
}

QString HubSection::agoText(qint64 ms) const {
    if (ms <= 0) return {};
    const qint64 minutes = std::max<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - ms) / 60000);
    if (minutes < 60) return tr("label.hubAgoMinutes").arg(std::max<qint64>(1, minutes));
    if (minutes < 48 * 60) return tr("label.hubAgoHours").arg(minutes / 60);
    return tr("label.hubAgoDays").arg(minutes / (24 * 60));
}

QString HubSection::sinceText(qint64 ms) const {
    return ms > 0 ? QLocale().toString(QDateTime::fromMSecsSinceEpoch(ms).date(), QStringLiteral("d MMM")) : QString();
}

void HubSection::onFrame(quint32 magic, const QJsonObject& obj) {
    const bool success = obj.value(QLatin1String("status")).toString() == QLatin1String("success");
    const QString error = hubwire::errorWord(obj.value(QLatin1String("error")));

    // The Hub roles pop-up reads its own answers (17g-6a).
    if (rolesDialog_) rolesDialog_->onFrame(magic, obj);
    switch (magic) {
        case MAGIC_HUB_ADMIN_FETCH_RESPONSE:
            fetching_ = false;
            if (!success) {
                lastError_ = errorText(error);
                rebuild();
                return;
            }
            lastError_.clear();
            stale_ = false;
            admin_ = hubwire::parseAdmin(obj);
            busy_.clear();
            rebuild();
            emit countChanged(count());
            // Back after a lost connection: the Hub roles pop-up asks again, while its hub is still hosted here.
            if (rolesDialog_ && rolesDialog_->isStale()
                && std::any_of(admin_.hosted.begin(), admin_.hosted.end(), [&](const auto& h) { return h.hub == rolesDialog_->hubId(); }))
                rolesDialog_->start();
            if (channelsDialog_)
                for (const auto& h : admin_.hosted)
                    if (h.hub == channelsDialog_->hubId()) channelsDialog_->setChannels(h.channels);
            return;
        case MAGIC_HUB_ADMIN_CHANGED:
            stale_ = true;
            if (isVisible()) fetch();
            return;
        case MAGIC_HUB_NEW_RESPONSE:
            if (newDialog_) {
                newDialog_->setBusy(false);
                if (success) newDialog_->accept();
                else newDialog_->showError(errorText(error));
            }
            fetch();
            return;
        case MAGIC_HUB_CHANNEL_RESPONSE:
            if (channelsDialog_) channelsDialog_->showError(success ? QString() : errorText(error));
            fetch();
            return;
        case MAGIC_HUB_INVITE_RESPONSE:
        case MAGIC_HUB_ANSWER_RESPONSE:
        case MAGIC_HUB_WITHDRAW_RESPONSE:
        case MAGIC_HUB_REMOVE_SERVER_RESPONSE:
        case MAGIC_HUB_CLOSE_RESPONSE:
        case MAGIC_HUB_MAY_JOIN_RESPONSE:
            lastError_ = success ? QString() : errorText(error);
            busy_.clear();
            stale_ = true;
            fetch();
            rebuild();
            return;
        default:
            return;
    }
}

void HubSection::openNew() {
    if (newDialog_) return;
    auto* dialog = new HubNewDialog;
    newDialog_ = dialog;
    connect(dialog, &HubNewDialog::createRequested, this, [this, dialog](const QString& name, const QString& description) {
        dialog->showError(QString());
        dialog->setBusy(true);
        send(MAGIC_HUB_NEW, QJsonObject{ { "name", name }, { "description", description } });
    });
    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, this, options);
}

void HubSection::openChannels(const QString& hubId) {
    if (channelsDialog_) return;
    for (const auto& h : admin_.hosted) {
        if (h.hub != hubId) continue;
        auto* dialog = new HubChannelsDialog(h.hub, h.name);
        channelsDialog_ = dialog;
        dialog->setOperator(true);
        dialog->setChannels(h.channels);
        connect(dialog, &HubChannelsDialog::channelRequested, this, [this](const QJsonObject& body) { send(MAGIC_HUB_CHANNEL, body); });
        synapsys::ui::OverlayOptions options;
        options.heading = false;
        synapsys::ui::Overlay::open(dialog, this, options);
        return;
    }
}

void HubSection::openRoles(const QString& hubId) {
    if (rolesDialog_) return;
    for (const auto& h : admin_.hosted) {
        if (h.hub != hubId) continue;
        auto* dialog = new HubRolesDialog(h.hub, h.name);
        rolesDialog_ = dialog;
        connect(dialog, &HubRolesDialog::request, this, [this](quint32 magic, const QJsonObject& body) { send(magic, body); });
        synapsys::ui::OverlayOptions options;
        options.heading = false;
        synapsys::ui::Overlay::open(dialog, this, options);
        dialog->start();
        return;
    }
}

void HubSection::confirmClose(const QString& hubId) {
    if (closeDialog_) return;
    for (const auto& h : admin_.hosted) {
        if (h.hub != hubId) continue;
        auto* dialog = new HubCloseDialog(h.name, int(h.servers.size()), h.members);
        closeDialog_ = dialog;
        connect(dialog, &QDialog::accepted, this, [this, hubId] {
            busy_.insert(hubwire::hubKey(QString(), hubId));
            send(MAGIC_HUB_CLOSE, QJsonObject{ { "hub", hubId } });
            rebuild();
        });
        synapsys::ui::OverlayOptions options;
        options.heading = false;
        synapsys::ui::Overlay::open(dialog, this, options);
        return;
    }
}

void HubSection::rebuild() {
    while (QLayoutItem* item = body_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        if (QLayout* l = item->layout()) delete l;
        delete item;
    }
    QWidget* host = body_->parentWidget();
    const QLocale locale;

    if (!lastError_.isEmpty()) body_->addWidget(words(lastError_, "hubSectionError", host, true));

    const auto heading = [&](const QString& text, bool first) {
        auto* l = words(text, "hubSectionHeading", host);
        l->setContentsMargins(0, first ? 0 : 4, 0, 0);
        body_->addWidget(l);
    };

    // INVITES · n: Decline or Accept each.
    if (!admin_.invites.isEmpty()) {
        heading(tr("label.hubInvites").arg(admin_.invites.size()), true);
        for (const auto& i : admin_.invites) {
            auto* row = card("hubInviteRow", host);
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(14, 12, 14, 12);
            h->setSpacing(12);
            auto* icon = new QLabel(row);
            icon->setFixedSize(20, 20);
            icon->setPixmap(synapsys::ui::iconPixmap(u"plexus", 20, synapsys::theme::ThemeColors::instance().color(QStringLiteral("chip-on-text")),
                                                     devicePixelRatioF()));
            auto* lines = new QVBoxLayout;
            lines->setSpacing(2);
            lines->addWidget(elided(i.name, "hubRowName", row));
            // One call: a name holding "%2" stays a name.
            lines->addWidget(words(tr("label.hubInviteLine").arg(i.hostAlias, locale.toString(i.servers), agoText(i.invitedAt)), "hubRowLine", row, true));
            const QString key = hubwire::hubKey(i.hostFp, i.hub);
            auto* decline = button(tr("button.hubDecline"), "hubDecline", row);
            auto* accept = button(tr("button.hubAccept"), "hubAccept", row);
            decline->setEnabled(!busy_.contains(key));
            accept->setEnabled(!busy_.contains(key));
            connect(decline, &QPushButton::clicked, this, [this, i, key] {
                busy_.insert(key);
                send(MAGIC_HUB_ANSWER, QJsonObject{ { "hostFp", i.hostFp }, { "hub", i.hub }, { "accept", false } });
                rebuild();
            });
            connect(accept, &QPushButton::clicked, this, [this, i, key] {
                busy_.insert(key);
                send(MAGIC_HUB_ANSWER, QJsonObject{ { "hostFp", i.hostFp }, { "hub", i.hub }, { "accept", true } });
                rebuild();
            });
            h->addWidget(icon, 0, Qt::AlignVCenter);
            h->addLayout(lines, 1);
            h->addWidget(decline, 0, Qt::AlignVCenter);
            h->addWidget(accept, 0, Qt::AlignVCenter);
            body_->addWidget(row);
        }
    }

    // TAKING PART · n: "Members may join" and Leave hub each.
    if (!admin_.taking.isEmpty()) {
        heading(tr("label.hubTakingPart").arg(admin_.taking.size()), admin_.invites.isEmpty());
        for (const auto& t : admin_.taking) {
            auto* row = card("hubTakingRow", host);
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(14, 10, 14, 10);
            h->setSpacing(12);
            auto* badge = new HubBadgeIcon(20, 5, row);
            const auto b = badgeOf(t.hostFp, ownKey_);
            badge->setServer(t.hostAlias, b.first, b.second);
            auto* lines = new QVBoxLayout;
            lines->setSpacing(2);
            lines->addWidget(elided(t.name, "hubRowName", row));
            lines->addWidget(words(tr("label.hubTakingLine").arg(t.hostAlias, locale.toString(t.servers), locale.toString(t.localMembers)),
                                   "hubRowLine", row, true));
            const QString key = hubwire::hubKey(t.hostFp, t.hub);
            auto* mayLabel = words(tr("label.hubMembersMayJoin"), "hubMayJoinLabel", row);
            auto* may = new ToggleSwitch(row);
            may->setObjectName(QStringLiteral("hubMayJoin"));
            may->setCheckable(true);
            may->setChecked(t.mayJoin);
            // One call: a name holding "%2" stays a name.
            may->setAccessibleName(tr("label.hubMembersMayJoinIn").arg(t.name));
            may->setEnabled(!busy_.contains(key));
            connect(may, &QAbstractButton::toggled, this, [this, t, key](bool on) {
                busy_.insert(key);
                send(MAGIC_HUB_MAY_JOIN, QJsonObject{ { "hostFp", t.hostFp }, { "hub", t.hub }, { "on", on } });
            });
            auto* leave = button(tr("button.hubLeave"), "hubDanger", row);
            leave->setEnabled(!busy_.contains(key));
            connect(leave, &QPushButton::clicked, this, [this, t, key] {
                busy_.insert(key);
                send(MAGIC_HUB_WITHDRAW, QJsonObject{ { "hostFp", t.hostFp }, { "hub", t.hub } });
                rebuild();
            });
            h->addWidget(badge, 0, Qt::AlignVCenter);
            h->addLayout(lines, 1);
            h->addWidget(mayLabel, 0, Qt::AlignVCenter);
            h->addWidget(may, 0, Qt::AlignVCenter);
            h->addWidget(leave, 0, Qt::AlignVCenter);
            body_->addWidget(row);
        }
    }

    // HOSTED HERE · n OF max: a card each, its servers under it, and who may be invited.
    heading(tr("label.hubHostedHere").arg(locale.toString(admin_.hosted.size()), locale.toString(admin_.maxHosted)),
            admin_.invites.isEmpty() && admin_.taking.isEmpty());
    if (admin_.hosted.isEmpty()) body_->addWidget(words(tr("label.hubNoneHosted"), "hubRowLine", host, true));
    for (const auto& hub : admin_.hosted) {
        auto* box = card("hubHostedCard", host);
        auto* v = new QVBoxLayout(box);
        v->setContentsMargins(14, 12, 14, 12);
        v->setSpacing(10);
        auto* top = new QHBoxLayout;
        top->setSpacing(12);
        auto* badge = new HubBadgeIcon(20, 5, box);
        badge->setServer(home_, ownKey_, QString());
        auto* lines = new QVBoxLayout;
        lines->setSpacing(2);
        lines->addWidget(elided(hub.name, "hubRowName", box));
        lines->addWidget(words(tr("label.hubHostedLine").arg(locale.toString(hub.servers.size()), locale.toString(hub.members),
                                                             locale.toString(admin_.maxMembers), locale.toString(hub.channels.size())),
                               "hubRowLine", box, true));
        const QString key = hubwire::hubKey(QString(), hub.hub);
        auto* roles = button(tr("button.hubRoles"), "hubPlain", box);
        auto* channels = button(tr("button.hubChannels"), "hubPlain", box);
        auto* close = button(tr("button.hubClose"), "hubDanger", box);
        close->setEnabled(!busy_.contains(key));
        const QString hubId = hub.hub;
        connect(roles, &QPushButton::clicked, this, [this, hubId] { openRoles(hubId); });
        connect(channels, &QPushButton::clicked, this, [this, hubId] { openChannels(hubId); });
        connect(close, &QPushButton::clicked, this, [this, hubId] { confirmClose(hubId); });
        top->addWidget(badge, 0, Qt::AlignVCenter);
        top->addLayout(lines, 1);
        top->addWidget(roles, 0, Qt::AlignVCenter);
        top->addWidget(channels, 0, Qt::AlignVCenter);
        top->addWidget(close, 0, Qt::AlignVCenter);
        v->addLayout(top);

        auto* servers = new QWidget(box);
        servers->setObjectName(QStringLiteral("hubHostedServers"));
        auto* list = new QVBoxLayout(servers);
        list->setContentsMargins(32, 0, 0, 0);
        list->setSpacing(0);
        QStringList inHub;
        for (const auto& s : hub.servers) {
            auto* row = new QFrame(servers);
            row->setObjectName(QStringLiteral("hubServerRow"));
            row->setMinimumHeight(36);
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 2, 0, 2);
            h->setSpacing(10);
            const QString alias = s.fp.isEmpty() ? home_ : s.alias;
            inHub << alias;
            auto* rowBadge = new HubBadgeIcon(16, 4, row);
            const auto b = badgeOf(s.fp, ownKey_);
            rowBadge->setServer(alias, b.first, b.second);
            const QString shown = s.state == QLatin1String("host") ? tr("label.hubServerHost").arg(alias) : alias;
            auto* name = elided(shown, "hubServerName", row);
            name->setFixedWidth(140);
            name->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
            const QString sub = s.state == QLatin1String("host") ? tr("label.hubServerMembers").arg(locale.toString(s.members))
                              : s.state == QLatin1String("invited") ? tr("label.hubServerInvited").arg(sinceText(s.since))
                              : tr("label.hubServerAccepted").arg(locale.toString(s.members), sinceText(s.since));
            auto* subLabel = words(sub, "hubServerLine", row, true);
            h->addWidget(rowBadge, 0, Qt::AlignVCenter);
            h->addWidget(name, 0, Qt::AlignVCenter);
            h->addWidget(subLabel, 1, Qt::AlignVCenter);
            if (s.state != QLatin1String("host")) {
                auto* remove = button(tr("button.hubRemoveServer"), "hubRemove", row);
                const QString fp = s.fp;
                const QString rowKey = key + QLatin1Char('|') + fp;
                remove->setEnabled(!busy_.contains(rowKey));
                connect(remove, &QPushButton::clicked, this, [this, hubId, fp, rowKey] {
                    busy_.insert(rowKey);
                    send(MAGIC_HUB_REMOVE_SERVER, QJsonObject{ { "hub", hubId }, { "fp", fp } });
                    rebuild();
                });
                h->addWidget(remove, 0, Qt::AlignVCenter);
            }
            list->addWidget(row);
        }

        // Invite a linked server: those announcing hub/v1, not in the hub yet.
        QStringList candidates;
        for (const QString& alias : std::as_const(invitable_))
            if (!inHub.contains(alias)) candidates << alias;
        auto* inviteRow = new QFrame(servers);
        inviteRow->setObjectName(QStringLiteral("hubServerRow"));
        inviteRow->setMinimumHeight(36);
        auto* ih = new QHBoxLayout(inviteRow);
        ih->setContentsMargins(0, 2, 0, 2);
        ih->setSpacing(8);
        auto* lead = words(tr("label.hubInviteServer"), "hubServerLine", inviteRow);
        auto* pick = new QComboBox(inviteRow);
        pick->setObjectName(QStringLiteral("hubInvitePick"));
        pick->addItems(candidates);
        pick->setEnabled(!candidates.isEmpty());
        pick->setAccessibleName(lead->text());
        lead->setBuddy(pick);
        auto* invite = button(tr("button.hubSendInvite"), "hubRaised", inviteRow);
        invite->setEnabled(!candidates.isEmpty() && !busy_.contains(key + QStringLiteral("|invite")));
        connect(invite, &QPushButton::clicked, this, [this, hubId, pick, key] {
            if (pick->currentText().isEmpty()) return;
            busy_.insert(key + QStringLiteral("|invite"));
            send(MAGIC_HUB_INVITE, QJsonObject{ { "hub", hubId }, { "alias", pick->currentText() } });
            rebuild();
        });
        ih->addWidget(lead, 0, Qt::AlignVCenter);
        ih->addWidget(pick, 0, Qt::AlignVCenter);
        ih->addWidget(invite, 0, Qt::AlignVCenter);
        ih->addStretch(1);
        if (candidates.isEmpty()) {
            auto* none = words(tr("label.hubNoInvitable"), "hubServerLine", inviteRow, true);
            ih->addWidget(none, 1, Qt::AlignVCenter);
        }
        list->addWidget(inviteRow);
        v->addWidget(servers);
        body_->addWidget(box);
    }
}
