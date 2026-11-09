#pragma once

#include <QSet>
#include <QVector>
#include <QWidget>

class QPushButton;
class QScrollArea;
class QStackedWidget;

/** @brief Someone in a streaming channel's call, as its People tab lists them. */
struct StreamPerson {
    quint64 userId = 0;
    QString name;      ///< What they are shown as.
    QString username;  ///< For their picture and initial.
    QString avatar;    ///< Their picture, base64; empty for their initial.
    QString detail;    ///< The second line: what they show, how many watch; empty for none.
    bool screen = false;
    bool camera = false;
    bool muted = false;     ///< By themselves or a moderator.
    bool watching = false;  ///< Only watching: not in the talk.
    bool speaking = false;
    bool you = false;
};

/**
 * @class StreamSide
 * @brief A streaming channel's right-hand column (board VCStreamSide): People and Chat.
 *
 * People lists the call in three groups: LIVE, IN VOICE and WATCHING, with
 * what each shows and whether they are muted. Chat holds the channel's chat,
 * which ChatPage moves into chatHost() while a streaming channel is open;
 * it is readable without joining, as the chat under the streams was.
 */
class StreamSide : public QWidget {
    Q_OBJECT

public:
    enum class Tab { People, Chat };

    explicit StreamSide(QWidget* parent = nullptr);

    /** @brief Who is in the call, by group; each in the order to list them. */
    void setPeople(const QVector<StreamPerson>& live, const QVector<StreamPerson>& inVoice, const QVector<StreamPerson>& watching);

    /** @brief Who is talking changed; nothing else did. */
    void setSpeaking(const QSet<quint64>& userIds);

    Tab tab() const { return tab_; }
    void setTab(Tab tab);

    /** @return Where the chat goes: a plain widget with a vertical layout, on the Chat tab. */
    QWidget* chatHost() const { return chatHost_; }

    /** @brief As wide as the column wants; a height the column takes as its least, as the members list's would be. */
    QSize sizeHint() const override { return { 256, 300 }; }

signals:
    /** @brief Someone's row was clicked: their menu, at @p globalPos. */
    void personMenuRequested(quint64 userId, const QPoint& globalPos);

protected:
    void changeEvent(QEvent* event) override;

private:
    void retranslate();

    Tab tab_ = Tab::People;
    QPushButton* peopleTab_ = nullptr;
    QPushButton* chatTab_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    class PeopleList* people_ = nullptr;
    QWidget* chatHost_ = nullptr;
    int count_ = 0;
};
