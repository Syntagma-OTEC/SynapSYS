/**
 * @file HubBanners.h
 * @brief What an open Plexus Hub channel says over the channel page's own list and composer (17g-5, boards HubChannel
 *        and HubOffline): the host-offline banner, the move's banner or notice (17g-6d), why a call cannot be joined
 *        from here (17g-6c), and "History is on <host>" over the list's empty room while none could be fetched.
 * @author SashexSRB
 */

#pragma once

#include <QFrame>
#include <QWidget>

class QLabel;
class QProgressBar;
class QPushButton;
class UiMessageView;

/**
 * @class HubBanners
 * @brief The banners above the list while a hub channel is open; HubUiController fills them.
 */
class HubBanners : public QWidget {
    Q_OBJECT
public:
    explicit HubBanners(QWidget* parent = nullptr);

    /** @brief The list "History is on <host>" lies over (the channel page's). */
    void setList(UiMessageView* list);

    QFrame* offlineBanner() const { return banner_; }
    QWidget* emptyState() const { return empty_; }

    /** @return Whether the empty history is wanted (shown where it fits). */
    bool historyMissingShown() const { return emptyWanted_; }

    /**
     * @brief The banner while the host is offline (board HubOffline); hidden when @p offline is false.
     * @param host The host's shown name.
     * @param hub The hub's name.
     * @param since When it went; 0 for not known.
     */
    void setOffline(bool offline, const QString& host, const QString& hub, qint64 since);

    /** @brief "History is on <host>" over the list while none could be fetched; hidden when @p shown is false. */
    void setHistoryMissing(bool shown, const QString& host, const QString& homeName);

    /** @brief Lays the empty history over the list's room above its rows, where it fits. */
    void fitList();

    /** @brief Why a call cannot be joined from here ("Voice in <hub> needs <server> to relay calls."); empty hides it. */
    void setCallNote(const QString& note);

    /** @return The note's words, for the UI harness. */
    QString callNote() const;

    /**
     * @brief The banner while the hub moves (17g-6d): "<hub> is moving to <server>. Posting is paused." and how far it is.
     * @param title The first line.
     * @param line What the move is doing now; empty for none.
     * @param done Items copied; with @p total 0 no bar shows.
     */
    void setMoving(const QString& title, const QString& line, qint64 done, qint64 total);

    /** @brief The notice once the hub moved ("<hub> now lives on <server>."), with a cross that closes it. */
    void setMovedNotice(const QString& title);

    /** @brief Neither the move's banner nor its notice. */
    void hideMoveBanner();

    /** @return The move's banner or notice, for the UI harness. */
    QFrame* moveBanner() const { return move_; }

    /** @return Its words while it shows, for the UI harness. */
    QString moveBannerText() const;

    /** @brief Nothing shown: the hub channel was left. */
    void clear();

signals:
    /** @brief The move's notice was closed by its cross. */
    void movedNoticeClosed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    /** @brief Shown while any banner is. */
    void refreshShown();

    QFrame* banner_ = nullptr;
    QLabel* bannerIcon_ = nullptr;
    QLabel* bannerTitle_ = nullptr;
    QLabel* bannerLine_ = nullptr;
    QLabel* bannerSince_ = nullptr;
    QFrame* move_ = nullptr;          ///< The move's banner (moving) or notice (moved).
    QLabel* moveIcon_ = nullptr;
    QLabel* moveTitle_ = nullptr;
    QLabel* moveLine_ = nullptr;
    QProgressBar* moveBar_ = nullptr;
    QPushButton* moveClose_ = nullptr;
    QLabel* callNote_ = nullptr;
    UiMessageView* list_ = nullptr;
    QWidget* empty_ = nullptr;        ///< Over list_, a child of it.
    bool emptyWanted_ = false;        ///< setHistoryMissing(true): shown where it fits.
    QLabel* emptyIcon_ = nullptr;
    QLabel* emptyTitle_ = nullptr;
    QLabel* emptyLine_ = nullptr;
};
