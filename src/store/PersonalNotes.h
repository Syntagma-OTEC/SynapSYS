/**
 * @file PersonalNotes.h
 * @brief Notebooks of personal notes, kept on this device only and never sent anywhere.
 * @author SashexSRB
 *
 * One set for the whole device, under every account that signs in on it.
 * Each notebook is a sealed history file like a direct message's
 * (DmHistoryStore, under an owner of its own, kNotesOwner), and the list of
 * notebooks is a sealed index beside them. Everything is sealed under one
 * notes key: kept in the system's keyring where there is one, and wrapped
 * under the master key of every account that has opened the notes, so any
 * of them opens them again, keyring or not. Nothing here touches the network.
 */

#pragma once

#include "src/store/dm/DmHistoryStore.h"

#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVector>

namespace synapsys::network {

    /**
     * @class PersonalNotes
     * @brief The device's notebooks and their notes; one for the whole app.
     */
    class PersonalNotes : public QObject {
        Q_OBJECT

    public:
        /** @brief The owner notebooks are filed under in DmHistoryStore: no account's id can be it. */
        static constexpr const char* kNotesOwner = "00000000000000000000000000000000";

        /** @brief Most notebooks; one more is refused. */
        static constexpr int kMaxNotebooks = 50;
        /** @brief Most notes in one notebook; one more is refused. */
        static constexpr int kMaxNotes = 10000;
        /** @brief Most characters in one note's words. */
        static constexpr int kMaxNoteChars = 4000;
        /** @brief Most characters in one note with its pictures' and files' tokens before its words. */
        static constexpr int kMaxNoteTextChars = 24000;

        /** @return How long a note's words are: what follows the tokens of its pictures and files. */
        static qsizetype wordsLength(const QString& text);
        /** @brief Most characters of text in one notebook, under what the history store keeps. */
        static constexpr qint64 kMaxNotebookChars = 30LL * 1024 * 1024;
        /** @brief Most characters in a notebook's name. */
        static constexpr int kMaxNameChars = 32;

        /** @brief Who every note is by: notes have no author but this device. */
        static constexpr const char* kAuthor = "0";

        /** @brief Longest a saved note keeps its server's, place's or author's name, in characters. */
        static constexpr int kMaxSourceChars = 100;
        /** @brief Longest a saved note keeps its author's picture or its server's icon, small and still, as base64. */
        static constexpr int kMaxSourcePictureChars = 24 * 1024;

        /** @brief Largest edge a source's picture may claim: it is drawn as a small badge. */
        static constexpr int kMaxSourcePictureEdge = 256;

        /**
         * @return Whether @p base64 is a picture a note's or a saved event's source may keep: a PNG within
         *         kMaxSourcePictureChars that says it is no larger than kMaxSourcePictureEdge. Read from the
         *         header only: a file can claim a huge canvas in a few bytes, and is painted later.
         */
        static bool sourcePicture(const QString& base64);

        /** @brief A note added with what is known of it, as an import brings it. */
        struct Incoming {
            QString     text;
            qint64      timestampMs = 0;   ///< When it was written; 0 for now.
            bool        pinned = false;
            QJsonObject source;            ///< Where it was saved from; see cleanSource().
        };

        /** @brief One notebook, as the index lists it. */
        struct Notebook {
            QString id;          ///< Decimal digits, as a file name takes them.
            QString name;        ///< Plain text, one line, at most kMaxNameChars.
            int     count = 0;   ///< How many notes it holds.
            qint64  lastMs = 0;  ///< When it last changed.
        };

        /** @brief Why something was refused. */
        enum class Result { Ok, Locked, NoSuchNotebook, NoSuchNote, Empty, TooLong, TooMany, Full, NameInvalid, Unreadable };

        /** @return The app's one. */
        static PersonalNotes& instance();

        /**
         * @brief Opens the notes for an account that signed in, making them the first time.
         *
         * The key comes from what this run already opened, the keyring, or
         * this account's wrap; once open, this account gets a wrap of its own.
         *
         * @param accountId The account's local id.
         * @param masterKey Its master key, 32 bytes.
         * @return Whether the notes are open now.
         */
        bool unlock(const QString& accountId, const QByteArray& masterKey);

        /** @brief Forgets the key, as at logout: nothing is readable until the next unlock(). */
        void lock();

        /** @return Whether the notes are open. */
        bool isOpen() const { return !key_.isEmpty(); }

        /** @return Whether notes were made on this device under an account that cannot open them now. */
        bool lockedElsewhere() const { return lockedElsewhere_; }

        /** @return The notebooks, in the order they were made. */
        QVector<Notebook> notebooks() const { return notebooks_; }

        /** @return One notebook, or nullptr. */
        const Notebook* notebook(const QString& id) const;

        /**
         * @brief Makes a notebook.
         * @param name Its name; cleaned to one line.
         * @param id Set to its id on success.
         */
        Result createNotebook(const QString& name, QString* id = nullptr);
        Result renameNotebook(const QString& id, const QString& name);
        /** @brief Deletes a notebook and every note in it, for good. */
        Result deleteNotebook(const QString& id);

        /** @return A notebook's notes, oldest first; empty while locked. */
        QVector<DmHistoryStore::MessageRecord> notes(const QString& notebookId) const;

        /**
         * @brief Adds a note at the end of a notebook.
         * @param added Set to it on success.
         * @param source Where it was saved from, for a message saved to the notebook; see cleanSource().
         */
        Result addNote(const QString& notebookId, const QString& text, DmHistoryStore::MessageRecord* added = nullptr,
                       const QJsonObject& source = {});

        /** @brief Moves a note to another notebook as it is: its time, pin and source kept. */
        Result moveNote(const QString& from, const QString& noteId, const QString& to);

        /**
         * @brief Adds notes to a notebook, each in its place by time.
         * @param kept Set to how many went in; the rest were empty or too long, or past what the notebook holds.
         * @return Ok if any went in.
         */
        Result importNotes(const QString& notebookId, const QVector<Incoming>& incoming, int* kept);

        /**
         * @return What a saved note keeps of where it came from: the known keys only, names as one
         *         line of plain text cut to kMaxSourceChars, ids as digits.
         */
        static QJsonObject cleanSource(const QJsonObject& source);
        Result editNote(const QString& notebookId, const QString& noteId, const QString& text);
        Result deleteNote(const QString& notebookId, const QString& noteId);
        Result setPinned(const QString& notebookId, const QString& noteId, bool pinned);

        /**
         * @brief Deletes every notebook, the index and the key, from disk and keyring, for good.
         *
         * The notes are then as if never made: the next unlock() starts afresh.
         */
        void deleteAll();

        /** @return How much is kept: notebooks and notes. */
        int totalNotes() const;

        /** @brief Waits until every change is on disk, as before the app quits. */
        static void flush();

        /**
         * @brief Seals what another of the device's personal stores keeps (My calendar), under the notes' key.
         * @return The envelope; empty while locked.
         */
        QJsonObject seal(const QByteArray& plain) const;

        /** @return What seal() made, opened; empty while locked or when it does not open under the key. */
        QByteArray open(const QJsonObject& sealed) const;

    signals:
        /** @brief The notebooks were made, renamed, deleted, or counted anew. */
        void notebooksChanged();

        /** @brief A notebook's notes changed. */
        void notesChanged(const QString& notebookId);

        /** @brief The notes were opened, locked or deleted. */
        void openChanged();

        /** @brief The notes are about to lock: what is sealed under their key is to be written now. */
        void aboutToLock();

        /** @brief Something could not be written to disk (full, read-only, held by another program); it stays in memory. */
        void writeFailed();

        /** @brief Delete all has run: nothing is left, and the notes may be opened afresh. */
        void allDeleted();

    protected:
        explicit PersonalNotes(QObject* parent = nullptr);

    private:
        /** @brief The index file, and the file of wraps. */
        static QString indexPath();
        static QString keysPath();

        void loadIndex();
        void saveIndex();

        /** @brief Lists the notebooks found on disk that open under the key: for an index that does not open. */
        void recoverNotebooks();

        /** @return Whether @p notebookId's notes read; @p out holds them when they did. */
        bool readNotes(const QString& notebookId, QVector<DmHistoryStore::MessageRecord>& out) const;
        void touch(const QString& notebookId, int countDelta);
        Notebook* find(const QString& id);

        /** @return @p text as a note keeps it: trailing spaces cut, nothing else changed. */
        static QString noteText(const QString& text);

        /** @brief Writes a notebook anew with these notes, oldest first: the file stands until the new one is in. @return false if it did not read. */
        bool rewrite(const QString& notebookId, QVector<DmHistoryStore::MessageRecord> records);

        QByteArray key_;
        bool lockedElsewhere_ = false;
        QVector<Notebook> notebooks_;
    };
}
