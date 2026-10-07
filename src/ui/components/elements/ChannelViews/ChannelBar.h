/**
 * @file ChannelBar.h
 * @brief The bar over the middle of the chat: what is open there.
 * @author SashexSRB
 *
 * A channel by its kind's glyph and its name, a conversation by the name of
 * whoever it is with. The server's own message is under its name in the
 * left column, not here.
 */

#pragma once

#include "src/model/ChannelType.h"

#include <QWidget>

class QPushButton;

/**
 * @class ChannelBar
 * @brief Says which channel or conversation the middle of the chat shows.
 */
class ChannelBar : public QWidget {
    Q_OBJECT
public:
    explicit ChannelBar(QWidget* parent = nullptr);

    /** @brief Shows a channel. */
    void setChannel(synapsys::model::ChannelType type, const QString& name);

    /** @brief Shows a conversation with @p peerName. */
    void setConversation(const QString& peerName);

    /** @brief Shows nothing: no channel is open. */
    void clear();

    /**
     * @brief Shows a place inside the open channel after its name, as "help / A post",
     *        the name leading back; empty for the channel itself.
     */
    void setTrail(const QString& place);

    /** @return The place shown after the channel's name; empty for none. */
    QString trail() const { return trail_; }

    /**
     * @return The button at the bar's right end for what the open channel offers, as "New post";
     *         hidden until a controller gives it words.
     */
    QPushButton* actionButton() const { return action_; }

signals:
    /** @brief The channel's name before a trail was clicked: back to the channel. */
    void backRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    enum class Shows { Nothing, Channel, Conversation };

    Shows shows_ = Shows::Nothing;
    synapsys::model::ChannelType type_ = synapsys::model::ChannelType::Text;
    QString name_;
    QString trail_;
    /** @brief Where the way back is, as last painted. */
    QRect back_;
    QPushButton* action_ = nullptr;
};
