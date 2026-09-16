/**
 * @file QtUserPrompts.h
 * @brief QMessageBox-backed implementation of IUserPrompts.
 * @author SashexSRB
 */

#pragma once

#include <QCoreApplication>
#include <QPointer>
#include <QWidget>

#include "IUserPrompts.h"

namespace synapsys::ui {

/**
 * @class QtUserPrompts
 * @brief Shows real modal dialogs parented to the main window.
 *
 * Holds the parent as a QPointer so that a prompt raised while the window is
 * being torn down degrades to a parentless dialog instead of dereferencing a
 * dangling pointer.
 */
class QtUserPrompts final : public IUserPrompts {
    Q_DECLARE_TR_FUNCTIONS(QtUserPrompts)

public:
    explicit QtUserPrompts(QWidget* parent);

    void info(const QString& title, const QString& body) override;
    void warn(const QString& title, const QString& body) override;
    void error(const QString& title, const QString& body) override;

    bool confirm(const QString& title, const QString& body) override;
    bool confirmNewServerIdentity(const QString& serverName,
                                  const QString& fingerprint) override;

    std::optional<DmMode> askDmMode(const QString& peerDisplayName) override;
    bool askAcceptDmRequest(const QString& peerDisplayName, DmMode mode) override;

private:
    QWidget* parent() const { return parent_.data(); }

    QPointer<QWidget> parent_;
};

} // namespace synapsys::ui
