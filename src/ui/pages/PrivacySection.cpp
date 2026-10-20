/**
 * @file PrivacySection.cpp
 * @brief Implementation of PrivacySection.h.
 * @author SashexSRB
 */

#include "PrivacySection.h"
#include "src/ui/pages/SettingsCard.h"
#include "src/network/BlockedUsers.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/DateTimeFormat.h"

#include <QTimer>
#include <QButtonGroup>
#include <QDateTime>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace synapsys::ui {

namespace {
    /** @brief Rows listed at once; Show more adds as many again. A list of hundreds is searched, not scrolled. */
    constexpr int kPage = 100;

    constexpr int kAvatar = 34;

    /** @return A checkable card with a title over a line that says what it does, as the display settings draw theirs. */
    QPushButton* choiceCard(QLabel*& title, QLabel*& text, QWidget* parent) {
        auto* card = new QPushButton(parent);
        card->setObjectName(QStringLiteral("densityCard"));
        card->setCheckable(true);
        card->setCursor(Qt::PointingHandCursor);
        card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

        auto* v = new QVBoxLayout(card);
        v->setContentsMargins(12, 10, 12, 10);
        v->setSpacing(4);
        title = new QLabel(card);
        title->setObjectName(QStringLiteral("densityTitle"));
        text = new QLabel(card);
        text->setObjectName(QStringLiteral("memberNote"));
        text->setWordWrap(true);
        for (QLabel* l : { title, text }) {
            l->setTextFormat(Qt::PlainText);
            l->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            v->addWidget(l);
        }
        return card;
    }
}

PrivacySection::PrivacySection(QWidget* parent) : QWidget(parent), shownLimit_(kPage) {
    setObjectName(QStringLiteral("privacySection"));
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(12);

    // Who is blocked: searched, each with Unblock.
    blockedGroup_ = new SettingsCard(this);
    auto* blocked = new QVBoxLayout;
    blockedGroup_->addBlock(blocked);
    blocked->setSpacing(8);

    blockedNote_ = new QLabel(blockedGroup_);
    blockedNote_->setObjectName(QStringLiteral("memberNote"));
    blockedNote_->setTextFormat(Qt::PlainText);
    blockedNote_->setWordWrap(true);
    blocked->addWidget(blockedNote_);

    search_ = new QLineEdit(blockedGroup_);
    search_->setObjectName(QStringLiteral("blockedSearch"));
    search_->setClearButtonEnabled(true);
    search_->setMaxLength(64);
    search_->setMaximumWidth(320);
    blocked->addWidget(search_);
    // Looked up once typing pauses, not for every key.
    auto* searchDelay = new QTimer(this);
    searchDelay->setSingleShot(true);
    searchDelay->setInterval(120);
    connect(searchDelay, &QTimer::timeout, this, [this] {
        shownLimit_ = kPage;
        rebuildList();
    });
    connect(search_, &QLineEdit::textChanged, searchDelay, qOverload<>(&QTimer::start));

    rows_ = new QWidget(blockedGroup_);
    rows_->setObjectName(QStringLiteral("blockedRows"));
    rowsLayout_ = new QVBoxLayout(rows_);
    rowsLayout_->setContentsMargins(0, 0, 0, 0);
    rowsLayout_->setSpacing(0);
    blocked->addWidget(rows_);

    empty_ = new QLabel(blockedGroup_);
    empty_->setObjectName(QStringLiteral("memberNote"));
    empty_->setTextFormat(Qt::PlainText);
    blocked->addWidget(empty_);

    more_ = new QPushButton(blockedGroup_);
    more_->setProperty("class", "secondary");
    connect(more_, &QPushButton::clicked, this, [this] {
        shownLimit_ += kPage;
        rebuildList();
    });
    blocked->addWidget(more_, 0, Qt::AlignLeft);

    unblockNote_ = new QLabel(blockedGroup_);
    unblockNote_->setObjectName(QStringLiteral("memberNote"));
    unblockNote_->setTextFormat(Qt::PlainText);
    unblockNote_->setWordWrap(true);
    blocked->addWidget(unblockNote_);
    outer->addWidget(blockedGroup_);

    // How their messages show: a placeholder that opens, or nothing at all.
    displayGroup_ = new SettingsCard(this);
    auto* display = new QHBoxLayout;
    displayGroup_->addBlock(display);
    display->setSpacing(10);
    QPushButton* placeholder = choiceCard(placeholderTitle_, placeholderText_, displayGroup_);
    QPushButton* hidden = choiceCard(hiddenTitle_, hiddenText_, displayGroup_);
    display->addWidget(placeholder);
    display->addWidget(hidden);

    using network::BlockedUsers;
    displayChoice_ = new QButtonGroup(this);
    displayChoice_->setExclusive(true);
    displayChoice_->addButton(placeholder, static_cast<int>(BlockedUsers::Display::Placeholder));
    displayChoice_->addButton(hidden, static_cast<int>(BlockedUsers::Display::Hidden));
    displayChoice_->button(static_cast<int>(BlockedUsers::instance().display()))->setChecked(true);
    connect(displayChoice_, &QButtonGroup::idClicked, this, [](int id) {
        BlockedUsers::instance().setDisplay(static_cast<BlockedUsers::Display>(id));
    });
    outer->addWidget(displayGroup_);

    // What a block does, so nobody has to guess.
    aboutGroup_ = new SettingsCard(this);
    auto* about = new QVBoxLayout;
    aboutGroup_->addBlock(about);
    about_ = new QLabel(aboutGroup_);
    about_->setObjectName(QStringLiteral("memberNote"));
    about_->setTextFormat(Qt::PlainText);
    about_->setWordWrap(true);
    about->addWidget(about_);
    outer->addWidget(aboutGroup_);
    outer->addStretch(1);

    // The list follows the server's, from this device or any other.
    connect(&BlockedUsers::instance(), &BlockedUsers::changed, this, &PrivacySection::rebuildList);
    connect(&BlockedUsers::instance(), &BlockedUsers::displayChanged, this, [this] {
        displayChoice_->button(static_cast<int>(BlockedUsers::instance().display()))->setChecked(true);
    });

    retranslate();
}

void PrivacySection::setLookup(Lookup lookup) {
    lookup_ = std::move(lookup);
    rebuildList();
}

void PrivacySection::retranslate() {
    blockedNote_->setText(tr("label.blockedEverywhere"));
    search_->setPlaceholderText(tr("placeholder.searchBlocked"));
    search_->setAccessibleName(tr("placeholder.searchBlocked"));
    more_->setText(tr("button.showMoreBlocked"));
    unblockNote_->setText(tr("label.unblockNote"));

    displayGroup_->setTitle(tr("label.groupBlockedMessages"));
    placeholderTitle_->setText(tr("label.blockedShowPlaceholder"));
    placeholderText_->setText(tr("label.blockedShowPlaceholderNote"));
    hiddenTitle_->setText(tr("label.blockedHideCompletely"));
    hiddenText_->setText(tr("label.blockedHideCompletelyNote"));

    aboutGroup_->setTitle(tr("label.groupWhatABlockDoes"));
    about_->setText(tr("label.whatABlockDoes"));

    rebuildList();
}

void PrivacySection::rebuildList() {
    using network::BlockedUsers;
    const auto& blocks = BlockedUsers::instance();
    blockedGroup_->setTitle(tr("label.groupBlockedUsers").arg(blocks.size()));

    // Newest first, as the server keeps them, then by id for the same moment.
    QList<QString> ids = blocks.ids();
    std::sort(ids.begin(), ids.end(), [&blocks](const QString& a, const QString& b) {
        const qint64 ta = blocks.blockedAt(a), tb = blocks.blockedAt(b);
        return ta != tb ? ta > tb : a.toULongLong() < b.toULongLong();
    });

    while (QLayoutItem* item = rowsLayout_->takeAt(0)) {
        delete item->widget();
        delete item;
    }

    const QString needle = search_->text().trimmed();
    int matching = 0;
    for (const QString& id : ids) {
        const quint64 userId = id.toULongLong();
        const Person person = lookup_ ? lookup_(userId) : Person{};
        if (!needle.isEmpty() && !person.shownName.contains(needle, Qt::CaseInsensitive)
            && !person.username.contains(needle, Qt::CaseInsensitive))
            continue;

        if (++matching <= shownLimit_) addRow(userId, person, blocks.blockedAt(id));
    }

    rows_->setVisible(matching > 0);
    empty_->setVisible(matching == 0);
    empty_->setText(blocks.isEmpty() ? tr("label.nobodyBlocked") : tr("label.noBlockedMatch"));
    more_->setVisible(matching > shownLimit_);
    search_->setVisible(!blocks.isEmpty());
}

void PrivacySection::addRow(quint64 userId, const Person& person, qint64 blockedAtMs) {
    auto* row = new QWidget(rows_);
    row->setObjectName(QStringLiteral("blockedRow"));
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(10, 8, 10, 8);
    h->setSpacing(12);

    auto* picture = new QLabel(row);
    picture->setFixedSize(kAvatar, kAvatar);
    if (!person.avatarBase64.isEmpty())
        picture->setPixmap(AvatarCache::instance().get(QStringLiteral("blocked:") + QString::number(userId),
                                                       person.avatarBase64, kAvatar, true));
    h->addWidget(picture);

    // Names are anyone's text: plain, never markup.
    auto* names = new QVBoxLayout;
    names->setSpacing(1);
    auto* name = new QLabel(person.shownName.isEmpty() ? tr("label.unknownMember") : person.shownName, row);
    name->setObjectName(QStringLiteral("blockedName"));
    name->setTextFormat(Qt::PlainText);

    const QString when = blockedAtMs > 0
        ? DateTimeFormat::instance().formatDate(QDateTime::fromMSecsSinceEpoch(blockedAtMs).toLocalTime().date())
        : QString();
    const QString handle = person.username.isEmpty() ? QString::number(userId) : QStringLiteral("@") + person.username;
    auto* meta = new QLabel(when.isEmpty() ? handle : tr("label.blockedHandleWhen").arg(handle, when), row);
    meta->setObjectName(QStringLiteral("memberNote"));
    meta->setTextFormat(Qt::PlainText);
    for (QLabel* l : { name, meta }) {
        l->setMinimumWidth(0);
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        names->addWidget(l);
    }
    h->addLayout(names, 1);

    auto* unblock = new QPushButton(tr("button.unblock"), row);
    unblock->setProperty("class", "secondary");
    unblock->setCursor(Qt::PointingHandCursor);
    connect(unblock, &QPushButton::clicked, this, [this, userId] { emit unblockRequested(userId); });
    h->addWidget(unblock);

    rowsLayout_->addWidget(row);
}

}
