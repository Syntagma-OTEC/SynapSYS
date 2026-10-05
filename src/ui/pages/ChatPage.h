/**
 * @file ChatPage.h
 * @brief The main window's page for a login: channels and conversations, messages, members.
 * @author SashexSRB
 *
 * Down the left, the server's header, the tabs choosing between its
 * channels and the direct conversations, the list they choose, and the
 * logged-in account at the foot; in the middle the messages and the
 * composer; on the right the members. The page lays all of that out; what
 * any of it does is the controllers', which reach the widgets through
 * form().
 */

#pragma once

#include <QWidget>

class QStackedWidget;
class QToolButton;
class SelfPanel;
class ServerHeader;
class SidebarSwitch;

namespace Ui {
class ChatPage;
}

/**
 * @class ChatPage
 * @brief The chat, as one page of the main window.
 */
class ChatPage : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Builds the page and its left column.
     * @param parent Parent widget.
     */
    explicit ChatPage(QWidget* parent = nullptr);

    /** @brief Releases the generated form. */
    ~ChatPage() override;

    /** @return The Designer form, whose widgets the controllers work with. */
    Ui::ChatPage* form() const { return ui_; }

    /** @return The server's name and settings, at the top of the left column. */
    ServerHeader* serverHeader() const { return serverHeader_; }

    /** @return The tabs choosing channels or conversations. */
    SidebarSwitch* sidebarSwitch() const { return sidebarSwitch_; }

    /** @return The logged-in account, at the foot of the left column. */
    SelfPanel* selfPanel() const { return selfPanel_; }

    /** @return The button beside the message of the day that opens the pinned messages. */
    QToolButton* pinsButton() const { return pinsButton_; }

protected:
    /** @brief Re-reads the form's text after a language switch. */
    void changeEvent(QEvent* event) override;

private:
    /** @brief Puts the header and the tabs above the lists, and the account panel under them. */
    void buildSidebar();

    /** @brief Puts the card with the pin button above the members list. */
    void buildPinsCard();

    /** @brief Re-reads the pin button's text and tooltip. */
    void retranslatePins();

    Ui::ChatPage* ui_;
    ServerHeader*   serverHeader_  = nullptr;
    SidebarSwitch*  sidebarSwitch_ = nullptr;
    QStackedWidget* sidebarPages_  = nullptr;
    SelfPanel*      selfPanel_     = nullptr;
    QToolButton*    pinsButton_    = nullptr;
};
