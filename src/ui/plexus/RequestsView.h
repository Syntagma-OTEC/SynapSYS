/**
 * @file RequestsView.h
 * @brief The Requests view (17g-2b, board PlexusRequest): one card per request held here, from this server or a linked one.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/plexus/PlexusUi.h"

#include <QFrame>
#include <QList>

class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace synapsys::ui { class EmptyState; }

/** @brief The Requests page: a linked server's with its preview, Accept and Delete; this server's with Verify and Decline. */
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
    synapsys::ui::EmptyState* emptyState_ = nullptr;   ///< No requests: an icon, a title, a line and the settings link.
    QPushButton* settings_ = nullptr;
};
