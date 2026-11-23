/**
 * @file ListDialogs.h
 * @brief Writing a list item, and setting a list's columns and labels.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Lists.h"

#include <QDialog>
#include <QJsonObject>
#include <QPair>
#include <QStringList>
#include <QVector>

class QButtonGroup;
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
        int repeat = 0;                               ///< model::lists::Repeat; only with a due date.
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
    QComboBox*      repeat_ = nullptr;
    QPushButton*    save_ = nullptr;
};

/** @return How an item may repeat, in words, in model::lists::Repeat's order: "Does not repeat", "Every day", ... */
QStringList listRepeatNames();

/** @return A new column or label id, none of @p taken: eight lower-case letters and digits. */
QString listFreshId(const QStringList& taken);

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

signals:
    /** @brief Asked to start from a template, or to keep this list as one; the dialog has closed. */
    void templatesRequested();
    void saveTemplateRequested();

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

/**
 * @class ListTemplatesDialog
 * @brief The templates a list may start from: the built-in ones, then the server's own.
 */
class ListTemplatesDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief One template to pick: its content as model::lists::templateFrom() checks it. */
    struct Choice {
        QString id;            ///< A kept template's id; empty for a built-in one.
        QJsonObject content;
        QString by;            ///< Who kept it, named; empty for a built-in one.
        bool deletable = false;
    };

    explicit ListTemplatesDialog(const QVector<Choice>& choices, QWidget* parent = nullptr);

    /** @return The template picked. */
    Choice chosen() const;

signals:
    /** @brief A kept template is to be removed. */
    void deleteRequested(const QString& id);

private:
    QVector<Choice> choices_;
    QButtonGroup* group_ = nullptr;
};

/**
 * @class ListTemplateSaveDialog
 * @brief Keeps a list's columns and labels, and its items' titles if asked, as a template for the whole server.
 */
class ListTemplateSaveDialog : public QDialog {
    Q_OBJECT
public:
    /** @param items How many items the list has, of which at most model::lists::kMaxTemplateItems go with it. */
    ListTemplateSaveDialog(const QString& listName, int items, QWidget* parent = nullptr);

    QString name() const;
    bool withItems() const;

private:
    QLineEdit* name_ = nullptr;
    QCheckBox* items_ = nullptr;
};
