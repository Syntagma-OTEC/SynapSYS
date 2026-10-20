/**
 * @file ElidedLabel.h
 * @brief One line of text, cut short with an ellipsis where it does not fit.
 * @author SashexSRB
 *
 * A QLabel is as wide as its text and no narrower, so a long name kept a
 * whole row, and the window with it, from getting narrower. This one asks
 * for its text's width but may get none, and draws what fits. The text is
 * drawn as text, never as markup.
 */

#pragma once

#include <QLabel>

/**
 * @class ElidedLabel
 * @brief A label that shrinks below its text, an ellipsis at the end of what is cut.
 */
class ElidedLabel : public QLabel {
public:
    /**
     * @brief An empty label, its text always plain: it is cut by characters, which would break markup, and what
     *        it shows is usually someone's own words, as a name.
     * @param parent Parent widget.
     */
    explicit ElidedLabel(QWidget* parent = nullptr) : QLabel(parent) { setTextFormat(Qt::PlainText); }

    /** @brief The whole text, drawn as much of it as fits. */
    void setFullText(const QString& text);

    /** @return The whole text. */
    QString fullText() const { return full_; }

    /** @return As wide as the whole text. */
    QSize sizeHint() const override;

    /** @return No width of its own. */
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString full_;
};
