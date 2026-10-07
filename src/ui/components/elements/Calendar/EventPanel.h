/**
 * @file EventPanel.h
 * @brief One occurrence of an event, beside its calendar: when, what, who is going, and saying whether one is.
 * @author SashexSRB
 *
 * As the board has it: when it is, its title, who organised it and where,
 * what it says, the three answers with how many gave each, this account's
 * answers to what it asks, who is going, and its reminder and export. What
 * is shown comes from the controller; what is done here is only asked for.
 */

#pragma once

#include <QColor>
#include <QPair>
#include <QString>
#include <QVector>
#include <QWidget>

class QLabel;
class QPushButton;
class QVBoxLayout;
class EventPeople;

/**
 * @class EventPanel
 * @brief An occurrence of an event, and answering it.
 */
class EventPanel : public QWidget {
    Q_OBJECT
public:
    /** @brief Someone going, as a circle: their picture, or their initial on their colour. */
    struct Person {
        QString name;
        QColor  colour;
        QString picture;   ///< Base64; empty for the initial.
    };

    /** @brief What the panel shows. */
    struct Data {
        QString when;          ///< "SATURDAY 17 OCTOBER · 19:00–22:00"
        QString title;
        QString byline;        ///< "by misato · in Lounge · repeats monthly"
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
    };

    explicit EventPanel(QWidget* parent = nullptr);

    void setData(const Data& data);

signals:
    void closeRequested();

    /** @brief One of the three answers was clicked: @p status, or "" when it was this account's and is taken back. */
    void rsvpRequested(const QString& status);

    void changeAnswersRequested();
    void reminderRequested(const QPoint& globalPos);
    void exportRequested();
    void answersRequested();
    void editRequested();
    void deleteRequested();

private:
    QLabel*      when_ = nullptr;
    QLabel*      title_ = nullptr;
    QLabel*      byline_ = nullptr;
    QLabel*      description_ = nullptr;
    QPushButton* going_ = nullptr;
    QPushButton* maybe_ = nullptr;
    QPushButton* cant_ = nullptr;
    QWidget*     answersBox_ = nullptr;
    QVBoxLayout* answerRows_ = nullptr;
    QWidget*     goingBox_ = nullptr;
    QLabel*      goingHeading_ = nullptr;
    EventPeople* people_ = nullptr;
    QPushButton* reminder_ = nullptr;
    QPushButton* export_ = nullptr;
    QPushButton* readAnswers_ = nullptr;
    QPushButton* edit_ = nullptr;
    QPushButton* delete_ = nullptr;

    Data data_;
};
