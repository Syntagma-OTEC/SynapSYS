/**
 * @file ThreadAudience.h
 * @brief Who is in a private thread: the pop-up that starts a thread, and the one that shows and changes its people.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>

class QLabel;
class QLineEdit;
class QPushButton;
class SubjectPicker;
class ToggleSwitch;

namespace synapsys::session { class ClientSession; }

/** @brief A private thread's roles and people as chips, with a + to add more while they may be changed. */
class ThreadAudienceChips : public QWidget {
    Q_OBJECT
public:
    /** @brief A member who can be put in a thread. */
    struct Person {
        quint64 id = 0;
        QString name;       ///< As shown.
        QString username;   ///< Shown muted beside it in the list; may be empty.
    };

    /**
     * @param session Where the roles are known.
     * @param people The server's members, in the order to offer them.
     * @param starter Its starter, who is in it anyway and never offered.
     * @param emptyText What it says while nobody else is in it.
     */
    ThreadAudienceChips(synapsys::session::ClientSession* session, const QVector<Person>& people, quint64 starter,
                        const QString& emptyText, QWidget* parent = nullptr);

    void setAudience(const QVector<quint64>& roles, const QVector<quint64>& members);
    QVector<quint64> roles() const { return roles_; }
    QVector<quint64> members() const { return members_; }

    /** @brief Whether chips have an X and there is a +. */
    void setEditable(bool editable);

signals:
    /** @brief A role or person came or went. */
    void changed();

private:
    void rebuild();
    void openPicker();

    synapsys::session::ClientSession* session_;
    QVector<Person> people_;
    quint64 starter_ = 0;
    QVector<quint64> roles_;
    QVector<quint64> members_;
    bool editable_ = true;

    QWidget* pills_ = nullptr;
    QLabel* empty_ = nullptr;
    QPushButton* add_ = nullptr;
    SubjectPicker* picker_ = nullptr;
};

/** @brief Starting a thread: its name, and in a chat channel whether it is private and who is in it. */
class ThreadStartDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief @p suggestion: The name it starts with; may be empty. */
    ThreadStartDialog(synapsys::session::ClientSession* session, const QVector<ThreadAudienceChips::Person>& people,
                      const QString& channelName, const QString& suggestion, bool mayBePrivate, quint64 me,
                      QWidget* parent = nullptr);

    QString name() const;
    bool isPrivate() const;
    QVector<quint64> roles() const;
    QVector<quint64> members() const;

private:
    void refresh();

    QLineEdit* name_ = nullptr;
    ToggleSwitch* private_ = nullptr;
    QWidget* who_ = nullptr;
    ThreadAudienceChips* chips_ = nullptr;
    QPushButton* start_ = nullptr;
};

/** @brief A private thread's starter, roles and people; changed by its starter or a moderator, left by one put in by name. */
class ThreadPeopleDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief done() with this: leave it. */
    static constexpr int kLeave = 2;

    ThreadPeopleDialog(synapsys::session::ClientSession* session, const QVector<ThreadAudienceChips::Person>& people,
                       const QString& threadName, const QString& channelName, quint64 starter, const QString& starterName,
                       const QVector<quint64>& roles, const QVector<quint64>& members, bool canEdit, bool canLeave,
                       QWidget* parent = nullptr);

    QVector<quint64> roles() const;
    QVector<quint64> members() const;

private:
    ThreadAudienceChips* chips_ = nullptr;
    QPushButton* save_ = nullptr;
    QVector<quint64> roles0_, members0_;
};
