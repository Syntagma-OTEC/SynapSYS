/**
 * @file ExpressionsSection.h
 * @brief The server settings section for the server's own emoji and stickers.
 * @author SashexSRB
 *
 * A card of each: how many the server's slots still allow, an Upload button,
 * and the pictures as a grid of tiles. A tile's menu, from a right click, a
 * click or its small button, renames or removes it, for those who may
 * manage them.
 *
 * A picture is made ready here before it goes: a still one scaled to fit
 * the kind and written as PNG, an animated one rebuilt as a GIF of that size
 * by the same encoder as an animated avatar. The server checks it again and
 * keeps what it makes of it, not what was sent.
 */

#pragma once

#include "src/ui/base/panels/SettingsSection.h"

#include "src/model/Expressions.h"

#include <QJsonObject>

#include <functional>

class FlowRow;
class QLabel;
class QPushButton;
class QToolButton;

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class SettingsCard; }

/**
 * @class ExpressionsSection
 * @brief The server's emoji and stickers: a card of each, with what can be done to them.
 */
class ExpressionsSection : public synapsys::ui::SettingsSection {
    Q_OBJECT
public:
    QString intro() const override { return tr("label.expressionsIntro"); }

    using NameForId = std::function<QString(quint64)>;

    /** @param session Whose limits say how many there may be. */
    explicit ExpressionsSection(synapsys::session::ClientSession* session, QWidget* parent = nullptr);

    /** @brief How whoever uploaded one is named. */
    void setUploaderNames(NameForId uploader);

public slots:
    /** @brief The server answered a change: says how it went. */
    void onAnswer(const QString& op, const QJsonObject& answer);

signals:
    void requestAdd(const QString& kind, const QString& name, const QString& imageBase64);
    void requestRename(quint64 id, const QString& name);
    void requestDelete(quint64 id);

protected:
    /** @brief Shows a tile's small menu button while the pointer or the focus is on the tile. */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    using Kind = synapsys::model::expressions::Kind;

    /** @brief One kind's card and what changes in it. */
    struct KindCard {
        synapsys::ui::SettingsCard* card = nullptr;
        QPushButton* upload = nullptr;       ///< In the heading, while there is any.
        FlowRow* grid = nullptr;             ///< The tiles.
        QWidget* empty = nullptr;            ///< What goes here, while there is none.
        QLabel* emptyText = nullptr;
        QPushButton* emptyUpload = nullptr;
        QLabel* status = nullptr;            ///< How the last change of this kind went.
    };

    /**
     * @brief Builds a kind's card.
     * @param kind Emoji or stickers.
     * @param parent The column it goes in.
     * @return The card's parts.
     */
    KindCard buildCard(Kind kind, QWidget* parent);

    /** @brief Builds the tiles again from the catalog. */
    void rebuild();

    /**
     * @brief Opens a tile's menu: rename or remove.
     * @param tile The tile.
     * @param at Where, on the screen.
     */
    void openMenu(QToolButton* tile, const QPoint& at);

    /** @brief Asks for a picture, makes it ready, asks for its name and sends it. */
    void upload(Kind kind);

    /**
     * @brief Says how a change went, in its kind's card; the other card's line goes.
     * @param kind Which card.
     * @param text The words; empty to clear.
     */
    void setStatus(Kind kind, const QString& text);

    synapsys::session::ClientSession* session_;
    NameForId uploader_;
    KindCard emoji_;
    KindCard stickers_;
    /** @brief Whose card the answer to the last change goes in. */
    Kind statusKind_ = Kind::Emoji;
    /** @brief Whether a picture was not here yet when the tiles were built. */
    bool missingPicture_ = false;
};
