/**
 * @file VoiceChannelEditor.h
 * @brief Channels settings › a voice channel › Voice: its sound quality and how its rooms go (board VCVoiceRoom).
 *
 * For Manage Channels. Changes are kept here until Save changes; the server's
 * answer comes back as the channel's rooms update.
 */

#pragma once

#include <QWidget>

class QButtonGroup;
class QSpinBox;
class ToggleSwitch;

namespace synapsys::ui { class SaveBar; }

/**
 * @class VoiceChannelEditor
 * @brief The Voice tab's form: bitrate, temporary rooms, most rooms, the default people limit.
 */
class VoiceChannelEditor : public QWidget {
    Q_OBJECT
public:
    /** @brief What the form holds. */
    struct Values {
        int bitrate = 96;          ///< kbps: 64, 96, 128 or 256.
        bool tempRooms = true;
        int maxRooms = 25;
        int defaultLimit = 0;
        int videoCap = 2;          ///< Streaming: 0 720p30, 1 1080p30, 2 1080p60.
        int maxStreams = 16;       ///< Streaming: 1 to 16 people live at once.

        bool operator==(const Values& o) const {
            return bitrate == o.bitrate && tempRooms == o.tempRooms && maxRooms == o.maxRooms && defaultLimit == o.defaultLimit
                && videoCap == o.videoCap && maxStreams == o.maxStreams;
        }
        bool operator!=(const Values& o) const { return !(*this == o); }
    };

    explicit VoiceChannelEditor(QWidget* parent = nullptr);

    /** @return The channel the form is for; 0 for none. */
    quint64 channel() const { return channel_; }

    /** @brief Shows @p channelId's settings as last heard; what is being changed for the same channel stays. */
    void setValues(quint64 channelId, const Values& saved);

    /**
     * @brief Shows @p channelId with nothing of any other channel's, and nothing to change yet.
     *
     * For a channel whose settings have not come: the form is greyed out and
     * holds the defaults until setValues() brings the real ones, so a Save can
     * never send one channel's numbers under another's name.
     */
    void clear(quint64 channelId);

    /** @brief Puts back what was last saved, dropping what was changed here. */
    void discard();

    /** @brief A streaming channel shows its video settings instead of rooms. */
    void setStreaming(bool streaming);

    /** @return Whether something differs from what is saved. */
    bool dirty() const;

signals:
    void saveRequested(quint64 channelId, const Values& values);

private:
    Values current() const;
    void fill(const Values& v);
    void refreshDirty();

    quint64 channel_ = 0;
    bool known_ = false;
    Values saved_;
    QButtonGroup* bitrate_ = nullptr;
    ToggleSwitch* tempRooms_ = nullptr;
    QSpinBox* maxRooms_ = nullptr;
    QSpinBox* defaultLimit_ = nullptr;
    QWidget* roomsCard_ = nullptr;
    QWidget* videoCard_ = nullptr;
    QButtonGroup* videoCap_ = nullptr;
    QSpinBox* maxStreams_ = nullptr;
    synapsys::ui::SaveBar* bar_ = nullptr;
};
