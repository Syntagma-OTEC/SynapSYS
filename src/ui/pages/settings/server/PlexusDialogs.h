/**
 * @file PlexusDialogs.h
 * @brief The pop-ups of Server Settings › Plexus: comparing a linked server's new key, removing a link, and blocking
 *        one remote user (17g-3b); 17h-fix: blocking a server (a linked one, or by fingerprint), and the one yes-or-no
 *        pop-up of the page's other destructive actions (Plexus and Hubs).
 * @author SashexSRB
 *
 * Both open over the main window with Overlay::open(), never as windows of
 * their own. Neither sends anything: the Plexus section reads what was
 * chosen once one is accepted, and sends it while the link is still the
 * one shown.
 */

#pragma once

#include <QDialog>
#include <QJsonObject>
#include <QStringList>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

/**
 * @class PlexusKeyDialog
 * @brief A linked server answered with another key than the one pinned: both fingerprints, to compare with its operator.
 */
class PlexusKeyDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief The result when the pinned key is kept and the new one dropped (Accepted pins the new one). */
    static constexpr int KeepPinned = 2;

    /**
     * @param alias The link's name on this server: the server's text, shown as it is.
     * @param pinned The fingerprint pinned when the link was added.
     * @param presented The fingerprint of the key it presents now.
     * @param parent Parent widget.
     */
    PlexusKeyDialog(const QString& alias, const QString& pinned, const QString& presented, QWidget* parent = nullptr);

    /** @return The link's name. */
    QString alias() const { return alias_; }

    /** @return The fingerprint shown as new: the one approving it pins. */
    QString presented() const { return presented_; }

protected:
    /** @brief Gives the card it lies on the red border a key mismatch has. */
    void showEvent(QShowEvent* event) override;

private:
    QString alias_;
    QString presented_;
};

/**
 * @class PlexusRemoveDialog
 * @brief Asks before a link goes, with what goes with it.
 */
class PlexusRemoveDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param alias The link's name on this server: the server's text, shown as it is.
     * @param queued How many items wait in its queue, deleted with it.
     * @param parent Parent widget.
     */
    PlexusRemoveDialog(const QString& alias, qint64 queued, QWidget* parent = nullptr);

    /** @return The link's name. */
    QString alias() const { return alias_; }

private:
    QString alias_;
};

/**
 * @class PlexusUserBlockDialog
 * @brief "Block a remote user": a linked server picked from the links, and a name or #id (17g-3b, board PlexusLinks).
 *
 * Stays open while the server answers: the section closes it on success and shows a refusal under the field.
 */
class PlexusUserBlockDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param aliases The links' names, as the server listed them.
     * @param parent Parent widget.
     */
    explicit PlexusUserBlockDialog(const QStringList& aliases, QWidget* parent = nullptr);

    /** @return The link picked. */
    QString alias() const;

    /** @brief Shows why the server refused it, under the field; the buttons come back. */
    void showError(const QString& text);

    /** @return The server picker, the person field and Block, for the UI harness. */
    QComboBox* serverPicker() const { return server_; }
    QLineEdit* personField() const { return person_; }
    QPushButton* blockButton() const { return block_; }
    QLabel* errorLine() const { return error_; }

signals:
    /** @brief Block was clicked with a server and a name or #id that read right: PLEXUS_USER_BLOCK's body. */
    void submitted(const QJsonObject& body);

private:
    void submit();

    QComboBox* server_ = nullptr;
    QLineEdit* person_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* block_ = nullptr;
};

/**
 * @class PlexusConfirmDialog
 * @brief "Do this?": a title, what it does, Cancel and a red way on (17h-fix); Cancel takes Enter. The caller acts on accepted().
 */
class PlexusConfirmDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param objectName For the style sheet and the UI harness.
     * @param title Its heading, already translated, names put in.
     * @param text What it does, already translated.
     * @param confirmText The red button's words.
     * @param parent Parent widget.
     */
    PlexusConfirmDialog(const QString& objectName, const QString& title, const QString& text, const QString& confirmText,
                        QWidget* parent = nullptr);
};

/**
 * @class PlexusServerBlockDialog
 * @brief Block a server (17h-fix, /plexus block-server): a linked one by its name, or any by a fingerprint typed in.
 */
class PlexusServerBlockDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param alias A linked server's name, or empty to type a fingerprint.
     * @param fingerprint That link's fingerprint; unused without @p alias.
     * @param refused Fingerprints that cannot be blocked from here, as the wire writes them: this server's, the blocked ones.
     * @param parent Parent widget.
     */
    PlexusServerBlockDialog(const QString& alias, const QString& fingerprint, const QStringList& refused, QWidget* parent = nullptr);

    /** @return The fingerprint to block, as the wire writes it; empty until one reads right. */
    QString fingerprint() const;

    /** @return The fingerprint field, empty for a linked server; for the UI harness. */
    QLineEdit* fingerprintField() const { return field_; }

private:
    void check();

    QString fixed_;
    QStringList refused_;
    QLineEdit* field_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* block_ = nullptr;
};
