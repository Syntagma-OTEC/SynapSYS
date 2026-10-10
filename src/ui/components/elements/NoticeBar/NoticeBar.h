/**
 * @file NoticeBar.h
 * @brief A bar across the top of the conversation for something worth acting on, but not now if not now.
 * @author SashexSRB
 *
 * A shield, a line saying what is the matter and one saying what to do about
 * it, then "Later" and the action. It asks for nothing to be decided before
 * the rest of the app can be used, unlike a dialog.
 */

#pragma once

#include <QFrame>

class QLabel;
class QPushButton;

/**
 * @class NoticeBar
 * @brief One notice at a time, hidden until shown and again once answered.
 */
class NoticeBar : public QFrame {
    Q_OBJECT
public:
    /**
     * @brief Builds the bar, hidden.
     * @param parent Parent widget.
     */
    explicit NoticeBar(QWidget* parent = nullptr);

    /**
     * @brief Shows a notice, in place of any shown before.
     * @param title What is the matter, in a line.
     * @param body What it means, and what acting on it does.
     * @param action What the button that acts on it says.
     * @param later What the button that puts it off says.
     * @param key Which notice it is, for whoever acts on it; empty for the password one.
     */
    void showNotice(const QString& title, const QString& body, const QString& action, const QString& later,
                    const QString& key = QString());

    /** @return Which notice is shown, as showNotice() was given it. */
    QString key() const { return key_; }

signals:
    /** @brief The action was chosen; the bar has hidden. */
    void acted();

protected:
    /** @brief Paints the shield. */
    void paintEvent(QPaintEvent* event) override;

private:
    QLabel* title_ = nullptr;
    QLabel* body_ = nullptr;
    QPushButton* later_ = nullptr;
    QPushButton* action_ = nullptr;
    QString key_;
};
