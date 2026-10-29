#include "VoiceChannelEditor.h"

#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"
#include "src/ui/pages/SettingsCard.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

using synapsys::ui::SettingsCard;

namespace {
    constexpr int kBitrates[] = { 64, 96, 128, 256 };
}

VoiceChannelEditor::VoiceChannelEditor(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("voiceChannelEditor"));
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* column = new synapsys::ui::SettingsColumn(this);
    outer->addWidget(column);

    // Sound quality: one of four, as chips.
    auto* sound = new SettingsCard(column);
    sound->setTitle(tr("label.voiceSoundQuality"));
    auto* chips = new QWidget(sound);
    chips->setObjectName(QStringLiteral("voiceBitrateChips"));
    auto* flow = new FlowLayout(chips, 6);
    flow->setContentsMargins(16, 0, 16, 0);  // Level with the card's title.
    bitrate_ = new QButtonGroup(this);
    bitrate_->setExclusive(true);
    for (const int kbps : kBitrates) {
        auto* chip = new QPushButton(tr("label.voiceKbps").arg(kbps), chips);
        chip->setProperty("class", "chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        bitrate_->addButton(chip, kbps);
        flow->addWidget(chip);
    }
    sound->addBlock(chips, false);
    sound->addNote(tr("label.voiceSoundQualityNote"));
    column->addCard(sound);

    // Rooms.
    auto* rooms = new SettingsCard(column);
    rooms->setTitle(tr("label.voiceRoomsCard"));
    tempRooms_ = new ToggleSwitch(rooms);
    rooms->addRow(tempRooms_, tr("label.voiceTempRooms"), tr("label.voiceTempRoomsHint"));
    maxRooms_ = new QSpinBox(rooms);
    maxRooms_->setRange(1, 25);
    rooms->addRow(maxRooms_, tr("label.voiceMaxRooms"), tr("label.voiceMaxRoomsHint"));
    defaultLimit_ = new QSpinBox(rooms);
    defaultLimit_->setRange(0, 99);
    rooms->addRow(defaultLimit_, tr("label.voiceDefaultLimit"), tr("label.voiceDefaultLimitHint"));
    column->addCard(rooms);
    roomsCard_ = rooms;

    // A streaming channel's pictures: the highest quality, and how many may be live at once.
    auto* video = new SettingsCard(column);
    video->setTitle(tr("label.streamVideoCard"));
    auto* caps = new QWidget(video);
    caps->setObjectName(QStringLiteral("voiceBitrateChips"));
    auto* capFlow = new FlowLayout(caps, 6);
    capFlow->setContentsMargins(16, 0, 16, 0);
    videoCap_ = new QButtonGroup(this);
    videoCap_->setExclusive(true);
    const QString capNames[] = { tr("label.streamCap720p30"), tr("label.streamCap1080p30"), tr("label.streamCap1080p60") };
    for (int i = 0; i < 3; ++i) {
        auto* chip = new QPushButton(capNames[i], caps);
        chip->setProperty("class", "chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        videoCap_->addButton(chip, i);
        capFlow->addWidget(chip);
    }
    video->addBlock(caps, false);
    video->addNote(tr("label.streamVideoCapNote"));
    maxStreams_ = new QSpinBox(video);
    maxStreams_->setRange(1, 16);
    video->addRow(maxStreams_, tr("label.streamMaxStreams"), tr("label.streamMaxStreamsHint"));
    column->addCard(video);
    videoCard_ = video;
    video->hide();

    bar_ = new synapsys::ui::SaveBar(column);
    connect(bar_, &synapsys::ui::SaveBar::saveRequested, this, [this] {
        if (channel_ != 0 && known_ && dirty()) emit saveRequested(channel_, current());
    });
    connect(bar_, &synapsys::ui::SaveBar::discardRequested, this, &VoiceChannelEditor::discard);
    column->addCard(bar_);

    connect(bitrate_, &QButtonGroup::idClicked, this, &VoiceChannelEditor::refreshDirty);
    connect(tempRooms_, &QAbstractButton::toggled, this, &VoiceChannelEditor::refreshDirty);
    connect(maxRooms_, &QSpinBox::valueChanged, this, &VoiceChannelEditor::refreshDirty);
    connect(defaultLimit_, &QSpinBox::valueChanged, this, &VoiceChannelEditor::refreshDirty);
    connect(videoCap_, &QButtonGroup::idClicked, this, &VoiceChannelEditor::refreshDirty);
    connect(maxStreams_, &QSpinBox::valueChanged, this, &VoiceChannelEditor::refreshDirty);
    fill(saved_);
}

void VoiceChannelEditor::setValues(quint64 channelId, const Values& saved) {
    const bool sameChannel = channelId == channel_;
    const bool keepEdits = sameChannel && dirty();
    channel_ = channelId;
    known_ = true;
    saved_ = saved;
    setEnabled(true);
    if (!keepEdits) fill(saved_);
    refreshDirty();
}

void VoiceChannelEditor::clear(quint64 channelId) {
    channel_ = channelId;
    known_ = false;
    saved_ = Values();
    fill(saved_);
    setEnabled(false);
}

void VoiceChannelEditor::discard() {
    fill(saved_);
}

void VoiceChannelEditor::setStreaming(bool streaming) {
    roomsCard_->setVisible(!streaming);
    videoCard_->setVisible(streaming);
}

bool VoiceChannelEditor::dirty() const {
    return current() != saved_;
}

VoiceChannelEditor::Values VoiceChannelEditor::current() const {
    Values v;
    v.bitrate = bitrate_->checkedId() > 0 ? bitrate_->checkedId() : saved_.bitrate;
    v.tempRooms = tempRooms_->isChecked();
    v.maxRooms = maxRooms_->value();
    v.defaultLimit = defaultLimit_->value();
    v.videoCap = videoCap_->checkedId() >= 0 ? videoCap_->checkedId() : saved_.videoCap;
    v.maxStreams = maxStreams_->value();
    return v;
}

void VoiceChannelEditor::fill(const Values& v) {
    if (QAbstractButton* chip = bitrate_->button(v.bitrate)) chip->setChecked(true);
    tempRooms_->setChecked(v.tempRooms);
    maxRooms_->setValue(v.maxRooms);
    defaultLimit_->setValue(v.defaultLimit);
    if (QAbstractButton* chip = videoCap_->button(v.videoCap)) chip->setChecked(true);
    maxStreams_->setValue(v.maxStreams);
    refreshDirty();
}

void VoiceChannelEditor::refreshDirty() {
    if (bar_) bar_->setDirty(dirty());
}
