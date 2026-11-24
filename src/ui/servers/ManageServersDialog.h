/**
 * @file ManageServersDialog.h
 * @brief The saved servers, in the order the switcher and Ctrl+1–9 follow: dragged into order, trust cleared, removed.
 *
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/dialogs/PopupDialog.h"
#include <QString>
#include <QVector>

#include <functional>

class QListWidget;
class QPushButton;

/**
 * @class ManageServersDialog
 * @brief Each saved server with its address; the one signed in to cannot be removed from here.
 */
class ManageServersDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT

public:
    struct Entry {
        QString id;
        QString name;
        QString address;
        QString iconBase64;
        bool current = false;
    };

    /** @brief What the dialog asks of the server list; each returns the list as it is afterwards. */
    struct Actions {
        std::function<QVector<Entry>(const QStringList& ids)> reorder;
        std::function<QVector<Entry>(const QString& id)> remove;
        std::function<void(const QString& id)> clearTrust;
    };

    ManageServersDialog(const QVector<Entry>& servers, Actions actions, QWidget* parent = nullptr);

private:
    void fill(const QVector<Entry>& servers);
    void refreshButtons();
    QString selectedId() const;

    Actions actions_;
    QVector<Entry> servers_;
    QListWidget* list_ = nullptr;
    QPushButton* remove_ = nullptr;
    QPushButton* clearTrust_ = nullptr;
};
