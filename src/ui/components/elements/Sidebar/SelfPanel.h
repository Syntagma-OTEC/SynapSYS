/**
 * @file SelfPanel.h
 * @brief The logged-in account at the foot of the left column.
 * @author SashexSRB
 *
 * The logged-in account at the foot of the left column: the account's
 * picture with its presence set into it, its name, and its custom status,
 * or the presence in words when there is none. A click opens the account's
 * own card. Two buttons at its right end open the user settings and
 * disconnect.
 */

#pragma once

#include <QWidget>

class QToolButton;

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

    /** @brief The disconnect button was clicked. */
    void disconnectRequested();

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

    /** @brief Re-reads the presence text and the buttons' tooltips after a language switch. */
    void changeEvent(QEvent* event) override;

    /** @brief Keeps the buttons at the right end. */
    void resizeEvent(QResizeEvent* event) override;

private:
    /** @brief Re-reads the buttons' tooltips. */
    void retranslate();

    /** @brief Opens the user settings. */
    QToolButton* settings_ = nullptr;

    /** @brief Disconnects. */
    QToolButton* disconnect_ = nullptr;

    QString name_;
    QString avatar_;
    QString status_;
    bool hovered_ = false;
    bool pressed_ = false;
};
