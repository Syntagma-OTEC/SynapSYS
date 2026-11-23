/**
 * @file AvailabilityPollDialog.h
 * @brief A new availability poll: what it asks, which days, between which times, and when it closes.
 * @author SashexSRB
 */

#pragma once

#include <QDate>
#include <QDialog>

class QComboBox;
class QDateEdit;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

/**
 * @class AvailabilityPollDialog
 * @brief Asking when people are free.
 */
class AvailabilityPollDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief When a poll closes. */
    enum class Closes { ByHand, InADay, InThreeDays, InAWeek, AfterLastDay };

    /** @brief A poll as asked, its days and times in this device's time. */
    struct Values {
        QString title;
        QDate   firstDay;
        int     days = 7;
        int     fromMinute = 17 * 60;
        int     toMinute = 23 * 60;
        Closes  closes = Closes::AfterLastDay;
    };

    /**
     * @param replacing Whether a poll that is still open will be replaced by this one: said, before it is.
     */
    explicit AvailabilityPollDialog(bool replacing, QWidget* parent = nullptr);

    Values values() const;

private:
    /** @brief Offers starting it once it is one: asked, and ending after it starts. */
    void refresh();

    QLineEdit*   title_ = nullptr;
    QDateEdit*   firstDay_ = nullptr;
    QSpinBox*    days_ = nullptr;
    QComboBox*   from_ = nullptr;
    QComboBox*   to_ = nullptr;
    QComboBox*   closes_ = nullptr;
    QLabel*      problem_ = nullptr;
    QPushButton* start_ = nullptr;
};
