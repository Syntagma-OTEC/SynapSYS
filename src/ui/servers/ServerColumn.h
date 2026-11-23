/**
 * @file ServerColumn.h
 * @brief The saved servers in a column of their own at the window's left edge, when the switcher is set to it.
 *
 * @author SashexSRB
 */

#pragma once

#include <QPointer>
#include <QString>
#include <QVector>
#include <QWidget>

class QAbstractButton;
class QToolButton;
class QVBoxLayout;

/**
 * @class ServerColumn
 * @brief A badge per saved server, the current one marked; Add under them, Personal at the foot. Dragged into order.
 */
class ServerColumn : public QWidget {
    Q_OBJECT

public:
    /** @brief One saved server. */
    struct Entry {
        QString id;
        QString name;
        QString iconBase64;
        QString address;             ///< As the server list shows it, in the tooltip.
        bool current = false;
        bool asksPassword = false;   ///< Its tooltip says it asks for the password; otherwise that it signs in by itself.
    };

    explicit ServerColumn(QWidget* parent = nullptr);

    void setServers(const QVector<Entry>& servers);

    /** @brief Marks Personal as the list open in the left column, or not. */
    void setPersonalChosen(bool chosen);

    QSize sizeHint() const override;

signals:
    void serverPicked(const QString& id);
    void addRequested();
    void personalRequested();

    /** @brief A badge was dragged to another place: the ids in their new order. */
    void orderChanged(const QStringList& ids);

    /** @brief A badge was right-clicked. */
    void menuRequested(const QString& id, const QPoint& globalPos);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    /** @return Where in the list a drag let go at @p y would put the badge. */
    int dropIndexAt(int y) const;
    void retranslate();

    QVBoxLayout* list_ = nullptr;
    QVector<QAbstractButton*> badges_;
    QVector<Entry> entries_;
    QToolButton* add_ = nullptr;
    QAbstractButton* personal_ = nullptr;

    QPointer<QAbstractButton> pressed_;
    QPoint pressAt_;
    bool dragging_ = false;
    int dropIndex_ = -1;
};
