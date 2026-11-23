/**
 * @file FriendAddDialog.h
 * @brief The Add friend pop-up (17h, board FriendAdd): a name, name@server or a contact link, what happens next, and
 *        Send friend request.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QStringList>

class QLabel;
class QLineEdit;
class QPushButton;

/**
 * @class FriendAddDialog
 * @brief In-app pop-up over the main window (Overlay); stays open until the request went, showing why it did not.
 */
class FriendAddDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param homeName This server's name ("A name on <home>, …").
     * @param linkedAliases The linked servers' aliases here, to tell name@server apart from a server not linked.
     */
    FriendAddDialog(const QString& homeName, const QStringList& linkedAliases, QWidget* parent = nullptr);

    /** @brief Puts @p who in the field (a person's menu, or a request that failed). */
    void setAddress(const QString& who);

    /** @return What is in the field, trimmed. */
    QString address() const;

    /** @brief Says why the request did not go; empty hides it. */
    void showError(const QString& text);

    /** @brief While the request is on its way: the field and the button wait. */
    void setBusy(bool busy);
    bool busy() const { return busy_; }

    /** @return The words shown, in order, for the UI harness. */
    QStringList texts() const;

signals:
    /** @brief Send friend request, with what was typed. */
    void sendRequested(const QString& who);

private:
    /** @brief The notes and the button for what is typed. */
    void refresh();

    QString homeName_;
    QStringList linked_;
    bool busy_ = false;
    QLabel* title_ = nullptr;
    QLineEdit* field_ = nullptr;
    QLabel* hint_ = nullptr;
    QLabel* error_ = nullptr;
    QList<QLabel*> notes_;
    QPushButton* send_ = nullptr;
};
