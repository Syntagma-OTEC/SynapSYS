/**
 * @file NotebookMarkdown.h
 * @brief A personal notebook as one Markdown file, and back.
 *
 * The file reads as plain Markdown anywhere: the notebook's name as its
 * heading, then each note as written. Before each note an HTML comment says
 * when it was written, whether it was pinned, and where it was saved from, so
 * that an import puts it back as it was. A file without them, written
 * elsewhere, is read too: its notes are what lies between lines of "---".
 *
 * @author SashexSRB
 */

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

namespace synapsys::utils::notebookmd {

    /** @brief Largest file an import reads. */
    inline constexpr qint64 kMaxFileBytes = 5LL * 1024 * 1024;

    /** @brief Most notes one file gives; the rest are counted as skipped. */
    inline constexpr int kMaxNotes = 10000;

    /** @brief Most pictures and files one note takes from a file, as a message does. */
    inline constexpr int kMaxLinksPerNote = 10;

    /** @brief Most characters in one note; a longer stretch of a file is cut at its paragraphs. */
    inline constexpr int kMaxNoteChars = 4000;

    /** @brief A picture or file of a note, as a link to it beside the Markdown file. */
    struct Link {
        QString name;           ///< As shown.
        QString path;           ///< Relative to the Markdown file, always under "files/".
        bool    image = false;  ///< Shown as a picture.

        bool operator==(const Link& o) const { return name == o.name && path == o.path && image == o.image; }
    };

    /** @brief One note, as written to or read from a file. */
    struct Note {
        QString     text;
        qint64      timestampMs = 0;  ///< When it was written; 0 when the file does not say.
        bool        pinned = false;
        QJsonObject source;           ///< Where it was saved from; empty for a note written here.
        QString     quote;            ///< Written only: the line saying where it was saved from, shown above it.
        QVector<Link> files;          ///< Its pictures and files, as links after its words.
    };

    /** @return Whether @p path may be read for a link: under "files/", never out of the folder. */
    bool isSafeLinkPath(const QString& path);

    /**
     * @brief A notebook as Markdown.
     * @param name Its name, the file's heading.
     * @param notes Its notes, oldest first.
     */
    QString write(const QString& name, const QVector<Note>& notes);

    /** @brief What a file gave. */
    struct Read {
        QString         title;        ///< Its heading, if it starts with one; empty otherwise.
        QVector<Note>   notes;
        int             skipped = 0;  ///< Notes left out: empty, or past kMaxNotes.
        bool            tooLarge = false;
    };

    /** @brief A notebook out of a Markdown file; see write(). */
    Read read(const QByteArray& bytes);
}
