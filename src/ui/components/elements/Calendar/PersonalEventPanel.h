/**
 * @file PersonalEventPanel.h
 * @brief My calendar's side panel: the event open, and what comes next.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/components/elements/ChannelViews/SidePanel.h"

#include <QColor>
#include <QString>
#include <QVector>

class QLabel;
class QPushButton;
class QVBoxLayout;
class QWidget;

/**
 * @class PersonalEventPanel
 * @brief Beside My calendar: the open event (when, where, its reminder, Edit and Delete), then the next ones.
 *
 * Nothing of a server's is here: no answers, nobody going, no discussion.
 */
class PersonalEventPanel : public SidePanel {
    Q_OBJECT

public:
    /** @brief The open event, in words. */
    struct Data {
        bool    shown = false;   ///< False: only what comes next.
        QString when;            ///< "TUESDAY 3 NOVEMBER · 18:00–18:45"
        QString title;
        QString byline;          ///< "Market Street 12 · does not repeat"
        QString description;
        QString reminder;        ///< "1 hour before · 17:00"; empty for none.
    };

    /** @brief One of the next occurrences. */
    struct Next {
        QString eventId;
        qint64  occurrence = 0;
        QString when;            ///< "Today", "Thu", "14 Nov".
        QString title;           ///< "18:00 Dentist".
        QColor  colour;
        bool    today = false;
    };

    explicit PersonalEventPanel(QWidget* parent = nullptr);

    void setData(const Data& data);
    void setNext(const QVector<Next>& next);

signals:
    void editRequested();
    void deleteRequested();
    void nextActivated(const QString& eventId, qint64 occurrence);

private:
    QWidget*     event_ = nullptr;
    QLabel*      when_ = nullptr;
    QLabel*      title_ = nullptr;
    QLabel*      byline_ = nullptr;
    QLabel*      description_ = nullptr;
    QWidget*     reminderBox_ = nullptr;
    QLabel*      reminder_ = nullptr;
    QPushButton* edit_ = nullptr;
    QPushButton* delete_ = nullptr;
    QVBoxLayout* next_ = nullptr;
    QLabel*      nothingNext_ = nullptr;
};
