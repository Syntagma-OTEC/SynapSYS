/**
 * @file NoteFiles.h
 * @brief The pictures and files of personal notes, sealed in noteFilesDir().
 *
 * Each is sealed under a key of its own, as a message's are, and named by an
 * id of its own; the id and key are in the note's text, sealed with its
 * notebook. Nothing here goes near a server. Everything here may run off the
 * GUI thread.
 *
 * @author SashexSRB
 */

#pragma once

#include "src/content/MessageMarkup.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

class QIODevice;

namespace synapsys::utils::notefiles {

    using Attachment = MessageMarkup::Attachment;
    using FileAttachment = MessageMarkup::FileAttachment;

    /** @brief Most the notes' pictures and files take on the device, all together. */
    inline constexpr qint64 kMaxBytes = 1024LL * 1024 * 1024;

    /** @return Where one is kept, sealed. */
    QString pathOf(const QString& id);

    /** @return A fresh id, as a server's are: 32 hex characters. */
    QString newId();

    /** @return What they take on disk now. */
    qint64 usedBytes();

    /** @return Every picture's and file's id a note's text names. */
    QStringList idsIn(const QString& text);

    /**
     * @brief Seals a picture, as it is, into the notes.
     * @param plain The picture's bytes.
     * @param like Its type, size and name; its id and key are made anew.
     * @param out Set to it, under its new id and key, on success.
     */
    bool keepImage(const QByteArray& plain, const Attachment& like, Attachment* out);

    /**
     * @brief Seals a file, read from @p plain, into the notes.
     * @param size How much of it there is; it must all be read.
     * @param like Its kind, size, name and the rest; its id and key are made anew.
     * @param out Set to it, under its new id and key, on success.
     */
    bool keepFile(QIODevice& plain, qint64 size, const FileAttachment& like, FileAttachment* out);

    /** @brief Writes a note's picture, opened, to @p path. */
    bool writeImage(const Attachment& a, const QString& path);

    /** @brief Writes a note's file, opened, to @p path. */
    bool writeFile(const FileAttachment& f, const QString& path);

    /** @brief Deletes what a note's text names, for good. */
    void remove(const QString& text);
}
