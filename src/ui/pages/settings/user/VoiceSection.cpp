#include "VoiceSection.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/widgets/ToggleSwitch.h"
#include "src/ui/pages/settings/SettingsCard.h"
#include "src/prefs/VoiceSettings.h"
#include "src/voice/engine/VoiceEngine.h"

#include <QAbstractButton>
#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QButtonGroup>
#include <QRadioButton>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>

namespace synapsys::ui {

namespace {
    constexpr int kFieldWidth = 260;

    /** @brief The meter's scale, in dBFS: what it shows from silence up to full. */
    constexpr double kQuietDb = -70.0;
}

/**
 * @class VoiceMeter
 * @brief How loud the microphone is, and the white mark where voice activity opens it; drag the mark to move it.
 */
class VoiceMeter : public QWidget {
    Q_OBJECT

public:
    explicit VoiceMeter(QWidget* parent) : QWidget(parent) {
        setFixedHeight(14);
        setMinimumWidth(160);
        setCursor(Qt::SizeHorCursor);
    }

    void setLevel(double db) {
        level_ = db;
        update();
    }

    double threshold() const { return threshold_; }

    void setThreshold(double db) {
        threshold_ = std::clamp(db, kQuietDb, 0.0);
        update();
    }

signals:
    void thresholdMoved(double db);

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const auto& theme = synapsys::theme::ThemeColors::instance();
        const QRectF bar(0, 2, width(), 10);

        p.setPen(Qt::NoPen);
        p.setBrush(theme.surface(QStringLiteral("hover-surface")));
        p.drawRoundedRect(bar, 5, 5);

        // Green past the mark, quiet under it: what would and would not open the microphone.
        const double fill = fraction(level_);
        const QColor live = level_ >= threshold_ ? theme.color(QStringLiteral("status-online")) : theme.color(QStringLiteral("text-faint"));
        p.setBrush(live);
        p.save();
        p.setClipRect(QRectF(0, 0, bar.width() * fill, height()));
        p.drawRoundedRect(bar, 5, 5);
        p.restore();

        p.setBrush(theme.color(QStringLiteral("text-bright")));
        p.drawRect(QRectF(bar.width() * fraction(threshold_) - 1, 0, 2, height()));
    }

    void mousePressEvent(QMouseEvent* e) override { moveTo(e->position().x()); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) moveTo(e->position().x());
    }

private:
    static double fraction(double db) { return std::clamp((db - kQuietDb) / -kQuietDb, 0.0, 1.0); }

    void moveTo(qreal x) {
        threshold_ = kQuietDb + std::clamp(x / std::max(1, width()), 0.0, 1.0) * -kQuietDb;
        update();
        emit thresholdMoved(threshold_);
    }

    double level_ = -100.0;
    double threshold_ = -50.0;
};

VoiceSection::VoiceSection(QWidget* parent) : SettingsSection(parent) {
    setObjectName(QStringLiteral("voiceSection"));
    const voice::VoiceOptions options = voice::settings::options();

    auto* column = new SettingsColumn(this);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    intro_ = settingsIntro(QString(), this);
    outer->addWidget(intro_);
    outer->addWidget(column);
    outer->addStretch(1);

    // The microphone: which, how loud, and the meter with its mark.
    mic_ = new SettingsCard(column);
    input_ = new QComboBox(mic_);
    input_->setMinimumWidth(kFieldWidth);
    inputRow_ = mic_->addRow(input_);

    auto* gainBox = new QWidget(mic_);
    auto* gainLine = new QHBoxLayout(gainBox);
    gainLine->setContentsMargins(0, 0, 0, 0);
    gainLine->setSpacing(10);
    inputGain_ = new QSlider(Qt::Horizontal, gainBox);
    inputGain_->setRange(0, 200);
    inputGain_->setSingleStep(5);
    inputGain_->setValue(int(options.inputGain * 100 + 0.5));
    inputGain_->setMinimumWidth(kFieldWidth - 60);
    inputGainValue_ = new QLabel(gainBox);
    inputGainValue_->setText(QStringLiteral("%1 %").arg(inputGain_->value()));
    gainLine->addWidget(inputGain_, 1);
    gainLine->addWidget(inputGainValue_);
    gainRow_ = mic_->addRow(gainBox);

    // The meter, in line with the rows' words.
    auto* meterRow = new QWidget(mic_);
    meterRow->setObjectName(QStringLiteral("voiceMeterRow"));
    auto* meterLine = new QHBoxLayout(meterRow);
    meterLine->setContentsMargins(14, 2, 14, 0);
    meter_ = new VoiceMeter(meterRow);
    meter_->setThreshold(options.activityThresholdDb);
    meterLine->addWidget(meter_);
    mic_->addBlock(meterRow, false);
    meterNote_ = mic_->addNote(QString());
    column->addCard(mic_);

    // The speakers, and a sound to try them.
    speakers_ = new SettingsCard(column);
    output_ = new QComboBox(speakers_);
    output_->setMinimumWidth(kFieldWidth);
    outputRow_ = speakers_->addRow(output_);
    testSound_ = settingsButton("secondary", speakers_);
    speakers_->addHeaderWidget(testSound_);
    column->addCard(speakers_);

    // How one talks.
    talk_ = new SettingsCard(column);
    activity_ = new QRadioButton(talk_);
    push_ = new QRadioButton(talk_);
    activity_->setChecked(options.voiceActivity);
    push_->setChecked(!options.voiceActivity);
    activityRow_ = talk_->addRow(activity_);
    pushRow_ = talk_->addRow(push_);

    // Each row is its own parent, so the two are not exclusive by themselves: one group makes them one choice.
    auto* talkModes = new QButtonGroup(talk_);
    talkModes->setExclusive(true);
    talkModes->addButton(activity_);
    talkModes->addButton(push_);
    column->addCard(talk_);

    // Sound cleanup: all on by default.
    cleanup_ = new SettingsCard(column);
    echo_ = new ToggleSwitch(cleanup_);
    noise_ = new ToggleSwitch(cleanup_);
    gain_ = new ToggleSwitch(cleanup_);
    echo_->setChecked(options.echoCancellation);
    noise_->setChecked(options.noiseSuppression);
    gain_->setChecked(options.autoGain);
    echoRow_ = cleanup_->addRow(echo_);
    noiseRow_ = cleanup_->addRow(noise_);
    gainCleanRow_ = cleanup_->addRow(gain_);
    column->addCard(cleanup_);

    // Video: the graphics card's encoder, when this computer has one.
    video_ = new SettingsCard(column);
    hardwareVideo_ = new ToggleSwitch(video_);
    hardwareVideo_->setChecked(options.hardwareVideo);
    hardwareVideoRow_ = video_->addRow(hardwareVideo_);
    hardwareVideoNote_ = video_->addNote(QString());
    column->addCard(video_);

    // Keys.
    keys_ = new SettingsCard(column);
    pushKey_ = new QKeySequenceEdit(voice::settings::pushToTalkKey(), keys_);
    muteKey_ = new QKeySequenceEdit(voice::settings::muteKey(), keys_);
    for (QKeySequenceEdit* edit : { pushKey_, muteKey_ }) {
        edit->setMaximumSequenceLength(1);
        edit->setClearButtonEnabled(true);
        edit->setMinimumWidth(160);
    }
    priorityKey_ = new QKeySequenceEdit(voice::settings::priorityKey(), keys_);
    broadcastKey_ = new QKeySequenceEdit(voice::settings::broadcastKey(), keys_);
    for (QKeySequenceEdit* edit : { priorityKey_, broadcastKey_ }) {
        edit->setMaximumSequenceLength(1);
        edit->setClearButtonEnabled(true);
        edit->setMinimumWidth(160);
    }
    pushKeyRow_ = keys_->addRow(pushKey_);
    muteKeyRow_ = keys_->addRow(muteKey_);
    priorityKeyRow_ = keys_->addRow(priorityKey_);
    broadcastKeyRow_ = keys_->addRow(broadcastKey_);
    keysNote_ = keys_->addNote(QString());
    column->addCard(keys_);

    // Whisper keys: up to five, each to a person or a room picked in each channel.
    whisper_ = new SettingsCard(column);
    whisperRows_ = new QWidget(whisper_);
    whisperRows_->setObjectName(QStringLiteral("voiceWhisperRows"));
    auto* rows = new QVBoxLayout(whisperRows_);
    rows->setContentsMargins(16, 0, 16, 0);  // Level with the card's title.
    rows->setSpacing(6);
    whisper_->addBlock(whisperRows_, false);
    addWhisper_ = settingsButton("secondary", whisper_);
    whisper_->addHeaderWidget(addWhisper_);
    whisperNote_ = whisper_->addNote(QString());
    column->addCard(whisper_);

    // Volumes set per person.
    people_ = new SettingsCard(column);
    resetPeople_ = settingsButton("secondary", people_);
    people_->addHeaderWidget(resetPeople_);
    peopleNote_ = people_->addNote(QString());
    column->addCard(people_);

    fillDevices();

    // Every change kept at once, and given to a call in progress.
    connect(input_, &QComboBox::currentIndexChanged, this, [this] { store(); });
    connect(output_, &QComboBox::currentIndexChanged, this, [this] { store(); });
    connect(inputGain_, &QSlider::valueChanged, this, [this](int v) {
        inputGainValue_->setText(QStringLiteral("%1 %").arg(v));
        store();
    });
    connect(meter_, &VoiceMeter::thresholdMoved, this, [this] { store(); });
    connect(activity_, &QAbstractButton::toggled, this, [this] { store(); });
    for (ToggleSwitch* t : { echo_, noise_, gain_, hardwareVideo_ }) connect(t, &QAbstractButton::toggled, this, [this] { store(); });
    connect(pushKey_, &QKeySequenceEdit::editingFinished, this, [this] { voice::settings::setPushToTalkKey(pushKey_->keySequence()); });
    connect(muteKey_, &QKeySequenceEdit::editingFinished, this, [this] { voice::settings::setMuteKey(muteKey_->keySequence()); });
    connect(priorityKey_, &QKeySequenceEdit::editingFinished, this, [this] { voice::settings::setPriorityKey(priorityKey_->keySequence()); });
    connect(broadcastKey_, &QKeySequenceEdit::editingFinished, this, [this] { voice::settings::setBroadcastKey(broadcastKey_->keySequence()); });
    connect(addWhisper_, &QPushButton::clicked, this, [this] {
        QVector<voice::settings::WhisperKey> keys = voice::settings::whisperKeys();
        if (keys.size() >= voice::settings::kMaxWhisperKeys) return;

        // A fresh id, so no target of a key gone before comes back with it.
        int id = 1;
        for (const auto& k : keys) id = std::max(id, k.id + 1);
        keys.append({ id, QKeySequence(), false });
        voice::settings::setWhisperKeys(keys);
        rebuildWhisperKeys();
        if (!whisperKeys_.isEmpty()) whisperKeys_.last().key->setFocus();
    });
    connect(testSound_, &QPushButton::clicked, this, [this] { if (engine_) engine_->playTestSound(); });
    connect(resetPeople_, &QPushButton::clicked, this, [this] {
        voice::settings::resetPeople();
        refreshPeople();
        if (apply_) apply_();
    });

    // A build without voice says so, and offers nothing to change.
    const bool available = voice::VoiceEngine::available();
    for (QWidget* card : std::initializer_list<QWidget*>{ mic_, speakers_, talk_, cleanup_, video_, keys_, whisper_, people_ }) card->setEnabled(available);
    hardwareVideo_->setEnabled(available && !voice::VoiceEngine::hardwareVideoEncoder().isEmpty());

    retranslate();
}

void VoiceSection::attach(voice::VoiceEngine* engine, std::function<void()> apply) {
    engine_ = engine;
    apply_ = std::move(apply);
    if (!engine_) return;

    connect(engine_, &voice::VoiceEngine::inputLevel, meter_, &VoiceMeter::setLevel);
    fillDevices();
    if (isVisible()) engine_->setMicTest(true);
}

void VoiceSection::fillDevices() {
    filling_ = true;
    const voice::VoiceOptions options = voice::settings::options();
    for (auto [box, chosen, devices] : { std::tuple{ input_, options.inputDevice, engine_ ? engine_->inputDevices() : QList<voice::AudioDevice>{} },
                                         std::tuple{ output_, options.outputDevice, engine_ ? engine_->outputDevices() : QList<voice::AudioDevice>{} } }) {
        box->clear();
        box->addItem(tr("label.voiceSystemDefault"), QString());
        for (const voice::AudioDevice& d : devices) {
            box->addItem(d.name, d.id);
            if (d.id == chosen) box->setCurrentIndex(box->count() - 1);
        }
    }
    filling_ = false;
}

void VoiceSection::store() {
    if (filling_) return;

    voice::VoiceOptions o;
    o.inputDevice = input_->currentData().toString();
    o.outputDevice = output_->currentData().toString();
    o.inputGain = inputGain_->value() / 100.0;
    o.voiceActivity = activity_->isChecked();
    o.activityThresholdDb = meter_->threshold();
    o.echoCancellation = echo_->isChecked();
    o.noiseSuppression = noise_->isChecked();
    o.autoGain = gain_->isChecked();
    o.hardwareVideo = hardwareVideo_->isChecked();

    voice::settings::storeOptions(o);
    if (apply_) apply_();
}

void VoiceSection::rebuildWhisperKeys() {
    QLayout* rows = whisperRows_->layout();
    while (QLayoutItem* item = rows->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    whisperKeys_.clear();

    // A key with no key yet is kept until it gets one; whisperKeys() leaves it out when read back.
    for (const voice::settings::WhisperKey& k : voice::settings::whisperKeys()) {
        auto* row = new QWidget(whisperRows_);
        row->setObjectName(QStringLiteral("voiceWhisperRow"));
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(8);

        auto* kind = new QComboBox(row);
        kind->addItem(tr("label.voiceWhisperPerson"), false);
        kind->addItem(tr("label.voiceWhisperRoom"), true);
        kind->setCurrentIndex(k.room ? 1 : 0);
        kind->setAccessibleName(tr("label.voiceWhisperKind"));
        kind->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        kind->setMinimumContentsLength(10);  // Narrow windows cut the words, never widen the card.
        line->addWidget(kind, 1);

        auto* key = new QKeySequenceEdit(k.key, row);
        key->setMaximumSequenceLength(1);
        key->setMinimumWidth(110);
        key->setAccessibleName(tr("label.voiceWhisperKey"));
        line->addWidget(key);

        auto* remove = new QPushButton(row);
        remove->setObjectName(QStringLiteral("voiceWhisperRemove"));
        remove->setIcon(synapsys::ui::themedIcon(u"close"));
        remove->setToolTip(tr("tooltip.voiceWhisperRemove"));
        remove->setAccessibleName(tr("tooltip.voiceWhisperRemove"));
        remove->setCursor(Qt::PointingHandCursor);
        line->addWidget(remove);
        rows->addWidget(row);

        whisperKeys_.append({ k.id, kind, key });
        connect(kind, &QComboBox::currentIndexChanged, this, &VoiceSection::storeWhisperKeys);
        connect(key, &QKeySequenceEdit::editingFinished, this, &VoiceSection::storeWhisperKeys);
        connect(remove, &QPushButton::clicked, this, [this, id = k.id] {
            QVector<voice::settings::WhisperKey> keys = voice::settings::whisperKeys();
            keys.removeIf([id](const voice::settings::WhisperKey& w) { return w.id == id; });
            voice::settings::setWhisperKeys(keys);
            rebuildWhisperKeys();
        });
    }

    whisper_->setTitle(tr("label.voiceWhisperKeys").arg(whisperKeys_.size()).arg(voice::settings::kMaxWhisperKeys));
    addWhisper_->setEnabled(whisperKeys_.size() < voice::settings::kMaxWhisperKeys);
}

void VoiceSection::storeWhisperKeys() {
    QVector<voice::settings::WhisperKey> keys;
    for (const WhisperRow& row : std::as_const(whisperKeys_))
        keys.append({ row.id, row.key->keySequence(), row.kind->currentData().toBool() });
    voice::settings::setWhisperKeys(keys);
}

void VoiceSection::refreshPeople() {
    peopleNote_->setText(tr("label.voicePeopleSet").arg(voice::settings::peopleSet()));
    resetPeople_->setEnabled(voice::settings::peopleSet() > 0);
}

void VoiceSection::retranslate() {
    intro_->setText(voice::VoiceEngine::available() ? tr("label.voiceSettingsIntro") : tr("label.voiceNotBuilt"));
    mic_->setTitle(tr("label.voiceMicrophone"));
    inputRow_->setText(tr("label.voiceInputDevice"));
    gainRow_->setText(tr("label.voiceInputVolume"));
    meterNote_->setText(tr("label.voiceMeterNote"));
    speakers_->setTitle(tr("label.voiceSpeakers"));
    outputRow_->setText(tr("label.voiceOutputDevice"));
    testSound_->setText(tr("button.voiceTestSound"));
    talk_->setTitle(tr("label.voiceHowYouTalk"));
    activityRow_->setText(tr("label.voiceActivity"), tr("label.voiceActivityHint"));
    pushRow_->setText(tr("label.voicePushToTalk"), tr("label.voicePushToTalkHint"));
    cleanup_->setTitle(tr("label.voiceCleanup"), tr("label.voiceCleanupHint"));
    echoRow_->setText(tr("label.voiceEcho"));
    noiseRow_->setText(tr("label.voiceNoise"));
    gainCleanRow_->setText(tr("label.voiceAutoGain"));
    video_->setTitle(tr("label.voiceVideo"));
    hardwareVideoRow_->setText(tr("label.voiceHardwareVideo"), tr("label.voiceHardwareVideoHint"));
    const QString encoder = voice::VoiceEngine::hardwareVideoEncoder();
    hardwareVideoNote_->setText(encoder.isEmpty() ? tr("label.voiceHardwareVideoNone") : tr("label.voiceHardwareVideoFound").arg(encoder));
    keys_->setTitle(tr("label.voiceKeys"));
    pushKeyRow_->setText(tr("label.voicePushToTalkKey"));
    muteKeyRow_->setText(tr("label.voiceMuteKey"));
    priorityKeyRow_->setText(tr("label.voicePriorityKey"), tr("label.voiceHoldNeedsPermission"));
    broadcastKeyRow_->setText(tr("label.voiceBroadcastKey"), tr("label.voiceHoldNeedsPermission"));
    keysNote_->setText(tr("label.voiceKeysNote"));
    addWhisper_->setText(tr("button.voiceAddWhisperKey"));
    whisperNote_->setText(tr("label.voiceWhisperNote"));
    rebuildWhisperKeys();
    people_->setTitle(tr("label.voicePeople"), tr("label.voicePeopleHint"));
    resetPeople_->setText(tr("button.voiceResetAll"));
    refreshPeople();
}

void VoiceSection::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(event);
}

void VoiceSection::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    fillDevices();
    refreshPeople();
    if (engine_) engine_->setMicTest(true);
}

void VoiceSection::hideEvent(QHideEvent* event) {
    if (engine_) engine_->setMicTest(false);
    QWidget::hideEvent(event);
}

}

#include "VoiceSection.moc"
