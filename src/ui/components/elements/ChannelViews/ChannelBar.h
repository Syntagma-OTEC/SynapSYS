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

#include <QStringList>
#include <QVector>
#include <QWidget>

class QLabel;
class QPushButton;
class QSpacerItem;

namespace synapsys::ui { class ModerationChip; }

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

    /** @return A quieter button before it, as "History"; hidden until a controller gives it words. */
    QPushButton* secondaryButton() const { return secondary_; }

    /**
     * @brief Offers views of the open channel to switch between, as "Board, Table, Checklist", @p current picked.
     *        Empty for none.
     */
    void setTabs(const QStringList& names, int current);

    /** @return Which view is picked; -1 with none offered. */
    int currentTab() const;

    /**
     * @brief Shows where in the open channel its reader is, after its name, as "wiki / Server setup / Docker":
     *        each place but the last leads there. Empty for none.
     */
    void setPath(const QStringList& places);

    /**
     * @brief Offers stepping through the open channel by a span after its name, as "‹ October 2026 › Today";
     *        empty for none.
     */
    void setNavigator(const QString& span);

    /** @brief Says something about the open channel after its name and a line, muted, as "When are you free? · asked by misato"; empty for none. */
    void setNote(const QString& note);

    /**
     * @brief Shows a channel's slow mode and lock as chips before the buttons.
     *
     * Kept across setChannel(), which the tree reloads call: the channel's
     * own controller sets them for whatever channel is open. A conversation
     * or nothing shown clears them.
     *
     * @param slow The slow mode chip's text, empty for none.
     * @param lock The lock chip's text, empty for none.
     * @param lockedOut Whether the lock keeps this account from writing, which draws that chip in the warning colour.
     */
    void setModeration(const QString& slow, const QString& lock, bool lockedOut);

signals:
    /** @brief The channel's name before a trail was clicked: back to the channel. */
    void backRequested();

    /** @brief A place on the path was clicked, by its index. */
    void pathClicked(int index);

    /** @brief A view was picked, by its index. */
    void tabClicked(int index);

    /** @brief The navigator's "‹", "›" and "Today". */
    void navigatePrevious();
    void navigateNext();
    void navigateToday();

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
    QString note_;
    QStringList path_;
    /** @brief Where the way back is, as last painted. */
    QRect back_;
    /** @brief Where each place on the path that leads somewhere is, as last painted. */
    QVector<QRect> pathBoxes_;
    QWidget* tabs_ = nullptr;
    class QButtonGroup* tabGroup_ = nullptr;
    QStringList tabNames_;
    QPushButton* secondary_ = nullptr;
    QPushButton* action_ = nullptr;
    QWidget* chips_ = nullptr;      ///< The slow mode and lock chips; see setModeration().
    synapsys::ui::ModerationChip* slowChip_ = nullptr;
    synapsys::ui::ModerationChip* lockChip_ = nullptr;

    /** @brief The navigator, after the name and a line, and the room the name takes before it. */
    QWidget* navigator_ = nullptr;
    QLabel* span_ = nullptr;
    QSpacerItem* nameRoom_ = nullptr;

    /** @brief How wide the name is drawn while a navigator follows it. */
    int nameWidth() const;

    /** @brief Makes room for the name before the navigator, as wide as it is now. */
    void placeNavigator();
};
