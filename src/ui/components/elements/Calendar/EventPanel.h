/**
 * @file EventPanel.h
 * @brief One occurrence of an event, beside its calendar: when, what, who is going, and saying whether one is.
 * @author SashexSRB
 *
 * As the board has it: when it is, its title, who organised it and where,
 * what it says, the three answers with how many gave each, this account's
 * answers to what it asks, where it happens with a way in, its discussion,
 * who is going, and its reminder and export. What
 * is shown comes from the controller; what is done here is only asked for.
 */

#pragma once

#include <QColor>
#include <QPair>
#include <QString>
#include <QVector>
#include "src/ui/components/elements/ChannelViews/SidePanel.h"

class QLabel;
class QPushButton;
class QVBoxLayout;
class EventPeople;

/**
 * @class EventPanel
 * @brief An occurrence of an event, and answering it.
 */
class EventPanel : public SidePanel {
    Q_OBJECT
public:
    /** @brief Someone going: their name, and their picture or the one made for them. */
    struct Person {
        QString name;
        QString username;   ///< Whose picture, or whose made one, stands for them.
        QString picture;   ///< Base64; empty for the initial.
    };

    /** @brief What the panel shows. */
    struct Data {
        QString when;          ///< "SATURDAY 17 OCTOBER · 19:00–22:00"
        QString title;
        QString byline;        ///< "by mira · in Lounge · repeats monthly"
        QString description;
        bool    loading = false;
        int     going = 0;
        int     maybe = 0;
        int     cant = 0;
        QString mine;          ///< "going", "maybe", "cant"; empty for none.
        bool    mayAnswer = false;
        bool    asks = false;  ///< It has questions for whoever comes.
        QVector<QPair<QString, QString>> answers;   ///< This account's: each question, and what it said.
        QVector<Person> people;                     ///< The first few going.
        int     moreGoing = 0;
        QString reminder;      ///< "Reminder 1 hour before", or "No reminder".
        bool    mayChange = false;
        bool    mayReadAnswers = false;

        // Where it happens when that is a call: "Lounge › Raid team", and whether it may be joined now.
        QString place;          ///< Empty when it happens in no voice or streaming channel.
        bool    placeStreaming = false;
        bool    joinOpen = false;   ///< From kJoinEarlyMs before it starts until it ends.
        bool    mayJoin = false;    ///< This account may connect there.
        int     replies = -1;       ///< Its discussion's messages; -1 while it has none.
    };

    explicit EventPanel(QWidget* parent = nullptr);

    void setData(const Data& data);

signals:
    /** @brief One of the three answers was clicked: @p status, or "" when it was this account's and is taken back. */
    void rsvpRequested(const QString& status);

    void changeAnswersRequested();
    void reminderRequested(const QPoint& globalPos);
    void exportRequested();
    void answersRequested();
    void editRequested();
    void deleteRequested();
    void joinRequested();
    void discussRequested();

private:
    QLabel*      when_ = nullptr;
    QLabel*      byline_ = nullptr;
    QLabel*      description_ = nullptr;
    QPushButton* going_ = nullptr;
    QPushButton* maybe_ = nullptr;
    QPushButton* cant_ = nullptr;
    QWidget*     answersBox_ = nullptr;
    QVBoxLayout* answerRows_ = nullptr;
    QLabel*      moreGoing_ = nullptr;
    QLabel*      nobodyGoing_ = nullptr;
    EventPeople* people_ = nullptr;
    QPushButton* reminder_ = nullptr;
    QPushButton* export_ = nullptr;
    QPushButton* readAnswers_ = nullptr;
    QPushButton* edit_ = nullptr;
    QPushButton* delete_ = nullptr;
    QWidget*     where_ = nullptr;
    QLabel*      whereIcon_ = nullptr;
    QLabel*      placeName_ = nullptr;
    QPushButton* join_ = nullptr;
    QPushButton* discuss_ = nullptr;
    QLabel*      replies_ = nullptr;

    Data data_;
};
