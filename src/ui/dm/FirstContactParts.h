/**
 * @file FirstContactParts.h
 * @brief The pieces first contact (Phase 17b-1) shows in more than one place: the words grid and the QR code.
 * @author SashexSRB
 */

#pragma once

#include <QImage>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QLabel;

namespace synapsys::ui {

    /**
     * @class SafetyWordsGrid
     * @brief The eight safety words, numbered, in rows (boards SafetyWords and CallCompare).
     *
     * Each word in a 44 px cell; a word too long for its cell is drawn a little
     * smaller rather than cut, so a narrow window still shows all of it.
     */
    class SafetyWordsGrid : public QWidget {
        Q_OBJECT
    public:
        /**
         * @param columns 4 in the pop-up, 2 in a call's panel.
         * @param wordScale The word's size against the body text: 17/16 in the pop-up, 15/16 in a call.
         */
        SafetyWordsGrid(int columns, qreal wordScale, QWidget* parent = nullptr);

        /** @brief Shows these words; empty shows nothing. */
        void setWords(const QStringList& words);

        /** @return The words shown. */
        const QStringList& words() const { return words_; }

        /** @brief Lays the cells out again in this many columns. */
        void setColumns(int columns);

    protected:
        void resizeEvent(QResizeEvent* event) override;

    private:
        void rebuild();
        void fitWords();

        int columns_;
        qreal wordScale_;
        QStringList words_;
        QVector<QLabel*> wordLabels_;
    };

    /**
     * @class QrCodeView
     * @brief A QR code drawn by the app (Nayuki's generator, error correction M), dark on white.
     *
     * Whole modules only, never smoothed: a module drawn across two pixels is
     * what makes a code on a screen hard to scan.
     */
    class QrCodeView : public QWidget {
        Q_OBJECT
    public:
        explicit QrCodeView(QWidget* parent = nullptr);

        /**
         * @brief Encodes text; what does not fit any version leaves the code empty.
         * @return Whether it was encoded.
         */
        bool setText(const QString& text);

        /** @return Modules per side, 0 when empty. */
        int modules() const { return size_; }

        /** @return Whether the module at (x, y) is dark. */
        bool dark(int x, int y) const;

        /**
         * @brief The code as an image to save: each module @p modulePx pixels, a quiet zone of four modules.
         */
        QImage image(int modulePx = 8) const;

        QSize sizeHint() const override;
        QSize minimumSizeHint() const override;

    protected:
        void paintEvent(QPaintEvent* event) override;

    private:
        /** @return The pixels a module takes at the current size. */
        int modulePx() const;

        int size_ = 0;
        QVector<bool> cells_;
    };

}
