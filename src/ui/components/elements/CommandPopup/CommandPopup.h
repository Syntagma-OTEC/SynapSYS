/**
 * @file CommandPopup.h
 * @brief The list over the composer when a message starts with "/": the commands the user may use here.
 * @author SashexSRB
 *
 * Each row has a mark, the command's name, what it does and the options it
 * asks for. The composer keeps the keys: up and down choose, Tab or Enter
 * picks, Escape closes. What it lists came from the server, which lists only
 * what this user may use in this channel; every word is drawn as plain text.
 */
#pragma once

#include <QFrame>
#include <QJsonArray>

class QLabel;
class QListWidget;

class CommandPopup : public QFrame {
    Q_OBJECT
public:
    explicit CommandPopup(QWidget* parent = nullptr);

    /** @brief Shows these commands, the one chosen before kept chosen when it is still there. */
    void setCommands(const QJsonArray& commands);

    /** @return How many it lists. */
    int count() const;

    /** @return The command chosen, by its name. */
    QString current() const;

    /** @brief Moves the choice up or down, round the ends. */
    void move(int step);

signals:
    /** @brief One was clicked. */
    void picked(const QString& name);

private:
    QLabel* heading_ = nullptr;
    QListWidget* list_ = nullptr;
    QLabel* hint_ = nullptr;
};
