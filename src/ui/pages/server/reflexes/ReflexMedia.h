/**
 * @file ReflexMedia.h
 * @brief The pictures and videos a reflex's post shows: picked from disk, uploaded at once, kept with the reflex.
 * @author SashexSRB
 *
 * A picture is prepared, sealed under its own key and uploaded exactly as the
 * composer does it; a video goes with a poster. What the step keeps is how a
 * message names each one, key included, which the server keeps sealed with
 * the rest of the reflex and turns into the message's tokens when it posts.
 * Once saved, they are the reflex's: the server keeps them while it or one of
 * its versions shows them.
 */
#pragma once

#include "ReflexParts.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QWidget>

class AttachmentTray;
class QPushButton;

namespace synapsys::controller { class ComposerAttachments; }

namespace synapsys::ui::reflexes {

    /** @brief Pictures and videos one post shows, and one reflex in all; the server holds it to the same. */
    inline constexpr int kMaxMediaPerStep = 4;
    inline constexpr int kMaxMediaPerReflex = 10;

    /**
     * @class MediaBox
     * @brief A post's pictures and videos as tiles: those it had, and those being uploaded.
     */
    class MediaBox : public QWidget {
        Q_OBJECT
    public:
        /**
         * @brief Shows what the step shows.
         * @param ctx The editor around it; its controller says where uploads go.
         * @param media The step's "media", as the server keeps it.
         * @param parent Parent widget.
         */
        MediaBox(EditorContext* ctx, const QJsonArray& media, QWidget* parent = nullptr);

        /** @brief Writes the uploaded ones into the step, in the order they are shown. */
        void write(QJsonObject& step) const;

        /** @return How many it shows, a video with its poster as one, uploads still going included. */
        int count() const;

        /** @return Whether anything is still being prepared or uploaded. */
        bool busy() const;

        /** @return Whether anything could not be uploaded. */
        bool anyFailed() const;

        /** @return The link that adds some; the step puts it with its other links. */
        QPushButton* addLink() const { return add_; }

        /** @brief Shows the link while there is room for more, wherever the step has put it. */
        void updateLink();

        /** @brief The reflex was saved with them: what was uploaded is now its own, and kept on this machine too. */
        void keep();

        /** @brief Its step is going without a save: what was uploaded for it is dropped, on the server too. */
        void discardUploads();

    signals:
        /** @brief Something was added, came in, failed or was taken off. */
        void changed();

    private:
        /** @brief Asks for files and starts on them, as many as there is room for. */
        void pick();

        /** @brief The tiles again: the kept ones first, then the uploads. */
        void refresh();

        EditorContext* ctx_;
        QJsonArray kept_;                                     ///< What the reflex already shows, as the step names it.
        QPointer<synapsys::controller::ComposerAttachments> uploads_;
        AttachmentTray* tray_ = nullptr;
        QPushButton* add_ = nullptr;
        bool refreshQueued_ = false;
    };

    /**
     * @brief Drops the uploads of every post under a part of the editor that is going, a step or a button.
     * @param going The part.
     */
    void discardMedia(QWidget* going);
}
