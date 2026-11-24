/**
 * @file WatchPickDialog.h
 * @brief Watch together's picker: the uploaded videos of the media channels one sees, by channel.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/dialogs/PickDialog.h"

#include <QVector>

class QLabel;

/** @brief One video to pick; the channels' videos come as the controller fetches them. */
class WatchPickDialog : public synapsys::ui::PickDialog {
    Q_OBJECT
public:
    /** @brief One video to pick. */
    struct Choice {
        QString channelId;
        QString itemId;
        QString title;
        QString meta;   ///< How long, how large.
        qint64 durationMs = 0;
    };

    explicit WatchPickDialog(QWidget* parent = nullptr);

    /** @brief A channel's videos, under its name. */
    void addChannel(const QString& name, const QVector<Choice>& choices);

    /** @brief Nothing more is coming: says so if there was nothing at all. */
    void finish();

    /** @return The one picked; empty ids for none. */
    Choice picked() const { return picked_; }

private:
    void filter();

    struct Row {
        QWidget* widget = nullptr;
        QLabel* heading = nullptr;   ///< The channel's heading the row sits under.
        QString words;
    };
    QVector<Row> shown_;
    Choice picked_;
};
