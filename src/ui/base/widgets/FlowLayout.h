/**
 * @file FlowLayout.h
 * @brief Lays widgets out left to right, wrapping onto new lines like text.
 * @author SashexSRB
 *
 * For rows of chips whose number is not known in advance, such as the roles
 * on a member card: however many there are, they wrap within the width
 * instead of pushing it.
 */

#pragma once

#include <QLayout>
#include <QList>

/** @brief Places items in rows, starting a new row when the next one does not fit. */
class FlowLayout : public QLayout {
public:
    /** @brief Builds the layout. */
    explicit FlowLayout(QWidget* parent = nullptr, int spacing = 6);

    /** @brief Deletes the layout items; the widgets belong to their parent. */
    ~FlowLayout() override;

    /** @param item Appended after the others; the layout owns it. */
    void addItem(QLayoutItem* item) override;

    /** @return How many items there are. */
    int count() const override;

    /** @return The item, or null past the end. */
    QLayoutItem* itemAt(int index) const override;

    /** @brief Removes an item and hands it over. @return The item, or null past the end. */
    QLayoutItem* takeAt(int index) override;

    /** @return None: the layout takes the width it is given and the height it needs. */
    Qt::Orientations expandingDirections() const override;

    /** @return true: how tall it is depends on where the lines break. */
    bool hasHeightForWidth() const override;

    /** @return The height the items need at that width. */
    int heightForWidth(int width) const override;

    /** @return The widest item: narrower than that, nothing fits. */
    QSize minimumSize() const override;

    /** @return The same as minimumSize(); the real height comes from heightForWidth(). */
    QSize sizeHint() const override;

    /** @param rect Where to place the items. */
    void setGeometry(const QRect& rect) override;

    /**
     * @brief How each line sits: Qt::AlignRight packs it against the right edge, Qt::AlignVCenter
     *        centres each item on its line's height. Left and top, as before, by default.
     */
    void setLineAlignment(Qt::Alignment alignment) { lineAlignment_ = alignment; invalidate(); }

private:
    /** @brief Works out where every item goes within a rectangle. @return The height used. */
    int arrange(const QRect& rect, bool apply) const;

    /** @brief The items, in order. */
    QList<QLayoutItem*> items_;

    /** @brief The gap between items. */
    int spacing_;

    Qt::Alignment lineAlignment_ = Qt::AlignLeft | Qt::AlignTop;
};
