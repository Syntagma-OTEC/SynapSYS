/**
 * @file OwnerWelcomePage.h
 * @brief What a new server's owner sees once the password is their own.
 * @author SashexSRB
 *
 * A server starts with one account, its owner's, and little else: no
 * invite, so nobody can join, one channel and the built-in roles. This page
 * says what there is to do and takes the owner to each place it is done.
 * It follows the forced password change and the recovery details it issues,
 * once.
 */

#pragma once

#include "src/ui/shell/Page.h"

class QBoxLayout;
class QLabel;
class QPushButton;

/**
 * @class OwnerWelcomePage
 * @brief A short list of first steps for a server's owner, each with a way there.
 */
class OwnerWelcomePage : public synapsys::ui::Page {
    Q_OBJECT
public:
    /** @return The key the page is opened under. */
    static QString pageKey() { return QStringLiteral("ownerWelcome"); }

    /** @brief The places the page leads to. */
    enum class Step {
        Template,   ///< Server settings, Template.
        Invites,    ///< Server settings, Invites.
        Channels,   ///< Server settings, Channels.
        Roles,      ///< Server settings, Roles.
        Profile     ///< User settings, Profile.
    };

    /**
     * @brief Builds the page.
     * @param parent Parent widget.
     */
    explicit OwnerWelcomePage(QWidget* parent = nullptr);

signals:
    /**
     * @brief The owner chose a step. The page closes itself as it is sent.
     * @param step Where to go.
     */
    void stepRequested(OwnerWelcomePage::Step step);

protected:
    /** @brief Re-reads every string after a language switch. */
    void retranslate() override;

    /** @brief Each step's button under its words, when there is too little width beside them. */
    void resizeEvent(QResizeEvent* event) override;

private:
    /** @brief One step: what it is, why, and the button that goes there. */
    struct Row {
        QLabel*      heading = nullptr;
        QLabel*      info    = nullptr;
        QPushButton* go      = nullptr;
        QBoxLayout*  line    = nullptr;   ///< The words and the button: side by side, or one under the other.
    };

    Row          rows_[5];
    QLabel*      intro_    = nullptr;
    QLabel*      operator_ = nullptr;
    QPushButton* done_     = nullptr;
};
