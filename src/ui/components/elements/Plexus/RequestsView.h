/**
 * @file RequestsView.h
 * @brief The Requests view (17g-2b, board PlexusRequest): one card per request held here, from this server or a linked one.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/plexus/PlexusUi.h"

#include <QFrame>
#include <QList>

class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

/**
 * @class PersonPicture
 * @brief A person's round picture with their server's badge at its bottom right (no badge for someone here).
 */
class PersonPicture : public QWidget {
    Q_OBJECT
public:
    /**
     * @param side The picture's side (44 on a request's card, 64 in the profile).
     * @param badge The badge's side (18 on a card, 22 in the profile).
     * @param ringRole The palette role of what it sits on, for the badge's border.
     */
    PersonPicture(int side, int badge, const QString& ringRole, QWidget* parent = nullptr);

    /**
     * @brief Whose picture, and their server's alias (empty for someone here).
     * @param pictureHash Their picture's hash (17g-3): drawn once it is held and decoded; empty for their initial.
     */
    void setPerson(const QString& name, const QString& server, const QString& pictureHash = QString());

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    int side_;
    int badge_;
    QString ringRole_;
    QString name_;
    QString server_;
    QString pictureHash_;
};

/**
 * @class RequestsView
 * @brief The middle page behind the Messages list's Requests row.
 *
 * A linked server's request shows its first message's preview (opened with this device's signed prekey alone,
 * sanitized), Accept and Delete; one from this server (17b, held until verified) shows Verify to accept and
 * Decline. Nobody is told a request was seen. The settings for requests from other servers live in User Settings ›
 * Privacy, linked under the cards.
 */
class RequestsView : public QFrame {
    Q_OBJECT
public:
    explicit RequestsView(QWidget* parent = nullptr);

    /** @brief This server's name, for the note under a linked server's card ("… dropped on <home>"). */
    void setHome(const QString& home);

    /** @brief The cards to show, newest first, their ages counted from @p nowMs. */
    void setRows(const QList<synapsys::controller::plexusui::RequestRow>& rows, qint64 nowMs);

    /** @return The cards shown, for the UI harness. */
    const QList<synapsys::controller::plexusui::RequestRow>& rows() const { return rows_; }

    /** @return The words of an age, as a card says it ("10 min ago"). */
    static QString ageText(const synapsys::controller::plexusui::Age& age);

    /** @brief Sets the words again after a change of language. */
    void retranslate();

signals:
    /** @brief Accept on a linked server's request. */
    void acceptRequested(const QString& peer);

    /** @brief Delete on a linked server's request (silent: nothing reaches the sender). */
    void deleteRequested(const QString& peer);

    /** @brief Verify to accept on a request from this server (17b). */
    void verifyRequested(const QString& peer);

    /** @brief Decline on a request from this server (17b). */
    void declineRequested(const QString& peer);

    /** @brief "Request settings": User Settings › Privacy. */
    void settingsRequested();

    /** @brief "Block name@alias" on a linked server's request (17g-3b): the confirm pop-up comes next. */
    void blockRequested(const QString& peer);

protected:
    void changeEvent(QEvent* event) override;

private:
    /** @brief Makes the cards again from rows_. */
    void rebuild();

    /** @brief One card. */
    QWidget* card(const synapsys::controller::plexusui::RequestRow& row);

    QList<synapsys::controller::plexusui::RequestRow> rows_;
    qint64 nowMs_ = 0;
    QStringList signature_;   ///< What the cards were made from, ages as shown: setRows() makes them again only on a change.
    bool built_ = false;
    QScrollArea* scroll_ = nullptr;
    QWidget* cards_ = nullptr;
    QVBoxLayout* list_ = nullptr;
    QString home_;
    QWidget* emptyState_ = nullptr;     ///< No requests: an icon, a title, a line and the settings link, centered.
    QVBoxLayout* emptyLayout_ = nullptr;
    QLabel* emptyIcon_ = nullptr;
    QLabel* emptyTitle_ = nullptr;
    QLabel* empty_ = nullptr;
    QPushButton* settings_ = nullptr;
};
