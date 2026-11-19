/**
 * @file ComposerHandover.h
 * @brief A place that writes its own messages in a shared composer (a Plexus Hub channel): while it takes the composer,
 *        what the composer is asked to do goes to it, not to this server's channel or conversation.
 * @author SashexSRB
 */

#pragma once

#include <QByteArray>
#include <QPixmap>
#include <QString>
#include <QStringList>

class DynQTextEdit;
class QWidget;

namespace synapsys::controller {

    /**
     * @class ComposerHandover
     * @brief What a composer hands over while its place is another's: sending, edits, files, GIFs and the @ and # lists.
     */
    class ComposerHandover {
    public:
        virtual ~ComposerHandover() = default;

        /** @return Whether it takes @p composer now. */
        virtual bool takes(const DynQTextEdit* composer) const = 0;

        /** @brief Return: what is typed sent, or the edit being made kept. */
        virtual void send(DynQTextEdit* composer) = 0;

        /** @return Whether Esc (or the edit banner's cross) ended something of its own, an edit. */
        virtual bool escape(DynQTextEdit* composer) = 0;

        /** @brief The composer's "+". */
        virtual void attach(DynQTextEdit* composer) = 0;

        /** @brief Files dropped, or a picture pasted (@p bytes with @p name). */
        virtual void offerFiles(DynQTextEdit* composer, const QStringList& paths, const QByteArray& bytes, const QString& name) = 0;

        /** @brief The composer's GIF button. */
        virtual void openGifs(DynQTextEdit* composer, QWidget* anchor) = 0;

        /** @brief Up in an empty composer: one's last message edited. */
        virtual void editLast(DynQTextEdit* composer) = 0;

        /** @return The names the @ list offers. */
        virtual QStringList mentionCandidates() const = 0;

        /** @return How an offered name is shown; empty for the name itself. */
        virtual QString mentionLabel(const QString& name) const = 0;

        /** @return An offered name's picture. */
        virtual QPixmap mentionPicture(const QString& name) const = 0;

        /** @return The names the # list offers. */
        virtual QStringList channelCandidates() const = 0;

        /** @return The key what is left written in @p composer is kept under. */
        virtual QString draftKey(const DynQTextEdit* composer) const = 0;
    };
}
