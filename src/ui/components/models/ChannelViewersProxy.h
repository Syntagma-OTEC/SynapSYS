/**
 * @file ChannelViewersProxy.h
 * @brief The members list as one channel shows it: only those who can see it.
 * @author SashexSRB
 *
 * Sits between UsersTreeModel and the members list. The server says who can
 * see the open channel (MAGIC_CHANNEL_VIEWERS_RESPONSE): everyone, only some,
 * or everyone but some. The groups stay as the model files them; their
 * counts are of the members shown. The model itself keeps every member, so
 * a card or a mention still finds someone who cannot see the channel.
 */

#pragma once

#include "src/ui/components/models/FilterProxyModel.h"

#include <QJsonObject>
#include <QSet>

/**
 * @class ChannelViewersProxy
 * @brief Shows only the members a channel's viewers answer lets through.
 */
class ChannelViewersProxy : public FilterProxyModel {
public:
    /** @brief Who is shown, as the server answered for one channel. */
    struct Filter {
        /** @brief How ids is read. */
        enum class Mode {
            All,      ///< Everyone: the channel is seen by all, or nothing is known.
            Viewers,  ///< Only those in ids.
            Hidden,   ///< Everyone but those in ids.
        };

        Mode mode = Mode::All;
        QSet<quint64> ids;

        /**
         * @brief Reads the server's answer.
         *
         * A refusal, or anything not understood, shows everyone.
         *
         * @param answer The MAGIC_CHANNEL_VIEWERS_RESPONSE body.
         * @return The filter it describes.
         */
        static Filter fromAnswer(const QJsonObject& answer);

        /**
         * @brief Whether a member is shown.
         * @param userId The member.
         * @return true if they are.
         */
        bool shows(quint64 userId) const {
            switch (mode) {
                case Mode::All:     return true;
                case Mode::Viewers: return ids.contains(userId);
                case Mode::Hidden:  return !ids.contains(userId);
            }
            return true;
        }

        bool operator==(const Filter& other) const { return mode == other.mode && ids == other.ids; }
        bool operator!=(const Filter& other) const { return !(*this == other); }
    };

    /** @brief Also leaves out everyone the logged-in account blocked, and follows that list as it changes. */
    explicit ChannelViewersProxy(QObject* parent = nullptr);

    /**
     * @brief Shows the members @p filter lets through, and recounts the groups.
     * @param filter Who is shown.
     */
    void setFilter(const Filter& filter);

    /** @return Who is shown. */
    const Filter& filter() const { return filter_; }

    /** @brief A group's heading counts only the members shown under it. */
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;

protected:
    /** @brief Groups always; a member only if the filter shows them and they are not blocked. */
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;

private:
    /** @brief See setFilter(). */
    Filter filter_;
};
