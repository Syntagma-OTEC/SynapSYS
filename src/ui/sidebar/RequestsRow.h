/** @file RequestsRow.h @brief A Messages tab row: Requests with its count pill, or Friends with "n online". */

#pragma once

#include <QAbstractButton>
#include <QFont>

/** @brief Marked while its page (the Requests or Friends view) is open. */
class RequestsRow : public QAbstractButton {
    Q_OBJECT
public:
    explicit RequestsRow(QWidget* parent = nullptr);

    /** @brief The glyph before the word: an icon's name; "mail" unless set. */
    void setGlyph(const QString& icon);

    /** @brief Muted words at the right end where no pill is (the Friends row's "3 online"); empty for none. */
    void setNote(const QString& note);
    QString note() const { return note_; }

    /** @brief How many requests are held; no pill at 0. */
    void setCount(int count);
    int count() const { return count_; }

    /** @brief Whether the Requests view is the open page: drawn as the open channel is. */
    void setChosen(bool chosen);
    bool chosen() const { return chosen_; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    /** @return The font its word is drawn in: a channel row's (Body). */
    QFont wordsFont() const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    int count_ = 0;
    QString glyph_ = QStringLiteral("mail");
    QString note_;
    bool chosen_ = false;
    bool hovered_ = false;
};
