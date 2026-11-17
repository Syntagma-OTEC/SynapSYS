/**
 * @file PlexusTabs.cpp
 * @brief Implementation of PlexusTabs.h.
 * @author SashexSRB
 */

#include "PlexusTabs.h"

#include "src/ui/BoldSafe.h"

#include <QDialog>

#include "src/ui/Icons.h"
#include "src/ui/pages/server/HubSection.h"
#include "src/ui/pages/server/PlexusSection.h"

#include <QButtonGroup>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLocale>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

PlexusTabs::PlexusTabs(PlexusSection* links, HubSection* hubs, QWidget* parent)
    : QWidget(parent), linksPage_(links), hubsPage_(hubs) {
    setObjectName(QStringLiteral("plexusTabs"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(14);

    // The tabs in their strip (3 px in, 2 px apart), as the app's other tab pills; New hub at the right end.
    auto* row = new QHBoxLayout;
    row->setSpacing(12);
    auto* frame = new QFrame(this);
    frame->setObjectName(QStringLiteral("plexusTabStrip"));
    frame->setAttribute(Qt::WA_StyledBackground, true);
    auto* strip = new QHBoxLayout(frame);
    strip->setContentsMargins(3, 3, 3, 3);
    strip->setSpacing(2);
    links_ = new synapsys::ui::BoldSafe<QPushButton>(frame);
    hubs_ = new synapsys::ui::BoldSafe<QPushButton>(frame);
    auto* group = new QButtonGroup(this);
    for (QPushButton* tab : { links_, hubs_ }) {
        tab->setObjectName(QStringLiteral("plexusTab"));
        tab->setCheckable(true);
        tab->setCursor(Qt::PointingHandCursor);
        tab->setFocusPolicy(Qt::TabFocus);
        tab->setAutoDefault(false);
        group->addButton(tab);
        strip->addWidget(tab);
    }
    links_->setChecked(true);
    linksPolicy_ = links->sizePolicy();
    hubsPolicy_ = hubs->sizePolicy();
    hubs->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    newHub_ = new QPushButton(this);
    newHub_->setObjectName(QStringLiteral("plexusNewHub"));
    newHub_->setProperty("class", "primary");
    newHub_->setIcon(synapsys::ui::themedIcon(u"plus"));
    newHub_->setIconSize(QSize(14, 14));
    newHub_->setCursor(Qt::PointingHandCursor);
    newHub_->setAutoDefault(false);
    newHub_->hide();
    row->addWidget(frame, 0, Qt::AlignVCenter);
    row->addStretch(1);
    row->addWidget(newHub_, 0, Qt::AlignVCenter);
    v->addLayout(row);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("plexusTabPages"));
    pages_->addWidget(links);
    pages_->addWidget(hubs);
    v->addWidget(pages_, 1);

    connect(links_, &QPushButton::clicked, this, [this] { showHubs(false); });
    connect(hubs_, &QPushButton::clicked, this, [this] { showHubs(true); });
    connect(newHub_, &QPushButton::clicked, hubs, &HubSection::openNew);
    connect(links, &PlexusSection::countChanged, this, &PlexusTabs::refreshCounts);
    connect(hubs, &HubSection::countChanged, this, &PlexusTabs::refreshCounts);

    // The hubs page shown follows the page, not the stack: only the current page asks the server.
    connect(pages_, &QStackedWidget::currentChanged, this, [this] { pages_->currentWidget()->setFocus(); });
    changeEvent(nullptr);
}

void PlexusTabs::showHubs(bool hubs) {
    (hubs ? hubs_ : links_)->setChecked(true);
    QWidget* shown = hubs ? static_cast<QWidget*>(hubsPage_) : static_cast<QWidget*>(linksPage_);
    QWidget* away = hubs ? static_cast<QWidget*>(linksPage_) : static_cast<QWidget*>(hubsPage_);

    // As large as the page shown: the other one asks for no room, so the links' table never stretches the hubs.
    away->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    shown->setSizePolicy(hubs ? hubsPolicy_ : linksPolicy_);
    pages_->setCurrentWidget(shown);
    pages_->updateGeometry();
    newHub_->setVisible(hubs);
}

void PlexusTabs::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);

    // The Hubs tab's count from the start, not only once its page was shown.
    hubsPage_->setCountWanted(true);
}

void PlexusTabs::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    hubsPage_->setCountWanted(false);
}

bool PlexusTabs::hubsShown() const {
    return pages_->currentWidget() == hubsPage_;
}

void PlexusTabs::refreshCounts() {
    const QLocale locale;
    // One call each: numbers as the language writes them.
    links_->setText(tr("button.plexusTabLinks").arg(locale.toString(linksPage_->links().size())));
    hubs_->setText(tr("button.plexusTabHubs").arg(locale.toString(hubsPage_->count())));

    // Who may be invited to a hub, and where a hub hosted here may move (17g-6d): linked servers announcing hub/v1.
    QStringList invitable;
    QVector<QPair<QString, QString>> moveTargets;
    for (const PlexusSection::Link& link : linksPage_->links())
        if (link.features.contains(QStringLiteral("hub/v1"))) {
            invitable << link.alias;
            // The links list shows fingerprints grouped ("abcd:ef01:…"); hub frames carry them plain.
            const QString fp = QString(link.fingerprint).remove(QLatin1Char(':')).toLower();
            if (synapsys::controller::hubwire::isFingerprint(fp)) moveTargets.append({ fp, link.alias });
        }
    hubsPage_->setInvitable(invitable);
    hubsPage_->setMoveTargets(moveTargets);
}

void PlexusTabs::changeEvent(QEvent* event) {
    if (!event || event->type() == QEvent::LanguageChange) {
        newHub_->setText(tr("button.newHub"));
        refreshCounts();
    }
    if (event) QWidget::changeEvent(event);
}
