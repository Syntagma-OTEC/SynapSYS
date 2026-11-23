/**
 * @file ThreadPanel.h
 * @brief A thread, open in the right-hand column: its name, its messages and a composer of its own.
 * @author SashexSRB
 *
 * Over the messages, the thread's name, the channel it belongs to and how
 * many follow it, with a menu of what may be done with it and a cross that
 * closes it. The messages and the composer are the same widgets as the
 * channel's; ThreadController binds and drives them.
 */

#pragma once

#include <QWidget>

class DynQTextEdit;
class QToolButton;
class ThreadPanelHeader;
class UiMessageView;

/**
 * @class ThreadPanel
 * @brief The open thread, where the members list is.
 */
class ThreadPanel : public QWidget {
    Q_OBJECT
public:
    /** @param parent The page it is part of. */
    explicit ThreadPanel(QWidget* parent);

    /** @return The thread's messages. */
    UiMessageView* view() const { return view_; }

    /** @return The composer writing in the thread. */
    DynQTextEdit* input() const { return input_; }

    /** @return The button opening the thread's menu, what the menu hangs from. */
    QToolButton* menuButton() const { return menu_; }

    /**
     * @brief Says which thread is open.
     * @param name Its name.
     * @param channelName The channel it belongs to.
     * @param followers How many follow it.
     * @param state Locked or archived, in words, for a chip after its name; empty for none.
     * @param archived Whether that chip is an archive's rather than a lock's.
     * @param isPrivate Whether it is a private thread, which the line under its name says.
     */
    void setThread(const QString& name, const QString& channelName, int followers, const QString& state = QString(),
                   bool archived = false, bool isPrivate = false);

    /** @brief Shows the header with the thread's name and buttons, or not: in the middle, the channel's bar says. */
    void setHeaderVisible(bool visible);

    /**
     * @brief A Plexus Hub thread (17g-6a): no name, no menu, no following; the header says @p title over @p line.
     * @param title "Thread".
     * @param line "#lobby · 3 replies".
     */
    void setHubThread(const QString& title, const QString& line);

signals:
    /** @brief The cross was clicked. */
    void closeRequested();

    /** @brief The menu button was clicked. */
    void menuRequested();

protected:
    /** @brief Re-reads the header after a language switch. */
    void changeEvent(QEvent* event) override;

private:
    ThreadPanelHeader* header_ = nullptr;
    QToolButton*       menu_   = nullptr;
    QToolButton*       close_  = nullptr;
    UiMessageView*     view_   = nullptr;
    DynQTextEdit*      input_  = nullptr;
};
