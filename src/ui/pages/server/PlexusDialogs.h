/**
 * @file PlexusDialogs.h
 * @brief The pop-ups of Server Settings › Plexus: comparing a linked server's new key, and removing a link.
 * @author SashexSRB
 *
 * Both open over the main window with Overlay::open(), never as windows of
 * their own. Neither sends anything: the Plexus section reads what was
 * chosen once one is accepted, and sends it while the link is still the
 * one shown.
 */

#pragma once

#include <QDialog>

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
