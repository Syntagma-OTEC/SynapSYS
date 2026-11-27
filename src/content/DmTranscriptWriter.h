/**
 * @file DmTranscriptWriter.h
 * @brief Gathers a conversation's images and writes its transcript to a file.
 * @author SashexSRB
 */

#pragma once

#include "DmTranscript.h"

#include <QObject>
#include <QTimer>

namespace synapsys::utils {

    /** @brief Writes one transcript once its images are here, then deletes itself. */
    class DmTranscriptWriter : public QObject {
        Q_OBJECT
    public:
        /** @brief Prepares an export of these lines to @p path. */
        DmTranscriptWriter(DmTranscript::Header header, QVector<DmTranscript::Entry> entries,
                           MessageMarkup::NameForId names, QString path, QObject* parent = nullptr);

        /**
         * @brief Gathers the images, then writes the file.
         *
         * Images not in memory are loaded first, as when they are shown;
         * one that cannot be had in time is left as a note in the page.
         */
        void start();

    signals:
        /** @brief The file was written, or could not be. */
        void finished(bool ok, const QString& error);

    private:
        /** @brief Writes once every image is here, failed or timed out. */
        void tryFinish(bool force);

        DmTranscript::Header header_;
        QVector<DmTranscript::Entry> entries_;
        MessageMarkup::NameForId names_;
        QString path_;
        QVector<MessageMarkup::Attachment> images_;
        QTimer deadline_;
        bool done_ = false;
    };

}
