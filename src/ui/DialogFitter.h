/**
 * @file DialogFitter.h
 * @brief Grows every dialog to fit what it shows.
 * @author SashexSRB
 *
 * A dialog is sized when it is built, from numbers chosen for one font, one
 * language and one style, and a layout alone does not rescue it: wrapped text
 * needs a height that depends on the width, which a window's minimum size
 * never accounts for, and QMessageBox fixes its own size before the
 * stylesheet's padding is known. Either way the content comes out cut off or
 * drawn over itself as soon as the font, the language or the text differs.
 *
 * So one filter on the application looks at every dialog as it is shown, and
 * again whenever its layout changes, and grows it until its content fits:
 * to the size its layout prefers when it opens, and at least to the size its
 * layout needs after that, wrapped text included. It never shrinks a dialog,
 * so a size someone chose by hand, or dragged to, stays.
 */

#pragma once

#include <QObject>

class QWidget;

namespace synapsys::ui {

    /**
     * @class DialogFitter
     * @brief Application event filter that sizes dialogs to their content.
     */
    class DialogFitter : public QObject {
    public:
        /**
         * @brief Installs one fitter on the application.
         * @param app The application, which also owns the fitter.
         */
        static void install(QObject* app);

        /**
         * @brief Grows a dialog until its content fits, and keeps it on screen.
         * @param dialog A top-level widget with a layout.
         * @param preferred true to grow to what the layout prefers, as on
         *        opening; false for only what it needs.
         */
        static void fit(QWidget* dialog, bool preferred);

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        explicit DialogFitter(QObject* parent) : QObject(parent) {}
    };

}
