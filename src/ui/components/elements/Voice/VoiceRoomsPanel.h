#pragma once

#include <QFrame>
#include <QPixmap>
#include <QVector>

class QPushButton;
class QScrollArea;

/** @brief One person in a call, as the rooms panel and the channel list show them. */
struct VoiceFace {
    quint64 userId = 0;
    QString name;      ///< What they are shown as.
    QString username;  ///< For their picture and initial.
    QString avatar;    ///< Their picture, base64; empty for their initial.
    bool you = false;
    bool speaking = false;
    bool muted = false;
    bool deafened = false;
    bool serverMuted = false;
    bool serverDeafened = false;
    QPixmap picture;   ///< Their face, already drawn, where a list needs it ready (ChannelItemDelegate).
};

/**
 * @class VoiceRoomsPanel
 * @brief A voice channel's rooms and who is in them, above its chat (board VCRooms).
 *
 * Everyone who sees the channel sees who is in it, without joining.
 * Double-clicking a room, or its Join button, joins it; right-clicking a
 * person asks for their menu. Rooms beyond the lobby come in 14d; until then
 * the lobby is the only room.
 */
class VoiceRoomsPanel : public QFrame {
    Q_OBJECT

public:
    explicit VoiceRoomsPanel(QWidget* parent = nullptr);

    /**
     * @param people Everyone in the call.
     * @param here Whether this device is in it.
     * @param joinable Whether it may join: not in it, and able to.
     * @param kbps The call's voice quality, for the header's pill.
     */
    void setCall(const QVector<VoiceFace>& people, bool here, bool joinable, int kbps);

    /** @brief Who is talking changed; nothing else did. */
    void setSpeaking(const QSet<quint64>& userIds);

    /** @brief The tallest the panel may grow before its list scrolls. */
    void setMaxListHeight(int px);

    QSize sizeHint() const override;

signals:
    void joinRequested();
    void personMenuRequested(quint64 userId, const QPoint& globalPos);

protected:
    void changeEvent(QEvent* event) override;

private:
    class List;

    void retranslate();
    void refit();

    List* list_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QPushButton* join_ = nullptr;
    QWidget* header_ = nullptr;
    int maxListHeight_ = 400;
    int people_ = 0;
    int kbps_ = 96;
};
