/**
 * @file ServerProfileSection.h
 * @brief Server Settings › Server profile: the server's name, message of the day and picture, for its owner.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/panels/SettingsSection.h"

#include <QJsonObject>
#include <QPixmap>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class BusyOverlay;
class ServerHeader;

namespace synapsys::ui { class SaveBar; }

/**
 * @class ServerProfileSection
 * @brief Edits the profile as the owner sees it, with a preview of the header everyone sees.
 *
 * Nothing is sent until Save changes. The server cleans and bounds what it
 * is sent and makes the picture itself; what it then tells everyone comes
 * back here through setProfile(), and that is what the fields show.
 */
class ServerProfileSection : public synapsys::ui::SettingsSection {
    Q_OBJECT

public:
    /** @brief Bounds the server holds the profile to, kept here so the fields can say them. */
    static constexpr int kMinName = 2;
    static constexpr int kMaxName = 40;
    static constexpr int kMaxMotd = 200;

    explicit ServerProfileSection(QWidget* parent = nullptr);

    /**
     * @brief The profile as the server has it now.
     * @param name Its name, cleaned for showing.
     * @param motd Its message of the day.
     * @param stillBase64 Its still picture; empty for none.
     * @param gifBase64 Its animated picture, once fetched; empty for none or not yet.
     */
    void setProfile(const QString& name, const QString& motd, const QString& stillBase64, const QString& gifBase64);

    /** @brief The save went through. */
    void onSaved();

    /** @brief The save was refused; @p error is the server's reason, translated. */
    void onRefused(const QString& error);

    /** @brief The connection ended: a save on its way gets no answer. */
    void onConnectionEnded() override;

    /** @return Whether something is changed and not saved. */
    bool hasUnsavedChanges() const override;

    /** @brief Says it again in the current language. */
    void retranslate() override;

signals:
    /** @brief Save changes: {name?, motd?, picture? ("" to remove), still? (with a GIF)}. */
    void requestSave(const QJsonObject& changes);

protected:
    /** @brief The message of the day's box follows its width: as tall as its lines. */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void fitMotd();

    /** @brief What is edited: the fields, and the picture if one was picked or removed. */
    enum class PictureEdit { Kept, Picked, Removed };

    void choosePicture();
    void setPicked(const QPixmap& still, const QByteArray& gif);
    void removePicture();
    void save();
    void discard();
    void refresh();
    void refreshPicture();
    void setStatus(const QString& text);

    /** @return The picture shown now, as base64: the edited one, or the server's. */
    QString shownPicture() const;
    bool shownIsAnimated() const;

    // What the server has.
    QString savedName_;
    QString savedMotd_;
    QString savedStill_;
    QString savedGif_;

    // What is edited.
    PictureEdit pictureEdit_ = PictureEdit::Kept;
    QString pickedStill_;   ///< PNG, base64.
    QString pickedGif_;     ///< GIF, base64; empty for a still one.
    bool pending_ = false;

    QLabel* preview_ = nullptr;
    QLabel* pictureTitle_ = nullptr;
    QLabel* pictureHint_ = nullptr;
    QPushButton* upload_ = nullptr;
    QPushButton* remove_ = nullptr;

    QLabel* nameLabel_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLabel* nameCount_ = nullptr;
    QLabel* motdLabel_ = nullptr;
    QPlainTextEdit* motd_ = nullptr;
    QLabel* motdCount_ = nullptr;
    QLabel* previewLabel_ = nullptr;
    ServerHeader* header_ = nullptr;

    QLabel* status_ = nullptr;
    synapsys::ui::SaveBar* bar_ = nullptr;
    BusyOverlay* preparing_ = nullptr;
};
