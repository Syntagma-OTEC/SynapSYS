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
#include "src/ui/pages/server/PlexusDialogs.h"

#include <QComboBox>
#include <QDateTime>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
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

HubMoveDialog* HubSection::moveDialog() const {
    return moveDialog_.data();
}

void HubSection::setMoveTargets(const QVector<QPair<QString, QString>>& targets) {
    if (targets == moveTargets_) return;
    moveTargets_ = targets;
    if (!moveDialog_) return;
    QVector<HubMoveDialog::Target> list;
    for (const auto& [fp, alias] : targets) list.append({ fp, alias });
    moveDialog_->setTargets(list);
}

void HubSection::setAllowed(bool allowed) {
    allowed_ = allowed;
    if (allowed && wanted() && stale_) fetch();
}

void HubSection::setCountWanted(bool wanted) {
    countWanted_ = wanted;
    if (wanted && allowed_ && stale_) fetch();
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
        footerCommands_->setText(QStringLiteral("/plexus hub list | new | invite | accept | decline | leave | remove-server | close | channel | role | kick"
                                                " | ban | status"));
        if (event) rebuild();
    }
    if (event) QWidget::changeEvent(event);
}

void HubSection::onConnectionEnded() {
    stale_ = true;
    moveAsked_.clear();
    if (moveDialog_) moveDialog_->setBusy(false);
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
    // Moves (17g-6d).
    if (word == QLatin1String("MOVING")) return tr("error.hubMoving");
    if (word == QLatin1String("MOVED")) return tr("error.hubMovedAway");
    if (word == QLatin1String("MOVE_PENDING")) return tr("error.hubMovePending");
    if (word == QLatin1String("PEER_UNREACHABLE")) return tr("error.hubMoveUnreachable");
    if (word == QLatin1String("TOO_LARGE")) return tr("error.hubMoveTooLarge");
    if (word == QLatin1String("MOVE_FAILED_REFUSED")) return tr("error.hubMoveRefused");
    if (word == QLatin1String("MOVE_FAILED_CANCELLED")) return tr("error.hubMoveCancelled");
    if (word == QLatin1String("MOVE_FAILED_STALLED")) return tr("error.hubMoveStalled");
    if (word == QLatin1String("MOVE_FAILED_LIMITS")) return tr("error.hubMoveTooLarge");
    if (word == QLatin1String("MOVE_FAILED_INVALID")) return tr("error.hubMoveInvalid");
    if (word == QLatin1String("MOVE_FAILED_COLLISION")) return tr("error.hubMoveCollision");
    if (word.startsWith(QLatin1String("MOVE_FAILED"))) return tr("error.hubMoveFailed");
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
    const QString error = hubwire::moveErrorWord(obj);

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
            if (wanted()) fetch();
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
        case MAGIC_HUB_ADMIN_MOVE_RESPONSE: {
            // A start's answer names its target, a cancel's never does (the server echoes what was asked): a cancel of
            // the same hub answered while a start waits is not the start's answer (review).
            const bool start = obj.contains(QLatin1String("target"));
            // A cancel refused NOT_ALLOWED: the switch began (S: too late to cancel); NOT_FOUND: the move ended meanwhile.
            if (!start && !success && (error == QLatin1String("NOT_ALLOWED") || error == QLatin1String("NOT_FOUND"))) {
                lastError_ = error == QLatin1String("NOT_ALLOWED") ? tr("error.hubMoveSwitching") : tr("error.hubMoveNone");
                busy_.clear();
                stale_ = true;
                fetch();
                rebuild();
                return;
            }
            // A start from the Move pop-up is said there; a cancel from the Moves on the page.
            if (start && !moveAsked_.isEmpty() && obj.value(QLatin1String("hub")).toString() == moveAsked_) {
                moveAsked_.clear();
                if (moveDialog_) {
                    moveDialog_->setBusy(false);
                    if (success) moveDialog_->accept();
                    else moveDialog_->showError(errorText(error));
                }
                lastError_ = success || moveDialog_ ? QString() : errorText(error);
            } else {
                lastError_ = success ? QString() : errorText(error);
            }
            busy_.clear();
            stale_ = true;
            fetch();
            rebuild();
            return;
        }
        case MAGIC_HUB_ADMIN_MOVE_ANSWER_RESPONSE:
            // The move went away meanwhile (NOT_FOUND), or a cancel came too late (NOT_ALLOWED with accept false).
            if (!success && error == QLatin1String("NOT_FOUND")) lastError_ = tr("error.hubMoveNone");
            else if (!success && error == QLatin1String("NOT_ALLOWED") && !obj.value(QLatin1String("accept")).toBool(true))
                lastError_ = tr("error.hubMoveSwitching");
            else lastError_ = success ? QString() : errorText(error);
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

void HubSection::openMove(const QString& hubId) {
    if (moveDialog_) return;
    for (const auto& h : admin_.hosted) {
        if (h.hub != hubId) continue;

        // Any linked server announcing hub/v1 (M1: the host's operator), by its alias here.
        QVector<HubMoveDialog::Target> targets;
        for (const auto& [fp, alias] : std::as_const(moveTargets_)) targets.append({ fp, alias });
        auto* dialog = new HubMoveDialog(h.name, targets);
        moveDialog_ = dialog;
        connect(dialog, &HubMoveDialog::moveRequested, this, [this, dialog, hubId](const QString& target) {
            dialog->showError(QString());
            dialog->setBusy(true);
            moveAsked_ = hubId;
            send(MAGIC_HUB_ADMIN_MOVE, QJsonObject{ { "hub", hubId }, { "target", target } });
        });
        synapsys::ui::OverlayOptions options;
        options.heading = false;
        synapsys::ui::Overlay::open(dialog, this, options);
        return;
    }
}

QString HubSection::moveStateText(const QString& state, qint64 done, qint64 total) const {
    const QLocale locale;
    if (state == QLatin1String("asked")) return tr("label.hubMoveAsked");
    if (state == QLatin1String("switching")) return tr("label.hubMoveSwitching");
    // One call: numbers as the language writes them.
    if (total > 0) return tr("label.hubMoveCopyingOf").arg(locale.toString(done), locale.toString(total));
    return tr("label.hubMoveCopying");
}

void HubSection::addMoves(QWidget* host) {
    if (admin_.outgoing.isEmpty() && admin_.incoming.isEmpty()) return;
    auto* heading = words(tr("label.hubMoves").arg(QLocale().toString(admin_.outgoing.size() + admin_.incoming.size())), "hubSectionHeading", host);
    body_->addWidget(heading);
    const QLocale locale;

    // One row: the triquetra, the hub's name, its line, the bar while it copies, the buttons.
    const auto row = [&](const QString& name, const QString& line, const QString& state, qint64 done, qint64 total) {
        auto* box = card("hubMoveRow", host);
        auto* h = new QHBoxLayout(box);
        h->setContentsMargins(14, 12, 14, 12);
        h->setSpacing(12);
        auto* icon = new QLabel(box);
        icon->setFixedSize(20, 20);
        icon->setPixmap(synapsys::ui::iconPixmap(u"plexus", 20, synapsys::theme::ThemeColors::instance().color(QStringLiteral("chip-on-text")),
                                                 devicePixelRatioF()));
        auto* lines = new QVBoxLayout;
        lines->setSpacing(4);
        lines->addWidget(elided(name, "hubRowName", box));
        lines->addWidget(words(line, "hubRowLine", box, true));
        lines->addWidget(words(moveStateText(state, done, total), "hubRowLine", box, true));
        if (state != QLatin1String("asked") && total > 0) {
            auto* bar = new QProgressBar(box);
            bar->setObjectName(QStringLiteral("hubMoveRowProgress"));
            bar->setTextVisible(false);
            bar->setFixedHeight(4);
            bar->setRange(0, 1000);
            bar->setValue(int(std::clamp<qint64>(done * 1000 / total, 0, 1000)));
            lines->addWidget(bar);
        }
        h->addWidget(icon, 0, Qt::AlignTop);
        h->addLayout(lines, 1);
        return std::make_pair(box, h);
    };

    // Going from here: to which server, by whom, which servers cannot follow; Cancel until the switch.
    for (const auto& m : std::as_const(admin_.outgoing)) {
        QStringList gone;
        for (const QString& fp : m.unlinked) {
            // The links' alias (the page's own list), else PEERS', else the fingerprint's start.
            QString alias;
            for (const auto& [targetFp, targetAlias] : std::as_const(moveTargets_))
                if (targetFp == fp) alias = targetAlias;
            if (alias.isEmpty())
                if (const auto s = synapsys::network::PlexusPeersStore::instance().byFingerprint(fp)) alias = s->alias;
            gone << (alias.isEmpty() ? fp.left(8) : alias);
        }
        // One call each: names holding "%2" stay names.
        QString line = (m.by == QLatin1String("owner") ? tr("label.hubMoveOutByOwner") : tr("label.hubMoveOut")).arg(m.alias.isEmpty() ? m.to.left(8) : m.alias);
        if (!gone.isEmpty()) line += QLatin1Char('\n') + tr("label.hubMoveLeaving").arg(gone.join(QStringLiteral(", ")));
        auto [box, h] = row(m.name, line, m.state, m.done, m.total);
        const QString key = hubwire::hubKey(QString(), m.hub) + QStringLiteral("|move");
        auto* cancel = button(tr("button.hubMoveCancel"), "hubDanger", box);
        cancel->setEnabled(!busy_.contains(key) && m.state != QLatin1String("switching"));
        const QString hubId = m.hub;
        connect(cancel, &QPushButton::clicked, this, [this, hubId, key] {
            busy_.insert(key);
            send(MAGIC_HUB_ADMIN_MOVE, QJsonObject{ { "hub", hubId }, { "cancel", true } });
            rebuild();
        });
        h->addWidget(cancel, 0, Qt::AlignVCenter);
        body_->addWidget(box);
    }

    // Asked to come here: from which server, how large; Accept or Decline, then Cancel until the switch.
    for (const auto& m : std::as_const(admin_.incoming)) {
        const QString from = m.hostAlias.isEmpty() ? m.hostFp.left(8) : m.hostAlias;
        // One call: names and numbers as they are.
        QString line = tr("label.hubMoveIn").arg(from, locale.toString(m.members), locale.toString(m.posts),
                                                 locale.formattedDataSize(m.bytes));
        // Servers of the hub with no link to this one: they leave it when it comes here.
        QStringList gone;
        for (const QString& fp : m.unlinked) {
            QString alias;
            for (const auto& [targetFp, targetAlias] : std::as_const(moveTargets_))
                if (targetFp == fp) alias = targetAlias;
            if (alias.isEmpty())
                if (const auto s = synapsys::network::PlexusPeersStore::instance().byFingerprint(fp)) alias = s->alias;
            gone << (alias.isEmpty() ? fp.left(8) : alias);
        }
        if (!gone.isEmpty()) line += QLatin1Char('\n') + tr("label.hubMoveLeaving").arg(gone.join(QStringLiteral(", ")));
        auto [box, h] = row(m.name, line, m.state, m.done, m.total);
        const QString key = hubwire::hubKey(m.hostFp, m.hub) + QStringLiteral("|move");
        const QString hostFp = m.hostFp, hubId = m.hub;
        const auto answer = [this, hostFp, hubId, key](bool accept) {
            busy_.insert(key);
            send(MAGIC_HUB_ADMIN_MOVE_ANSWER, QJsonObject{ { "hostFp", hostFp }, { "hub", hubId }, { "accept", accept } });
            rebuild();
        };
        if (m.state == QLatin1String("asked")) {
            auto* decline = button(tr("button.hubDecline"), "hubDecline", box);
            auto* accept = button(tr("button.hubAccept"), "hubAccept", box);
            decline->setEnabled(!busy_.contains(key));
            accept->setEnabled(!busy_.contains(key));
            connect(decline, &QPushButton::clicked, this, [answer] { answer(false); });
            connect(accept, &QPushButton::clicked, this, [answer] { answer(true); });
            h->addWidget(decline, 0, Qt::AlignVCenter);
            h->addWidget(accept, 0, Qt::AlignVCenter);
        } else {
            auto* cancel = button(tr("button.hubMoveCancel"), "hubDanger", box);
            cancel->setEnabled(!busy_.contains(key) && m.state != QLatin1String("switching"));
            connect(cancel, &QPushButton::clicked, this, [answer] { answer(false); });
            h->addWidget(cancel, 0, Qt::AlignVCenter);
        }
        body_->addWidget(box);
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

void HubSection::confirm(const QString& objectName, const QString& title, const QString& text, const QString& confirmText,
                         std::function<void()> onYes) {
    auto* dialog = new PlexusConfirmDialog(objectName, title, text, confirmText);
    confirmDialog_ = dialog;
    connect(dialog, &QDialog::accepted, this, [onYes = std::move(onYes)] { onYes(); });
    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, this, options);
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

    // MOVES · n first (17g-6d): what waits for this operator's answer, and what runs.
    addMoves(host);
    const bool movesShown = !admin_.outgoing.isEmpty() || !admin_.incoming.isEmpty();

    const auto heading = [&](const QString& text, bool first) {
        auto* l = words(text, "hubSectionHeading", host);
        l->setContentsMargins(0, first ? 0 : 4, 0, 0);
        body_->addWidget(l);
    };

    // INVITES · n: Decline or Accept each.
    if (!admin_.invites.isEmpty()) {
        heading(tr("label.hubInvites").arg(admin_.invites.size()), !movesShown);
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
        heading(tr("label.hubTakingPart").arg(admin_.taking.size()), admin_.invites.isEmpty() && !movesShown);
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
                // Every member of this server goes with it (17h-fix): asked first.
                // One call each: a name holding "%2" stays a name.
                confirm(QStringLiteral("hubLeaveDialog"), tr("label.hubLeaveTitle").arg(t.name),
                        tr("label.hubLeaveText").arg(QLocale().toString(t.localMembers)), tr("button.hubLeaveConfirm"), [this, t, key] {
                            busy_.insert(key);
                            send(MAGIC_HUB_WITHDRAW, QJsonObject{ { "hostFp", t.hostFp }, { "hub", t.hub } });
                            rebuild();
                        });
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
            admin_.invites.isEmpty() && admin_.taking.isEmpty() && !movesShown);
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
        // While it moves the hub is read-only (M3): no channel changes, no close; the Moves above say how far it is.
        const bool moving = std::any_of(admin_.outgoing.begin(), admin_.outgoing.end(), [&](const auto& m) { return m.hub == hub.hub; });
        close->setEnabled(!moving && !busy_.contains(key));
        channels->setEnabled(!moving);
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
                const bool invited = s.state == QLatin1String("invited");
                const QString hubName = hub.name;
                connect(remove, &QPushButton::clicked, this, [this, hubId, fp, rowKey, invited, alias, hubName] {
                    const auto go = [this, hubId, fp, rowKey] {
                        busy_.insert(rowKey);
                        send(MAGIC_HUB_REMOVE_SERVER, QJsonObject{ { "hub", hubId }, { "fp", fp } });
                        rebuild();
                    };
                    // An invite only is withdrawn at once; a server taking part takes its members out with it (17h-fix): asked first.
                    if (invited) return go();
                    // One call: names holding "%2" stay names.
                    confirm(QStringLiteral("hubRemoveServerDialog"), tr("label.hubRemoveServerTitle").arg(alias, hubName),
                            tr("label.hubRemoveServerText").arg(alias), tr("button.hubRemoveServerConfirm"), go);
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

        // Move it to another server (17g-6d), under the invite as a row of its own: the card's head keeps its width.
        auto* moveRow = new QFrame(servers);
        moveRow->setObjectName(QStringLiteral("hubServerRow"));
        moveRow->setMinimumHeight(36);
        auto* mh = new QHBoxLayout(moveRow);
        mh->setContentsMargins(0, 2, 0, 2);
        mh->setSpacing(8);
        auto* moveLead = words(moving ? tr("label.hubMoveRunning") : tr("label.hubMoveServer"), "hubServerLine", moveRow, true);
        auto* move = button(tr("button.hubMove"), "hubRaised", moveRow);
        move->setEnabled(!moving && !busy_.contains(key));
        move->setAccessibleName(tr("label.hubMoveServer"));
        connect(move, &QPushButton::clicked, this, [this, hubId] { openMove(hubId); });
        mh->addWidget(moveLead, 1, Qt::AlignVCenter);
        mh->addWidget(move, 0, Qt::AlignVCenter);
        list->addWidget(moveRow);
        v->addWidget(servers);
        body_->addWidget(box);
    }
}
