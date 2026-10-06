/**
 * @file ExpressionsSection.h
 * @brief The server settings section for the server's own emoji and stickers.
 * @author SashexSRB
 *
 * Lists both, with how many of each kind the server's slots still allow,
 * and adds, renames and removes them for those who may manage them.
 *
 * A picture is made ready here before it goes: a still one scaled to fit
 * the kind and written as PNG, an animated one rebuilt as a GIF of that size
 * by the same encoder as an animated avatar. The server checks it again and
 * keeps what it makes of it, not what was sent.
 */

#pragma once

#include "src/model/Expressions.h"

#include <QJsonObject>
#include <QWidget>

#include <functional>

class QLabel;
class QPushButton;
class QVBoxLayout;

namespace synapsys::session { class ClientSession; }

/**
 * @class ExpressionsSection
 * @brief The server's emoji and stickers: a card of each, with what can be done to them.
 */
class ExpressionsSection : public QWidget {
    Q_OBJECT
public:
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

private:
    using Kind = synapsys::model::expressions::Kind;

    /** @brief Builds the rows again from the catalog. */
    void rebuild();
    /** @brief Asks for a picture, makes it ready, asks for its name and sends it. */
    void upload(Kind kind);

    synapsys::session::ClientSession* session_;
    NameForId uploader_;
    QVBoxLayout* emojiRows_ = nullptr;
    QVBoxLayout* stickerRows_ = nullptr;
    QLabel* emojiCount_ = nullptr;
    QLabel* stickerCount_ = nullptr;
    QPushButton* addEmoji_ = nullptr;
    QPushButton* addSticker_ = nullptr;
    QLabel* status_ = nullptr;
    /** @brief Whether a picture was not here yet when the rows were built. */
    bool missingPicture_ = false;
};
