/**
 * @file NotificationsSection.cpp
 * @brief Implementation of NotificationsSection.h.
 * @author SashexSRB
 */

#include "NotificationsSection.h"
#include "src/ui/pages/settings/SettingsCard.h"

#include "src/ui/base/Icons.h"
#include "src/ui/notify/NotifyMenus.h"
#include "src/ui/notify/NotificationSound.h"
#include "src/ui/notify/SoundBank.h"
#include "src/prefs/NotificationPrefs.h"
#include "src/prefs/SoundPrefs.h"
#include "src/theme/ThemeColors.h"

#include "src/ui/base/widgets/ToggleSwitch.h"
#include <QAbstractButton>
#include <QCoreApplication>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionButton>
#include <QVBoxLayout>

namespace synapsys::ui {

using network::NotifySettings;
namespace Prefs = utils::NotificationPrefs;
namespace Sounds = utils::SoundPrefs;

namespace {

    /** @brief Rows listed at most; past them a line says how many more. */
    constexpr int kMutedShown = 200;

    constexpr int kMark = 28;

    /** @brief The sound toggles, in the order they are listed. */
    constexpr Sounds::Kind kSoundKinds[] = { Sounds::Kind::Mention, Sounds::Kind::DirectMessage, Sounds::Kind::Reminder,
                                             Sounds::Kind::Assigned, Sounds::Kind::AllMessages };

    /** @brief The call sound groups, in the order they are listed, each with the sound its Play button plays. */
    constexpr Sounds::VoiceGroup kVoiceGroups[] = { Sounds::VoiceGroup::JoinLeave, Sounds::VoiceGroup::MuteDeafen,
                                                    Sounds::VoiceGroup::Streams, Sounds::VoiceGroup::Ring };
    constexpr Cue kVoiceSamples[] = { Cue::CallJoinOther, Cue::MuteSelf, Cue::StreamStart, Cue::IncomingCall };

    QString desktopText(const char* key) { return QCoreApplication::translate("UserSettingsPage", key); }

    QLabel* note(QWidget* parent) {
        auto* l = new QLabel(parent);
        l->setObjectName(QStringLiteral("memberNote"));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }
}

NotificationsSection::NotificationsSection(QWidget* parent) : SettingsSection(parent) {
    setObjectName(QStringLiteral("notificationsSection"));
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);

    // One column: desktop notifications, sounds, then what is muted.
    columns_ = new QHBoxLayout;
    columns_->setDirection(QBoxLayout::TopToBottom);
    columns_->setSpacing(12);
    outer->addLayout(columns_);
    outer->addStretch(1);

    auto* left = new QVBoxLayout;
    left->setSpacing(12);
    columns_->addLayout(left, 1);

    // Desktop notifications: as they were under Chat.
    desktopGroup_ = new SettingsCard(this);
    enabled_  = new ToggleSwitch(desktopGroup_);
    everyone_ = new ToggleSwitch(desktopGroup_);
    dms_      = new ToggleSwitch(desktopGroup_);
    text_     = new ToggleSwitch(desktopGroup_);
    enabled_->setChecked(Prefs::enabled());
    everyone_->setChecked(Prefs::everyone());
    dms_->setChecked(Prefs::directMessages());
    text_->setChecked(Prefs::showText());

    enabledRow_ = desktopGroup_->addRow(enabled_);
    for (ToggleSwitch* sub : { everyone_, dms_, text_ }) {
        // Indented under the main switch, and only usable while it is on.
        SettingsRow* row = desktopGroup_->addRow(sub);
        row->setIndented(true);
        row->setEnabled(enabled_->isChecked());
        connect(enabled_, &QAbstractButton::toggled, row, &QWidget::setEnabled);
        subRows_.append(row);
    }
    desktopNote_ = desktopGroup_->addNote(QString());

    connect(enabled_,  &QAbstractButton::toggled, this, [](bool on) { Prefs::setEnabled(on); });
    connect(everyone_, &QAbstractButton::toggled, this, [](bool on) { Prefs::setEveryone(on); });
    connect(dms_,      &QAbstractButton::toggled, this, [](bool on) { Prefs::setDirectMessages(on); });
    connect(text_,     &QAbstractButton::toggled, this, [](bool on) { Prefs::setShowText(on); });
    left->addWidget(desktopGroup_);

    // Sounds: a toggle per kind, then how loud, with a way to hear it.
    soundsGroup_ = new SettingsCard(this);
    for (Sounds::Kind kind : kSoundKinds) {
        auto* box = new ToggleSwitch(soundsGroup_);
        box->setChecked(Sounds::enabled(kind));
        connect(box, &QAbstractButton::toggled, this, [kind](bool on) { Sounds::setEnabled(kind, on); });
        soundRows_.append(soundsGroup_->addRow(box));
    }
    auto* sounds = new QVBoxLayout;
    soundsGroup_->addBlock(sounds);

    auto* volumeRow = new QWidget(soundsGroup_);
    volumeRow->setObjectName(QStringLiteral("volumeRow"));
    auto* volume = new QHBoxLayout(volumeRow);
    volume->setContentsMargins(0, 6, 0, 0);
    volume->setSpacing(12);
    volumeLabel_ = new QLabel(volumeRow);
    volume_ = new QSlider(Qt::Horizontal, volumeRow);
    volume_->setRange(0, 100);
    volume_->setSingleStep(5);
    volume_->setPageStep(10);
    volume_->setValue(Sounds::volume());
    volumeLabel_->setBuddy(volume_);
    volumeValue_ = new QLabel(volumeRow);
    volumeValue_->setMinimumWidth(volumeValue_->fontMetrics().horizontalAdvance(QStringLiteral("100 %")));
    play_ = new QPushButton(volumeRow);
    play_->setProperty("class", "secondary");
    play_->setIcon(tintedIcon(u"play", QStringLiteral("text-bright")));
    play_->setCursor(Qt::PointingHandCursor);
    volume->addWidget(volumeLabel_);
    volume->addWidget(volume_, 1);
    volume->addWidget(volumeValue_);
    volume->addWidget(play_);
    sounds->addWidget(volumeRow);

    connect(volume_, &QSlider::valueChanged, this, [this](int value) {
        Sounds::setVolume(value);
        volumeValue_->setText(QStringLiteral("%1 %").arg(value));
    });
    connect(play_, &QPushButton::clicked, this, [] { NotificationSound::shared().test(); });

    soundsNote_ = note(soundsGroup_);
    sounds->addWidget(soundsNote_);
    left->addWidget(soundsGroup_);

    // Calls: a toggle per group, each with a way to hear it, at the same volume.
    voiceGroup_ = new SettingsCard(this);
    for (int i = 0; i < int(std::size(kVoiceGroups)); ++i) {
        const Sounds::VoiceGroup group = kVoiceGroups[i];
        const Cue sample = kVoiceSamples[i];
        auto* controls = new QWidget(voiceGroup_);
        controls->setObjectName(QStringLiteral("voiceSoundControls"));
        auto* row = new QHBoxLayout(controls);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(10);
        auto* hear = new QPushButton(controls);
        hear->setProperty("class", "secondary");
        hear->setIcon(tintedIcon(u"play", QStringLiteral("text-bright")));
        hear->setCursor(Qt::PointingHandCursor);
        auto* box = new ToggleSwitch(controls);
        box->setChecked(Sounds::enabled(group));
        row->addWidget(hear);
        row->addWidget(box);
        connect(box, &QAbstractButton::toggled, this, [group](bool on) { Sounds::setEnabled(group, on); });
        connect(hear, &QPushButton::clicked, this, [sample] { SoundBank::shared().play(sample, true); });
        voiceRows_.append(voiceGroup_->addRow(controls));
        voicePlays_.append(hear);
        voiceSwitches_.append(box);
    }
    left->addWidget(voiceGroup_);
    left->addStretch(1);

    // Everything muted or set apart, in one place.
    mutedGroup_ = new SettingsCard(this);
    auto* muted = new QVBoxLayout;
    mutedGroup_->addBlock(muted);
    muted->setSpacing(8);
    mutedNote_ = note(mutedGroup_);
    muted->addWidget(mutedNote_);
    mutedRows_ = new QWidget(mutedGroup_);
    mutedRows_->setObjectName(QStringLiteral("mutedRows"));
    mutedLayout_ = new QVBoxLayout(mutedRows_);
    mutedLayout_->setContentsMargins(0, 0, 0, 0);
    mutedLayout_->setSpacing(0);
    muted->addWidget(mutedRows_);
    mutedEmpty_ = note(mutedGroup_);
    muted->addWidget(mutedEmpty_);
    muted->addStretch(1);
    columns_->addWidget(mutedGroup_);

    connect(&NotifySettings::instance(), &NotifySettings::changed, this, &NotificationsSection::rebuildMuted);
    retranslate();
}

void NotificationsSection::setNames(Names names) {
    names_ = std::move(names);
    rebuildMuted();
}

void NotificationsSection::retranslate() {
    desktopGroup_->setTitle(tr("label.groupDesktop"));
    enabledRow_->setText(desktopText("label.notifyEnabled"), desktopText("label.notifyEnabledHint"));
    subRows_.at(0)->setText(desktopText("label.notifyEveryone"), desktopText("label.notifyEveryoneHint"));
    subRows_.at(1)->setText(desktopText("label.notifyDirectMessages"), desktopText("label.notifyDirectMessagesHint"));
    subRows_.at(2)->setText(desktopText("label.notifyShowText"), desktopText("label.notifyShowTextHint"));
    desktopNote_->setText(desktopText("label.notifyNote"));

    soundsGroup_->setTitle(tr("label.groupSounds"));
    const char* titles[] = { "label.soundMentions", "label.soundDms", "label.soundReminders", "label.soundAssigned",
                             "label.soundAllMessages" };
    const char* notes[] = { "label.soundMentionsNote", "label.soundDmsNote", "label.soundRemindersNote",
                            "label.soundAssignedNote", "label.soundAllMessagesNote" };
    for (int i = 0; i < soundRows_.size(); ++i) soundRows_.at(i)->setText(tr(titles[i]), tr(notes[i]));
    volumeLabel_->setText(tr("label.volume"));
    volumeValue_->setText(QStringLiteral("%1 %").arg(volume_->value()));
    play_->setText(tr("button.playSound"));
    soundsNote_->setText(tr("label.soundsNote"));

    voiceGroup_->setTitle(tr("label.groupVoiceSounds"), tr("label.groupVoiceSoundsHint"));
    const char* voiceTitles[] = { "label.voiceSoundJoinLeave", "label.voiceSoundMuteDeafen", "label.voiceSoundStreams",
                                  "label.voiceSoundRing" };
    const char* voiceNotes[] = { "label.voiceSoundJoinLeaveNote", "label.voiceSoundMuteDeafenNote",
                                 "label.voiceSoundStreamsNote", "label.voiceSoundRingNote" };
    for (int i = 0; i < voiceRows_.size(); ++i) {
        const QString name = tr(voiceTitles[i]);
        voiceRows_.at(i)->setText(name, tr(voiceNotes[i]));
        voicePlays_.at(i)->setAccessibleName(tr("button.playSoundOf").arg(name));
        voicePlays_.at(i)->setToolTip(tr("button.playSound"));
        voiceSwitches_.at(i)->setAccessibleName(name);
    }

    mutedNote_->setText(tr("label.mutedNote"));
    mutedEmpty_->setText(tr("label.mutedEmpty"));
    rebuildMuted();
}

void NotificationsSection::rebuildMuted() {
    // Rebuilt whole: a few rows, on a change that is rare. Later, not now: the change may come
    // from a row's own button, still in its click.
    while (QLayoutItem* item = mutedLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    const QVector<NotifySettings::Entry> entries = NotifySettings::instance().entries();
    int muted = 0;
    for (const auto& e : entries) muted += e.place.mutedUntilMs != 0 ? 1 : 0;
    mutedGroup_->setTitle(tr("label.groupMuted").arg(muted));

    for (int i = 0; i < entries.size() && i < kMutedShown; ++i) addMutedRow(entries.at(i));
    if (entries.size() > kMutedShown) {
        QLabel* more = note(mutedRows_);
        more->setText(tr("label.mutedMore").arg(entries.size() - kMutedShown));
        mutedLayout_->addWidget(more);
    }

    mutedRows_->setVisible(!entries.isEmpty());
    mutedEmpty_->setVisible(entries.isEmpty());
}

QString NotificationsSection::detailOf(const NotifySettings::Entry& entry) const {
    const NotifySettings::Settings& p = entry.place;
    if (p.mutedUntilMs != 0) return notify::mutedText(p.mutedUntilMs);

    // Set apart without a mute: what it notifies of, and @everyone if that is off.
    QString level;
    switch (p.level) {
        case NotifySettings::Level::All:      level = tr("label.setToAll"); break;
        case NotifySettings::Level::Mentions: level = tr("label.setToMentions"); break;
        case NotifySettings::Level::Nothing:  level = tr("label.setToNothing"); break;
        default: break;
    }
    if (p.ignoreEveryone) level = level.isEmpty() ? tr("label.setIgnoreEveryone") : tr("label.setAndIgnoreEveryone").arg(level);
    return entry.kind == NotifySettings::Kind::Category ? tr("label.categoryDetail").arg(level) : level;
}

void NotificationsSection::addMutedRow(const NotifySettings::Entry& entry) {
    auto* row = new QWidget(mutedRows_);
    row->setObjectName(QStringLiteral("mutedRow"));
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(4, 8, 4, 8);
    h->setSpacing(10);

    // What kind of place: a channel's #, a category's chevron, a person.
    auto* mark = new QLabel(row);
    mark->setObjectName(QStringLiteral("mutedMark"));
    mark->setFixedSize(kMark, kMark);
    mark->setAlignment(Qt::AlignCenter);
    const QColor ink = theme::ThemeColors::instance().color(QStringLiteral("text-muted"));
    const QStringView icon = entry.kind == NotifySettings::Kind::Dm ? QStringView(u"user")
                           : entry.kind == NotifySettings::Kind::Category ? QStringView(u"chevron-down") : QStringView(u"channel-types/text");
    mark->setPixmap(iconPixmap(hasIcon(icon) ? icon : QStringView(u"bell"), 16, ink, devicePixelRatioF()));
    h->addWidget(mark);

    // Names are anyone's text: plain, never markup. One no longer known here says so.
    const QString known = names_ ? names_(entry.kind, entry.id) : QString();
    auto* names = new QVBoxLayout;
    names->setSpacing(1);
    auto* name = new QLabel(known.isEmpty() ? tr("label.mutedUnknown").arg(entry.id) : known, row);
    name->setObjectName(QStringLiteral("mutedName"));
    auto* detail = new QLabel(detailOf(entry), row);
    detail->setObjectName(QStringLiteral("memberNote"));
    for (QLabel* l : { name, detail }) {
        l->setTextFormat(Qt::PlainText);
        l->setMinimumWidth(0);
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        names->addWidget(l);
    }
    h->addLayout(names, 1);

    // Unmute a mute; anything else set apart goes back to following.
    const bool muted = entry.place.mutedUntilMs != 0;
    auto* button = new QPushButton(muted ? tr("button.unmute") : tr("button.reset"), row);
    button->setProperty("class", "secondary");
    button->setCursor(Qt::PointingHandCursor);
    connect(button, &QPushButton::clicked, this, [kind = entry.kind, id = entry.id, muted] {
        auto& settings = NotifySettings::instance();
        if (muted) settings.unmute(kind, id);
        else       settings.setPlace(kind, id, NotifySettings::Settings{});
    });
    h->addWidget(button);

    mutedLayout_->addWidget(row);
}

}
