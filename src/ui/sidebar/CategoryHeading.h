/**
 * @file CategoryHeading.h
 * @brief A category's heading outside the channel tree, painted and folding as the tree's are.
 * @author SashexSRB
 */

#pragma once

#include <QWidget>

/** @brief A category row as a widget: its name and chevron, a click folds it, the tree's "+" while pointed at. */
class CategoryHeading : public QWidget {
    Q_OBJECT

public:
    explicit CategoryHeading(QWidget* parent = nullptr);

    /** @brief The words, plain text. */
    void setName(const QString& name);

    /** @brief What the "+" does, as its tooltip; empty for no "+". */
    void setAddTip(const QString& tip);

    bool isOpen() const { return open_; }

signals:
    void toggled(bool open);

    /** @brief The "+" was used; @p at is under it, on screen. */
    void addClicked(const QPoint& at);

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    QRect addBox() const;

    QString name_;
    QString addTip_;
    bool open_ = true;
};
