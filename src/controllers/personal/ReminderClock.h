/**
 * @file ReminderClock.h
 * @brief When each reminder is due, kept on one timer: both calendars and Saved wake by it.
 * @author SashexSRB
 */

#pragma once

#include <QHash>
#include <QObject>
#include <QVariant>

class QTimer;

namespace synapsys::controller {

    /** @brief Keys with a time each; due() when a key's time comes, a time already past at the next turn. */
    class ReminderClock : public QObject {
        Q_OBJECT

    public:
        explicit ReminderClock(QObject* parent = nullptr);

        /** @brief Wakes for @p key at @p atMs, with @p data, in place of what @p key was set to before. */
        void set(const QString& key, qint64 atMs, const QVariant& data = {});

        /** @brief Forgets every key that begins with @p prefix; all of them for an empty one. */
        void drop(const QString& prefix);

    signals:
        /** @brief @p key's time came; it is forgotten before this is sent. */
        void due(const QString& key, const QVariant& data);

    private:
        void arm();
        void fire();

        QHash<QString, QPair<qint64, QVariant>> wakes_;
        QTimer* timer_ = nullptr;
    };
}
