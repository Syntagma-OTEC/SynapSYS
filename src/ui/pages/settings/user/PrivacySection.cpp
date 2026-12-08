/**
 * @file PrivacySection.cpp
 * @brief Implementation of PrivacySection.h.
 * @author SashexSRB
 */

#include "PrivacySection.h"
#include "src/ui/base/widgets/Chip.h"
#include "src/ui/base/Avatars.h"
#include "src/ui/base/Style.h"
#include "src/ui/pages/settings/SettingsCard.h"
#include "src/store/BlockedUsers.h"
#include "src/model/PeerRef.h"
#include "src/store/PersonalNotes.h"
#include "src/ui/shell/OverlayMessages.h"
#include "src/prefs/DateTimeFormat.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/widgets/ToggleSwitch.h"
#include "src/prefs/AppLockSettings.h"
#include "src/controllers/session/DataDownload.h"

#include <QTimer>
#include <QButtonGroup>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QStandardPaths>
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

PrivacySection::PrivacySection(QWidget* parent) : SettingsSection(parent), shownLimit_(kPage) {
    setObjectName(QStringLiteral("privacySection"));
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(12);

    // Said first while the code is still the one generated at registration.
    apoptosisAdvice_ = new QFrame(this);
    apoptosisAdvice_->setObjectName(QStringLiteral("stepWarning"));
    auto* adviceRow = new QHBoxLayout(apoptosisAdvice_);
    adviceRow->setContentsMargins(12, 10, 12, 10);
    adviceRow->setSpacing(10);
    auto* adviceIcon = new QLabel(apoptosisAdvice_);
    adviceIcon->setPixmap(tintedIcon(u"warning", QStringLiteral("warning-icon")).pixmap(16, 16));
    apoptosisAdviceText_ = new QLabel(apoptosisAdvice_);
    apoptosisAdviceText_->setObjectName(QStringLiteral("stepWarningText"));
    apoptosisAdviceText_->setWordWrap(true);
    apoptosisAdviceText_->setTextFormat(Qt::RichText);
    adviceRow->addWidget(adviceIcon, 0, Qt::AlignTop);
    adviceRow->addWidget(apoptosisAdviceText_, 1);
    apoptosisAdvice_->hide();
    outer->addWidget(apoptosisAdvice_);

    // The account's Apoptosis Code: whether it is armed here, and the ways to change it.
    apoptosisGroup_ = new SettingsCard(this);
    armedChip_ = synapsys::ui::Chip::status(QString(), synapsys::ui::Tone::Quiet, apoptosisGroup_);
    armedRow_ = apoptosisGroup_->addRow(armedChip_);
    chooseOwn_ = settingsButton("primary", apoptosisGroup_);
    ownRow_ = apoptosisGroup_->addRow(chooseOwn_);
    getNew_ = settingsButton("secondary", apoptosisGroup_);
    newRow_ = apoptosisGroup_->addRow(getNew_);
    removeExtra_ = settingsButton("destructive", apoptosisGroup_);
    extraRow_ = apoptosisGroup_->addRow(removeExtra_);
    extraRow_->hide();
    connect(chooseOwn_, &QPushButton::clicked, this, &PrivacySection::ownCodeRequested);
    connect(getNew_, &QPushButton::clicked, this, &PrivacySection::newCodeRequested);
    connect(removeExtra_, &QPushButton::clicked, this, &PrivacySection::removeExtraRequested);
    apoptosisGroup_->hide();
    outer->addWidget(apoptosisGroup_);

    // The app lock: this device's, so a remembered sign-in still asks for the password.
    lockGroup_ = new SettingsCard(this);
    lockSwitch_ = new ToggleSwitch(lockGroup_);
    lockRow_ = lockGroup_->addRow(lockSwitch_);
    lockAfter_ = new QComboBox(lockGroup_);
    lockAfter_->setMinimumWidth(180);
    for (int minutes : utils::appLock::kIdleChoices) lockAfter_->addItem(QString(), minutes);
    lockAfter_->setCurrentIndex(lockAfter_->findData(utils::appLock::kDefaultIdleMinutes));
    lockAfterRow_ = lockGroup_->addRow(lockAfter_);
    lockAfterRow_->setEnabled(false);
    connect(lockSwitch_, &QAbstractButton::toggled, this, [this](bool on) {
        lockAfterRow_->setEnabled(on);
        emit appLockChanged(on, lockAfter_->currentData().toInt());
    });
    connect(lockAfter_, &QComboBox::activated, this, [this](int) {
        emit appLockChanged(lockSwitch_->isChecked(), lockAfter_->currentData().toInt());
    });
    retranslateLock();
    outer->addWidget(lockGroup_);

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

    // The notebooks kept on this device: how much, and all of it gone at once, for good.
    notesGroup_ = new SettingsCard(this);
    deleteNotes_ = new QPushButton(notesGroup_);
    deleteNotes_->setProperty("class", "destructive");
    deleteNotes_->setCursor(Qt::PointingHandCursor);
    notesRow_ = notesGroup_->addRow(deleteNotes_);
    outer->addWidget(notesGroup_);
    connect(deleteNotes_, &QPushButton::clicked, this, [this] {
        synapsys::ui::askToConfirm(this, tr("messageBox.deleteAllNotes.title"), tr("messageBox.deleteAllNotes.body"), [] {
            network::PersonalNotes::instance().deleteAll();
        });
    });
    connect(&network::PersonalNotes::instance(), &network::PersonalNotes::notebooksChanged, this, &PrivacySection::refreshNotes);
    connect(&network::PersonalNotes::instance(), &network::PersonalNotes::openChanged, this, &PrivacySection::refreshNotes);

    // A copy of what the server keeps for the account, with the files it sent, saved where its holder says.
    dataGroup_ = new SettingsCard(this);
    downloadData_ = new QPushButton(dataGroup_);
    downloadData_->setProperty("class", "secondary");
    downloadData_->setCursor(Qt::PointingHandCursor);
    dataRow_ = dataGroup_->addRow(downloadData_);
    dataNote_ = dataGroup_->addNote(QString());
    outer->addWidget(dataGroup_);
    connect(downloadData_, &QPushButton::clicked, this, [this] {
        const QString suggested = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                                      .filePath(tr("label.yourDataFileName").arg(QDate::currentDate().toString(Qt::ISODate)));
        const QString path = QFileDialog::getSaveFileName(window(), tr("dialog.saveYourData.title"), suggested, tr("label.zipFileFilter"));
        if (!path.isEmpty()) emit dataDownloadRequested(path);
    });
    outer->addStretch(1);

    // The list follows the server's, from this device or any other.
    connect(&BlockedUsers::instance(), &BlockedUsers::changed, this, &PrivacySection::rebuildList);
    connect(&BlockedUsers::instance(), &BlockedUsers::displayChanged, this, [this] {
        displayChoice_->button(static_cast<int>(BlockedUsers::instance().display()))->setChecked(true);
    });

    retranslate();
}

void PrivacySection::insertCard(QWidget* card) {
    auto* outer = qobject_cast<QVBoxLayout*>(layout());
    if (outer) outer->insertWidget(outer->indexOf(lockGroup_) + 1, card);
}

void PrivacySection::setDataDownload(const controller::DataDownload* download) {
    download_ = download;
    if (download_) connect(download_, &controller::DataDownload::changed, this, &PrivacySection::refreshData);
    refreshData();
}

void PrivacySection::refreshData() {
    using State = controller::DataDownload::State;
    const State state = download_ ? download_->state() : State::Idle;
    QString status;
    switch (state) {
    case State::Asked:    status = tr("label.yourDataAsked"); break;
    case State::Building: status = tr("label.yourDataBuilding"); break;
    case State::Fetching: status = tr("label.yourDataFetching").arg(download_->percent()); break;
    case State::Packing:  status = tr("label.yourDataPacking"); break;
    case State::Saved:
        status = download_->missingFiles() > 0
               ? tr("label.yourDataSavedMissing").arg(download_->detail(), QString::number(download_->missingFiles()))
               : tr("label.yourDataSaved").arg(download_->detail());
        break;
    case State::Failed:   status = tr("label.yourDataFailed"); break;
    case State::Idle:     status = tr("label.yourDataIdle"); break;
    }
    dataRow_->setText(tr("label.downloadMyData"), status);
    downloadData_->setEnabled(state != State::Fetching && state != State::Packing);
}

void PrivacySection::setAppLock(bool on, int minutes) {
    // Shown as saved, without saying it was changed.
    const QSignalBlocker quietSwitch(lockSwitch_);
    const QSignalBlocker quietChoice(lockAfter_);
    lockSwitch_->setChecked(on);
    const int at = lockAfter_->findData(minutes);
    lockAfter_->setCurrentIndex(at >= 0 ? at : lockAfter_->findData(utils::appLock::kDefaultIdleMinutes));
    lockAfterRow_->setEnabled(on);
}

void PrivacySection::retranslateLock() {
    lockGroup_->setTitle(tr("label.groupAppLock"), tr("label.groupAppLockHint"));
    lockRow_->setText(tr("label.lockApp"), tr("label.lockAppHint"));
    lockAfterRow_->setText(tr("label.lockAfter"), tr("label.lockAfterHint"));
    lockSwitch_->setAccessibleName(tr("label.lockApp"));
    lockAfter_->setAccessibleName(tr("label.lockAfter"));

    for (int i = 0; i < lockAfter_->count(); ++i) {
        const int minutes = lockAfter_->itemData(i).toInt();
        QString text;
        switch (minutes) {
        case 0:  text = tr("label.lockAfterOff"); break;
        case 1:  text = tr("label.lockAfter1"); break;
        case 5:  text = tr("label.lockAfter5"); break;
        case 15: text = tr("label.lockAfter15"); break;
        default: text = tr("label.lockAfter60"); break;
        }
        lockAfter_->setItemText(i, text);
    }
}

void PrivacySection::setApoptosis(const QJsonObject& state, bool armed) {
    apoptosis_ = state;
    armed_ = armed;
    refreshApoptosis();
}

void PrivacySection::refreshApoptosis() {
    // Nothing to show before a login has said.
    const QString state = apoptosis_.value("state").toString();
    apoptosisGroup_->setVisible(!state.isEmpty());
    if (state.isEmpty()) {
        apoptosisAdvice_->hide();
        return;
    }

    apoptosisGroup_->setTitle(tr("label.groupApoptosis"), tr("label.groupApoptosisHint"));

    armedChip_->setText(armed_ ? tr("chip.armed") : tr("chip.notArmed"));
    armedChip_->setTone(armed_ ? synapsys::ui::Tone::Info : synapsys::ui::Tone::Quiet);
    armedRow_->setText(tr("label.apoptosisHere"),
                                                  armed_ ? tr("label.apoptosisArmedHint") : tr("label.apoptosisOffHint"));

    chooseOwn_->setText(tr("button.chooseOwnCode"));
    fitButton(chooseOwn_);
    ownRow_->setText(tr("label.ownCode"), tr("label.ownCodeHint"));
    getNew_->setText(tr("button.newCode"));
    fitButton(getNew_);
    newRow_->setText(tr("label.generatedCode"), tr("label.generatedCodeHint"));

    // The row a used code leaves, with the day it was used.
    const bool extra = state == QLatin1String("extra");
    extraRow_->setVisible(extra);
    if (extra) {
        const qint64 usedMs = apoptosis_.value("usedMs").toString().toLongLong();
        const QString day = usedMs > 0
            ? DateTimeFormat::instance().formatDate(QDateTime::fromMSecsSinceEpoch(usedMs).toLocalTime().date())
            : QString();
        extraRow_->setText(tr("label.extraSignIn"), tr("label.extraSignInHint").arg(day));
        removeExtra_->setText(tr("button.removeExtra"));
        fitButton(removeExtra_);
    }

    // Still the code generated at registration: choosing one's own is strongly recommended.
    const bool generated = state == QLatin1String("code") && !apoptosis_.value("own").toBool();
    apoptosisAdvice_->setVisible(generated);
    if (generated) apoptosisAdviceText_->setText(tr("label.apoptosisAdvice"));
}

void PrivacySection::setLookup(Lookup lookup) {
    lookup_ = std::move(lookup);
    rebuildList();
}

void PrivacySection::retranslate() {
    retranslateLock();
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

    notesGroup_->setTitle(tr("label.groupPersonalNotes"), tr("label.groupPersonalNotesHint"));
    deleteNotes_->setText(tr("button.deleteAllNotes"));
    refreshNotes();

    dataGroup_->setTitle(tr("label.groupYourData"), tr("label.groupYourDataHint"));
    downloadData_->setText(tr("button.downloadMyData"));
    dataNote_->setText(tr("label.yourDataNote"));
    refreshData();

    refreshApoptosis();

    rebuildList();
}

void PrivacySection::refreshNotes() {
    const auto& notes = network::PersonalNotes::instance();
    const QString kept = notes.isOpen() ? tr("label.personalNotesKept").arg(notes.notebooks().size()).arg(notes.totalNotes())
                       : notes.lockedElsewhere() ? tr("label.personalNotesLocked") : tr("label.personalNotesNone");
    notesRow_->setText(tr("label.personalNotesOnDevice"), kept);
}

void PrivacySection::rebuildList() {
    using network::BlockedUsers;
    const auto& blocks = BlockedUsers::instance();

    // People on this server; linked servers' people are under Requests from other servers (BLOCKED ADDRESSES).
    QList<QString> ids = blocks.ids();
    ids.erase(std::remove_if(ids.begin(), ids.end(), [](const QString& id) { return network::peer::isRemote(id); }), ids.end());
    blockedGroup_->setTitle(tr("label.groupBlockedUsers").arg(ids.size()));

    // Newest first, as the server keeps them, then by id for the same moment.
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
    empty_->setText(ids.isEmpty() ? tr("label.nobodyBlocked") : tr("label.noBlockedMatch"));
    more_->setVisible(matching > shownLimit_);
    search_->setVisible(!ids.isEmpty());
}

void PrivacySection::addRow(quint64 userId, const Person& person, qint64 blockedAtMs) {
    auto* row = new QWidget(rows_);
    row->setObjectName(QStringLiteral("blockedRow"));
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(10, 8, 10, 8);
    h->setSpacing(12);

    auto* picture = new QLabel(row);
    picture->setFixedSize(kAvatar, kAvatar);
    picture->setPixmap(synapsys::ui::avatar::of(person.username.isEmpty() ? person.shownName : person.username,
                                                person.avatarBase64, kAvatar, true,
                                                QStringLiteral("blocked:") + QString::number(userId)));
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
