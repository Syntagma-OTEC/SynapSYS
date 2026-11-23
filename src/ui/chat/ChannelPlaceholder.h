/**
 * @file ChannelPlaceholder.h
 * @brief What a channel of a kind still to come shows when it is opened.
 * @author SashexSRB
 *
 * Voice and streaming channels can already be made, placed and given
 * permissions; opening one shows this, saying so, in place of messages.
 */

#pragma once

#include "src/model/ChannelType.h"

#include <QWidget>

class QLabel;

/**
 * @class ChannelPlaceholder
 * @brief Says that a kind of channel comes in a later version, and that this one is kept.
 */
class ChannelPlaceholder : public QWidget {
    Q_OBJECT
public:
    explicit ChannelPlaceholder(QWidget* parent = nullptr);

    /** @brief Speaks of @p type. */
    void setType(synapsys::model::ChannelType type);

protected:
    /** @brief Re-reads its text after a language switch, and redraws its glyph in a new theme. */
    void changeEvent(QEvent* event) override;

private:
    void refresh();

    synapsys::model::ChannelType type_ = synapsys::model::ChannelType::Voice;
    QLabel* glyph_ = nullptr;
    QLabel* heading_ = nullptr;
    QLabel* body_ = nullptr;
};
