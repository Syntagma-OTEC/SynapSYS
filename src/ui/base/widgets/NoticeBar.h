/**
 * @file NoticeBar.h
 * @brief A bar across the top of the conversation for something worth acting on, but not now if not now.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/panels/Banner.h"

/** @brief One notice at a time, hidden until shown and again once answered. */
class NoticeBar : public synapsys::ui::Banner {
    Q_OBJECT
public:
    /** @brief Builds the bar, hidden. */
    explicit NoticeBar(QWidget* parent = nullptr);

    /** @brief Shows a notice, in place of any shown before. */
    void showNotice(const QString& title, const QString& body, const QString& action, const QString& later,
                    const QString& key = QString());

    /** @return Which notice is shown, as showNotice() was given it. */
    QString key() const { return key_; }

signals:
    /** @brief The action was chosen; the bar has hidden. */
    void acted();

private:
    QPushButton* later_ = nullptr;
    QPushButton* action_ = nullptr;
    QString key_;
};
