/**
 * @file PlexusDialogs.h
 * @brief The pop-ups of Server Settings › Plexus: comparing a linked server's new key, removing a link, and blocking
 *        one remote user; blocking a server (a linked one, or by fingerprint), and the one yes-or-no
 *        pop-up of the page's other destructive actions (Plexus and Hubs).
 * @author SashexSRB
 *
 * Both open over the main window with Overlay::open(), never as windows of
 * their own. Neither sends anything: the Plexus section reads what was
 * chosen once one is accepted, and sends it while the link is still the
 * one shown.
 */

#pragma once

#include "src/ui/base/dialogs/PopupDialog.h"

#include <QJsonObject>
#include <QStringList>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

/** @brief A linked server answered with another key than the one pinned: both fingerprints, to compare with its operator. */
class PlexusKeyDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT
public:
    /** @brief The result when the pinned key is kept and the new one dropped (Accepted pins the new one). */
    static constexpr int KeepPinned = 2;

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

/** @brief Asks before a link goes, with what goes with it. */
class PlexusRemoveDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT
public:
    PlexusRemoveDialog(const QString& alias, qint64 queued, QWidget* parent = nullptr);

    /** @return The link's name. */
    QString alias() const { return alias_; }

private:
    QString alias_;
};

/** @brief "Block a remote user": a linked server picked from the links, and a name or #id. */
class PlexusUserBlockDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT
public:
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

/** @brief Block a server: a linked one by its name, or any by a fingerprint typed in. */
class PlexusServerBlockDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT
public:
    /** @brief @p alias: A linked server's name, or empty to type a fingerprint. */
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
