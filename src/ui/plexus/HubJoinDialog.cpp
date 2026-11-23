/**
 * @file HubJoinDialog.cpp
 * @brief Implementation of HubJoinDialog.h.
 * @author SashexSRB
 */

#include "HubJoinDialog.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/rows/ServerIcon.h"
#include "src/ui/base/widgets/Chip.h"
#include "src/ui/base/widgets/FlowLayout.h"
#include "src/ui/base/widgets/ElidedLabel.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
    QLabel* words(const QString& text, const char* name, QWidget* parent, bool wrap = true) {
        auto* l = synapsys::ui::plainLabel(new QLabel(text, parent));
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(wrap);
        if (wrap) l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        return l;
    }

    /** @return A dot and its line, as the board lists what joining shares. */
    QWidget* bullet(const QString& text, QWidget* parent) {
        auto* row = new QWidget(parent);
        row->setObjectName(QStringLiteral("hubJoinShare"));
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);
        auto* dot = new QLabel(row);
        dot->setFixedSize(6, 18);
        const qreal ratio = parent->devicePixelRatioF();
        QPixmap pm(QSize(6, 6) * ratio);
        pm.setDevicePixelRatio(ratio);
        pm.fill(Qt::transparent);
        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-faint")));
            p.drawEllipse(QRectF(0, 0, 6, 6));
        }
        dot->setPixmap(pm);
        h->addWidget(dot, 0, Qt::AlignTop);
        h->addWidget(words(text, "hubJoinShareText", row), 1);
        return row;
    }
}

// One call: a name holding "%2" stays a name.
HubJoinDialog::HubJoinDialog(const Facts& f, QWidget* parent)
    : PopupDialog(QStringLiteral("hubJoinDialog"), tr("label.joinHubTitle").arg(f.hub), true, parent) {
    const QLocale locale;
    QVBoxLayout* v = body();

    // The triquetra in its tile, the title over "Plexus Hub · hosted on [badge] host", and the cross.
    auto* tile = new QLabel(this);
    tile->setObjectName(QStringLiteral("hubJoinTile"));
    tile->setFixedSize(44, 44);
    tile->setAlignment(Qt::AlignCenter);
    tile->setPixmap(synapsys::ui::iconPixmap(u"plexus", 24, synapsys::theme::ThemeColors::instance().color(QStringLiteral("chip-on-text")),
                                             devicePixelRatioF()));
    auto* hosted = new QHBoxLayout;
    hosted->setSpacing(6);
    auto* lead = words(tr("label.joinHubHostedOn"), "hubJoinHosted", this, false);
    auto* badge = new synapsys::ui::ServerIcon(16, 4, this);
    badge->setServer({ f.host, f.hostKey, {}, f.hostIcon });
    auto* host = new ElidedLabel(this);
    host->setObjectName(QStringLiteral("hubJoinHosted"));
    host->setFullText(f.host);
    host->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    hosted->addWidget(lead);
    hosted->addWidget(badge, 0, Qt::AlignVCenter);
    hosted->addWidget(host, 1);
    titleColumn()->addLayout(hosted);
    head()->insertWidget(0, tile, 0, Qt::AlignVCenter);

    if (!f.description.isEmpty()) v->addWidget(words(f.description, "hubJoinDescription", this));

    // Servers, members, channels: a tile each, 8 px apart.
    auto* stats = new QGridLayout;
    stats->setSpacing(8);
    const QVector<QPair<QString, QString>> tiles = [&] {
        QVector<QPair<QString, QString>> t{ { locale.toString(f.servers), tr("label.hubStatServers") },
                                            { locale.toString(f.members), tr("label.hubStatMembers") } };
        if (f.channels >= 0) t.append({ locale.toString(f.channels), tr("label.hubStatChannels") });
        return t;
    }();
    for (int i = 0; i < tiles.size(); ++i) {
        auto* box = new QFrame(this);
        box->setObjectName(QStringLiteral("hubJoinStat"));
        box->setAttribute(Qt::WA_StyledBackground, true);
        auto* b = new QVBoxLayout(box);
        b->setContentsMargins(10, 10, 10, 10);
        b->setSpacing(2);
        b->addWidget(words(tiles[i].first, "hubJoinStatValue", box, false));
        b->addWidget(words(tiles[i].second, "hubJoinStatKey", box, false));
        stats->addWidget(box, 0, i);
        stats->setColumnStretch(i, 1);
    }
    v->addLayout(stats);

    // SERVERS IN THIS HUB: a chip each.
    auto* servers = new QVBoxLayout;
    servers->setSpacing(6);
    servers->addWidget(words(tr("label.hubServersIn"), "hubJoinHeading", this, false));
    auto* chips = new QWidget(this);
    chips->setObjectName(QStringLiteral("hubJoinChips"));
    auto* flow = new FlowLayout(chips, 6);
    flow->setContentsMargins(0, 0, 0, 0);
    for (const Server& s : f.chips) {
        auto* round = new synapsys::ui::ServerIcon(18, 9);
        round->setServer({ s.name, s.key, {}, s.icon });
        flow->addWidget(new synapsys::ui::Chip(s.label, round, false, chips));
    }
    servers->addWidget(chips);
    v->addLayout(servers);

    // WHAT JOINING SHARES, in a frame.
    auto* shares = new QFrame(this);
    shares->setObjectName(QStringLiteral("hubJoinShares"));
    shares->setAttribute(Qt::WA_StyledBackground, true);
    auto* s = new QVBoxLayout(shares);
    s->setContentsMargins(12, 12, 12, 12);
    s->setSpacing(8);
    s->addWidget(words(tr("label.hubWhatJoiningShares"), "hubJoinHeading", shares, false));
    // One call each: names holding "%2" stay names.
    s->addWidget(bullet(tr("label.hubShareName").arg(locale.toString(f.servers), f.address), shares));
    s->addWidget(bullet(tr("label.hubShareStored").arg(f.host), shares));
    s->addWidget(bullet(tr("label.hubShareRules").arg(f.host, f.home), shares));
    v->addWidget(shares);

    // Not now / Join hub.
    join_ = addButtons(tr("button.joinHub"), tr("button.notNow"));
    connect(join_, &QPushButton::clicked, this, &QDialog::accept);
}
