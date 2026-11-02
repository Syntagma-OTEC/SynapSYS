/**
 * @file SelfPanel.h
 * @brief The logged-in account at the foot of the left column.
 * @author SashexSRB
 *
 * The logged-in account at the foot of the left column: the account's
 * picture with its presence set into it, its name, and its custom status,
 * or the presence in words when there is none. A click opens the account's
 * own card, a right click the choice of presence. A gear at its right end
 * opens the user settings.
 */

#pragma once

#include <QWidget>

#include "src/model/Presence.h"

class QToolButton;
class PanelButton;

namespace synapsys::model { class User; }

/**
 * @class SelfPanel
 * @brief Shows who is logged in, and opens their card when clicked.
 */
class SelfPanel : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Builds an empty panel.
     * @param parent Parent widget.
     */
    explicit SelfPanel(QWidget* parent = nullptr);

    /**
     * @brief Shows an account.
     * @param user The logged-in account, as the session holds it.
     */
    void setUser(const synapsys::model::User& user);

    /**
     * @brief Shows what the account shows of itself.
     * @param presence See ClientSession::shownPresence().
     */
    void setPresence(synapsys::model::Presence presence);

    /**
     * @brief The microphone and headphones buttons, shown while in a call.
     * @param inCall Whether to show them.
     * @param muted Whether one's microphone is off.
     * @param deafened Whether one hears nothing.
     */
    void setVoiceControls(bool inCall, bool muted, bool deafened);

    /** @return The height one line of name and one of status need, at the column's width. */
    QSize sizeHint() const override;

signals:
    /**
     * @brief The panel was clicked.
     * @param globalRect Where it is on screen, for the card to open against.
     */
    void clicked(const QRect& globalRect);

    /** @brief The settings button was clicked. */
    void settingsRequested();

    /**
     * @brief The panel was right-clicked, for the choice of presence.
     * @param globalPos Where, for the menu to open at.
     */
    void presenceMenuRequested(const QPoint& globalPos);
    void muteToggled();
    void deafenToggled();

protected:
    /** @brief Paints the picture, the name and the status. */
    void paintEvent(QPaintEvent* event) override;

    /** @brief Remembers a press, so a release outside is not a click. */
    void mousePressEvent(QMouseEvent* event) override;

    /** @brief A release over the panel after a press on it is a click. */
    void mouseReleaseEvent(QMouseEvent* event) override;

    /** @brief Lights the panel up while pointed at. */
    void enterEvent(QEnterEvent* event) override;

    /** @brief Stops lighting it up. */
    void leaveEvent(QEvent* event) override;

    /** @brief A right click asks for the choice of presence. */
    void contextMenuEvent(QContextMenuEvent* event) override;

    /** @brief Re-reads the presence text and the button's tooltip after a language switch. */
    void changeEvent(QEvent* event) override;

    /** @brief Keeps the button at the right end. */
    void resizeEvent(QResizeEvent* event) override;

private:
    /** @brief Re-reads the button's tooltip. */
    void retranslate();

    /** @brief Opens the user settings. */
    QToolButton* settings_ = nullptr;
    PanelButton* mic_ = nullptr;
    PanelButton* deafen_ = nullptr;
    bool inCall_ = false;

    /** @brief The account's username, which its picture is found by. */
    QString name_;

    /** @brief What the account is shown as: its display name, or its username. */
    QString shown_;

    QString avatar_;
    QString status_;
    synapsys::model::Presence presence_ = synapsys::model::Presence::Online;
    bool hovered_ = false;
    bool pressed_ = false;
};
