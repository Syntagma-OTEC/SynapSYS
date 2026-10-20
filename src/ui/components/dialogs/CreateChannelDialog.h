/**
 * @file CreateChannelDialog.h
 * @brief Asks what kind of channel to make, and what to call it.
 * @author SashexSRB
 *
 * One card per kind that can be made, with what it is for; the kind is kept
 * for good once the channel is made.
 */

#pragma once

#include "src/model/ChannelType.h"

#include <QDialog>
#include <QVector>

class QGridLayout;
class QButtonGroup;
class QLineEdit;
class QPushButton;

/**
 * @class CreateChannelDialog
 * @brief Picks a new channel's kind and name.
 */
class CreateChannelDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param categoryName The category it will be in, to say so.
     * @param parent Parent widget.
     */
    explicit CreateChannelDialog(const QString& categoryName, QWidget* parent = nullptr);

    /** @return The kind picked. */
    synapsys::model::ChannelType type() const;

    /** @return The name given, trimmed. */
    QString name() const;

    /**
     * @brief Offers a kind no more, saying why, as when the server already has the one it may.
     * @param type The kind.
     * @param why Shown on the card.
     */
    void setTypeUnavailable(synapsys::model::ChannelType type, const QString& why);

protected:
    /** @brief As many columns of kinds as the width holds, three at most. */
    void resizeEvent(QResizeEvent* event) override;

private:
    /** @brief Lays the kinds out again in @p columns columns. */
    void placeTypes(int columns);

    QGridLayout* typeGrid_ = nullptr;
    QVector<QWidget*> typeCards_;
    int typeColumns_ = 3;

    QButtonGroup* types_ = nullptr;
    QLineEdit* name_ = nullptr;
    QPushButton* create_ = nullptr;
};
