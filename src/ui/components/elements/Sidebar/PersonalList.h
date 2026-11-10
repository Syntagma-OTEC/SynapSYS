/**
 * @file PersonalList.h
 * @brief The left column's Personal tab: the notebooks kept on this device.
 * @author SashexSRB
 */

#pragma once

#include <QFrame>
#include <QPoint>

class QLabel;
class QStandardItemModel;
class QToolButton;
class QTreeView;

/**
 * @class PersonalList
 * @brief Lists the notebooks, with a way to make one, and says that none of it leaves the device.
 *
 * Names are the user's own, shown as plain text. It only asks: making,
 * renaming, deleting and opening a notebook are NotesController's.
 */
class PersonalList : public QFrame {
    Q_OBJECT

public:
    /** @brief The data a row carries besides its name. */
    enum Role { IdRole = Qt::UserRole + 1, CountRole };

    explicit PersonalList(QWidget* parent = nullptr);

    /** @return The rows: one per notebook, its id and count in IdRole and CountRole. */
    QStandardItemModel* model() const { return model_; }

    /** @brief Marks the notebook on screen; empty for none. */
    void setCurrent(const QString& notebookId);

    /**
     * @brief What shows when there is nothing to list.
     * @param locked The notes are not open: made under an account that cannot open them here.
     */
    void setState(bool locked);

    /** @brief Re-reads its words after a language switch. */
    void retranslate();

signals:
    void notebookActivated(const QString& notebookId);

    /** @brief The + was clicked: its menu, opened at @p at on screen. */
    void addMenuRequested(const QPoint& at);

    /** @brief A notebook was right-clicked: its menu, opened at @p at on screen. */
    void notebookMenuRequested(const QString& notebookId, const QPoint& at);

private:
    void refreshEmpty();

    QLabel* heading_ = nullptr;
    QToolButton* add_ = nullptr;
    QTreeView* view_ = nullptr;
    QStandardItemModel* model_ = nullptr;
    QLabel* empty_ = nullptr;
    QLabel* note_ = nullptr;
    bool locked_ = false;
};
