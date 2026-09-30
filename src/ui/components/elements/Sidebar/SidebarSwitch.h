/**
 * @file SidebarSwitch.h
 * @brief The two tabs above the left column: the server's channels, or direct messages.
 * @author SashexSRB
 *
 * Discord keeps conversations behind its Home button, apart from any
 * server's channels; this is the same split within one column. The Messages
 * tab carries the count of unseen messages, so a conversation waiting for an
 * answer shows while the channels are up.
 */

#pragma once

#include <QWidget>

class QPushButton;

/**
 * @class SidebarSwitch
 * @brief Chooses which list fills the left column.
 */
class SidebarSwitch : public QWidget {
    Q_OBJECT
public:
    /** @brief The lists it switches between. */
    enum class Page {
        Channels, ///< The server's channel tree.
        Messages  ///< The direct-message conversations.
    };

    /**
     * @brief Builds the switch with the channels chosen.
     * @param parent Parent widget.
     */
    explicit SidebarSwitch(QWidget* parent = nullptr);

    /** @return The list chosen. */
    Page page() const { return page_; }

    /**
     * @brief Chooses a list, as if its tab were clicked.
     * @param page The list.
     */
    void setPage(Page page);

    /**
     * @brief Shows how many direct messages are unseen.
     * @param count The number; 0 hides the count.
     */
    void setUnreadCount(int count);

    /** @brief Re-reads the tabs' text after a language switch. */
    void retranslate();

signals:
    /**
     * @brief A different list was chosen.
     * @param page The list now chosen.
     */
    void pageChanged(SidebarSwitch::Page page);

private:
    /** @brief The list chosen. */
    Page page_ = Page::Channels;

    QPushButton* channels_ = nullptr;
    QPushButton* messages_ = nullptr;
};
