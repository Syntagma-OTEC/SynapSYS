/**
 * @file LanguageChange.h
 * @brief Runs a widget's retranslation when the app's language changes, without a changeEvent override.
 * @author SashexSRB
 */

#pragma once

#include <QEvent>
#include <QObject>

#include <utility>

namespace synapsys::ui {

    /** @brief Calls a function on its parent's LanguageChange and lets the event through; dies with the parent. */
    template <typename Fn>
    class LanguageWatch final : public QObject {
    public:
        LanguageWatch(QObject* watched, Fn fn) : QObject(watched), fn_(std::move(fn)) { watched->installEventFilter(this); }

        bool eventFilter(QObject*, QEvent* event) override {
            if (event->type() == QEvent::LanguageChange) fn_();
            return false;
        }

    private:
        Fn fn_;
    };

    /** @brief Calls @p fn whenever the language of @p widget changes, before its children hear of it. */
    template <typename Fn>
    void onLanguageChange(QObject* widget, Fn fn) { new LanguageWatch<Fn>(widget, std::move(fn)); }

}
