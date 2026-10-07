/**
 * @file ListDialogs.h
 * @brief Writing a list item, and setting a list's columns and labels.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Lists.h"

#include <QDialog>
#include <QPair>
#include <QStringList>
#include <QVector>

class QCheckBox;
class QComboBox;
class QDateEdit;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QVBoxLayout;
class QWidget;

/**
 * @class ListItemDialog
 * @brief A new item, or one being changed: its title, description, checklist, column, label, assignee and due date.
 */
class ListItemDialog : public QDialog {
    Q_OBJECT
public:
    struct Choices {
        QVector<QPair<QString, QString>> columns;   ///< Ids and names, in order.
        QVector<QPair<QString, QString>> labels;
        QVector<QPair<quint64, QString>> members;
    };

    struct Values {
        QString title;
        QString body;
        QStringList checklist;
        QVector<bool> checks;
        QString column;
        QString label;
        quint64 assignee = 0;
        QString due;                                  ///< yyyy-MM-dd; empty for none.
    };

    /** @param editing Whether an item is being changed; its column is the board's to change, not this. */
    ListItemDialog(const Choices& choices, const Values& start, bool editing, QWidget* parent = nullptr);
    ~ListItemDialog() override;

    /** @return What was written. */
    Values values() const;

private:
    struct Row {
        QWidget*   box = nullptr;
        QCheckBox* done = nullptr;
        QLineEdit* words = nullptr;
    };

    void addRow(const QString& words, bool done);
    void refresh();

    QLineEdit*      title_ = nullptr;
    QPlainTextEdit* body_ = nullptr;
    QVBoxLayout*    rows_ = nullptr;
    QVector<Row*>   checklist_;
    QPushButton*    addRow_ = nullptr;
    QComboBox*      column_ = nullptr;
    QComboBox*      label_ = nullptr;
    QComboBox*      assignee_ = nullptr;
    QCheckBox*      hasDue_ = nullptr;
    QDateEdit*      due_ = nullptr;
    QPushButton*    save_ = nullptr;
};

/**
 * @class ListSettingsDialog
 * @brief A list's columns, in order, and its labels: named, coloured, added and taken away.
 */
class ListSettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit ListSettingsDialog(const synapsys::model::lists::SettingsText& current, QWidget* parent = nullptr);
    ~ListSettingsDialog() override;

    /** @return The columns and labels as written; new ones with new ids. */
    synapsys::model::lists::SettingsText settings() const;

private:
    struct Row {
        QWidget*   box = nullptr;
        QString    id;
        QLineEdit* name = nullptr;
        QComboBox* colour = nullptr;
    };

    Row* addRow(QVector<Row*>& rows, QVBoxLayout* into, const synapsys::model::lists::SettingsText::Entry& entry, bool movable);
    void move(Row* row, int by);
    void refresh();

    QVBoxLayout*  columnRows_ = nullptr;
    QVBoxLayout*  labelRows_ = nullptr;
    QVector<Row*> columns_;
    QVector<Row*> labels_;
    QPushButton*  addColumn_ = nullptr;
    QPushButton*  addLabel_ = nullptr;
    QPushButton*  save_ = nullptr;
};
