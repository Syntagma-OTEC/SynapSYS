/**
 * @file ForwardDialog.h
 * @brief Where to forward a message: up to five channels or people, an optional note, and what goes.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>
#include <QVector>

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QFrame;

/**
 * @class ForwardDialog
 * @brief Picks the places a message goes to; ForwardController sends it there once accepted.
 */
class ForwardDialog : public QDialog {
    Q_OBJECT

public:
    /** @brief A place it may go. Every text is anyone's: drawn as it is. */
    struct Target {
        bool    dm = false;  ///< A person, by their direct messages; otherwise a channel.
        QString id;          ///< The channel, or the person's user id.
        QString name;        ///< "general", or the person's name.
        QString detail;      ///< The channel's category, or "Direct message".
        QString avatar;      ///< A person's picture, base64; empty for none.
    };

    /** @brief What is forwarded, as the dialog shows it. */
    struct Preview {
        QString author;          ///< Who wrote it.
        QString where;           ///< "#roadmap", or "a direct message".
        QString text;            ///< Its words, plain.
        QStringList files;       ///< The names of the files and pictures that go with it.
        bool    fromDm = false;  ///< From a direct message: forwarding it into a channel is warned of.
    };

    ForwardDialog(const QVector<Target>& targets, const Preview& preview, int maxTargets, QWidget* parent = nullptr);

    /** @return The places picked, in the order they were. */
    QVector<Target> picked() const;

    /** @return The note to send before it, trimmed; empty for none. */
    QString note() const;

    /** @brief Longest note, in characters. */
    static constexpr int kMaxNote = 2000;

private:
    void filter(const QString& words);
    void toggle(QListWidgetItem* item);
    void refresh();

    QVector<Target> targets_;
    QVector<int>    order_;   ///< Picked targets, by index, as picked.
    int             max_;
    bool            fromDm_;

    QLineEdit*   search_ = nullptr;
    QListWidget* list_ = nullptr;
    QLabel*      empty_ = nullptr;
    QLineEdit*   note_ = nullptr;
    QFrame*      warning_ = nullptr;
    QLabel*      count_ = nullptr;
    QPushButton* send_ = nullptr;
};
