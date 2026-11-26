#pragma once

#include "src/ui/base/panels/SettingsSection.h"

#include <QVector>

#include <functional>

class QComboBox;
class QKeySequenceEdit;
class QLabel;
class QPushButton;
class QRadioButton;
class QSlider;
class ToggleSwitch;

namespace synapsys::voice { class VoiceEngine; }

namespace synapsys::ui {

    class SettingsCard;
    class SettingsRow;
    class VoiceMeter;

    /**
     * @class VoiceSection
     * @brief User Settings › Voice and video (board VCVoiceSettings): devices, the level, how one talks, cleanup, keys.
     *
     * Kept on this device (voice::settings) and applied at once, also during a
     * call. While it is on screen the microphone is measured for the meter.
     * Camera comes with streaming channels (14f); whisper, broadcast and
     * priority keys with rooms (14d).
     */
    class VoiceSection : public SettingsSection {
        Q_OBJECT

    public:
        explicit VoiceSection(QWidget* parent = nullptr);

        /**
         * @brief Gives the section the call engine; until then it lists no devices and measures nothing.
         * @param engine For the devices, the meter and the test sound.
         * @param apply Called after every change, so a call in progress takes it.
         */
        void attach(voice::VoiceEngine* engine, std::function<void()> apply);

        void retranslate() override;

    protected:
        void showEvent(QShowEvent* event) override;
        void hideEvent(QHideEvent* event) override;
        void changeEvent(QEvent* event) override;

    private:
        void fillDevices();
        void store();
        void refreshPeople();

        /** @brief The whisper keys' rows, made again from what is kept. */
        void rebuildWhisperKeys();

        /** @brief Keeps the whisper keys as their rows say. */
        void storeWhisperKeys();

        voice::VoiceEngine* engine_ = nullptr;
        std::function<void()> apply_;

        QLabel* intro_ = nullptr;
        SettingsCard* mic_ = nullptr;
        QComboBox* input_ = nullptr;
        QSlider* inputGain_ = nullptr;
        QLabel* inputGainValue_ = nullptr;
        SettingsRow* inputRow_ = nullptr;
        SettingsRow* gainRow_ = nullptr;
        VoiceMeter* meter_ = nullptr;
        QLabel* meterNote_ = nullptr;

        SettingsCard* speakers_ = nullptr;
        QComboBox* output_ = nullptr;
        QPushButton* testSound_ = nullptr;
        SettingsRow* outputRow_ = nullptr;

        SettingsCard* talk_ = nullptr;
        QRadioButton* activity_ = nullptr;
        QRadioButton* push_ = nullptr;
        SettingsRow* activityRow_ = nullptr;
        SettingsRow* pushRow_ = nullptr;

        SettingsCard* cleanup_ = nullptr;
        ToggleSwitch* echo_ = nullptr;
        ToggleSwitch* noise_ = nullptr;
        ToggleSwitch* gain_ = nullptr;
        SettingsRow* echoRow_ = nullptr;
        SettingsRow* noiseRow_ = nullptr;
        SettingsRow* gainCleanRow_ = nullptr;

        SettingsCard* video_ = nullptr;
        ToggleSwitch* hardwareVideo_ = nullptr;
        SettingsRow* hardwareVideoRow_ = nullptr;
        QLabel* hardwareVideoNote_ = nullptr;

        SettingsCard* keys_ = nullptr;
        QKeySequenceEdit* pushKey_ = nullptr;
        QKeySequenceEdit* muteKey_ = nullptr;
        SettingsRow* pushKeyRow_ = nullptr;
        SettingsRow* muteKeyRow_ = nullptr;
        QKeySequenceEdit* priorityKey_ = nullptr;
        QKeySequenceEdit* broadcastKey_ = nullptr;
        SettingsRow* priorityKeyRow_ = nullptr;
        SettingsRow* broadcastKeyRow_ = nullptr;
        QLabel* keysNote_ = nullptr;

        /** @brief One whisper key's row: what it reaches, its key, and its X. */
        struct WhisperRow {
            int id = 0;
            QComboBox* kind = nullptr;
            QKeySequenceEdit* key = nullptr;
        };
        SettingsCard* whisper_ = nullptr;
        QWidget* whisperRows_ = nullptr;
        QVector<WhisperRow> whisperKeys_;
        QPushButton* addWhisper_ = nullptr;
        QLabel* whisperNote_ = nullptr;

        SettingsCard* people_ = nullptr;
        QPushButton* resetPeople_ = nullptr;
        QLabel* peopleNote_ = nullptr;

        bool filling_ = false;
    };

}
