/**
 * @file EventDialog.h
 * @brief A new event, or one being changed: when, how it repeats, where, what it says and what it asks.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Card.h"
#include "src/model/Events.h"

#include <QDate>
#include <QDateTime>
#include <QDialog>
#include <QPair>
#include <QVector>

class QCheckBox;
class QComboBox;
class QDateEdit;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTimeEdit;

/**
 * @class EventDialog
 * @brief Writing an event.
 */
class EventDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief What may be picked: the channels it can be in. */
    struct Choices {
        QVector<QPair<quint64, QString>> places;
    };

    /** @brief An event as written, its times in this device's time. */
    struct Values {
        QString title;
        QString description;
        QString place;                     ///< Where, in words; empty for none.
        quint64 placeChannelId = 0;        ///< A channel it is in; 0 for none.
        QDateTime start;
        QDateTime end;                     ///< For one all day, the start of the day after its last.
        bool allDay = false;
        synapsys::model::events::Repeat repeat = synapsys::model::events::Repeat::None;
        QDate until;                       ///< Its last day; invalid for no end.
        int colour = 1;
        synapsys::model::cards::FormText questions;
        synapsys::model::cards::FormSpec spec;
    };

    EventDialog(const Choices& choices, const Values& start, bool editing, QWidget* parent = nullptr);

    /** @return What was written. */
    Values values() const;

private:
    /** @brief Offers saving once it is an event: named, and ending after it starts, within a fortnight. */
    void refresh();

    /** @brief Says how many questions it asks, and offers changing them. */
    void showQuestions();

    QLineEdit*      title_ = nullptr;
    QDateEdit*      date_ = nullptr;
    QTimeEdit*      startTime_ = nullptr;
    QDateEdit*      endDate_ = nullptr;
    QTimeEdit*      endTime_ = nullptr;
    QCheckBox*      allDay_ = nullptr;
    QComboBox*      repeat_ = nullptr;
    QCheckBox*      hasUntil_ = nullptr;
    QDateEdit*      until_ = nullptr;
    QComboBox*      colour_ = nullptr;
    QComboBox*      placeChannel_ = nullptr;
    QLineEdit*      place_ = nullptr;
    QPlainTextEdit* description_ = nullptr;
    QLabel*         questions_ = nullptr;
    QPushButton*    editQuestions_ = nullptr;
    QPushButton*    removeQuestions_ = nullptr;
    QLabel*         problem_ = nullptr;
    QPushButton*    save_ = nullptr;

    synapsys::model::cards::FormText words_;
    synapsys::model::cards::FormSpec spec_;
};
