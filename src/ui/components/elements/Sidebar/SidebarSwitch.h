/**
 * @file SidebarSwitch.h
 * @brief The tabs above the left column: the server's channels, its Plexus Hubs, direct messages, or personal notes.
 * @author SashexSRB
 *
 * Conversations are kept apart from the server's channels, and both from the
 * notebooks kept on this device, the three sharing one column with a tab
 * each, an icon each with its name in the tooltip. The Messages tab carries
 * the count of unseen messages, so a conversation waiting for an answer shows
 * while the channels are up.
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
        Hubs,     ///< The Plexus Hubs this server hosts or takes part in (17g-5).
        Messages, ///< The direct-message conversations.
        Personal  ///< The notebooks on this device.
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

    /** @brief Shows or hides the Personal tab: with the server column, Personal is at the column's foot instead. */
    void setPersonalShown(bool shown);

    /**
     * @brief Shows how many direct messages are unseen.
     * @param count The number; 0 hides the count.
     */
    void setUnreadCount(int count);

    /**
     * @brief Shows or hides the Hubs tab (17g-5, D2): only while the server hosts or takes part in a hub this member
     *        sees. Hidden while chosen, the channels are chosen instead.
     */
    void setHubsShown(bool shown);

    /** @return Whether the Hubs tab shows. */
    bool hubsShown() const;

    /** @brief The dot on the Hubs tab: unread hub posts (D2). */
    void setHubsUnread(bool unread);

    /** @return The Hubs tab, for the UI harness. */
    QPushButton* hubsTab() const { return hubs_; }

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
    QPushButton* hubs_ = nullptr;
    QPushButton* messages_ = nullptr;
    QPushButton* personal_ = nullptr;

    /** @brief Paints the tabs' icons in the theme's colours: bright for the chosen one. */
    void refreshIcons();
};
