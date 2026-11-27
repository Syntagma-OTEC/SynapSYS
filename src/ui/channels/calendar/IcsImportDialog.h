/**
 * @file IcsImportDialog.h
 * @brief What a calendar file holds, as a list to tick: the events to make in the open calendar.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QString>
#include <QVector>

class QComboBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;

/** @brief Shows the events of a file, each with a box; ChannelCalendarSource makes the ones left ticked. */
class IcsImportDialog : public QDialog {
    Q_OBJECT

public:
    /** @brief One event as listed. Every text is anyone's: drawn as it is, never as markup. */
    struct Row {
        QString title;
        QString when;        ///< When it is, and how often.
        QString note;        ///< What is amiss or left out of it; empty for nothing.
        bool    checked = true;
    };

    /** @brief @p leftOut: What the file held that is not listed, in words; empty for nothing. */
    IcsImportDialog(const QString& fileName, const QVector<Row>& rows, const QString& leftOut, int colour, QWidget* parent = nullptr);

    /** @return The colour picked, for every event made: an index of model::lists::colourOf(). */
    int colour() const;

    /** @return The rows ticked, as indexes into the rows given. */
    QVector<int> picked() const;

private:
    void toggle(QListWidgetItem* item);
    void setAll(bool checked);
    void refresh();

    QVector<Row>  rows_;
    QListWidget*  list_ = nullptr;
    QComboBox*    colour_ = nullptr;
    QLabel*       count_ = nullptr;
    QPushButton*  import_ = nullptr;

    friend class IcsImportDelegate;
};
