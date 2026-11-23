#include "PasswordChecklist.h"

#include "src/theme/ThemeColors.h"
#include "src/crypto/PasswordPolicy.h"

#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    enum RowIndex { Length, Case, Digit, Special, Username, Common, Match, RowCount };

    /** @brief How wide a mark's circle is. */
    constexpr int kMark = 16;

    /**
     * @class RuleMark
     * @brief A ring for a rule not met yet, a filled circle with a tick for one met.
     *
     * As tall as its rule's first line, with the circle centred on the
     * middle of its capitals rather than of the line, whose room for
     * descenders would leave the circle sitting high.
     */
    class RuleMark : public QWidget {
    public:
        explicit RuleMark(QWidget* parent) : QWidget(parent) {
            // Named, so the theme leaves it unfilled: only the circle is drawn.
            setObjectName(QStringLiteral("passwordRuleMark"));
            setFixedSize(kMark, kMark);
        }

        /** @brief Takes the height of a line of its rule's text, and where the middle of its capitals is. */
        void matchLine(const QFontMetrics& fm) {
            centre_ = fm.ascent() - fm.capHeight() / 2.0;
            setFixedSize(kMark, std::max(kMark, fm.height()));
            update();
        }

        void setMet(bool met) {
            if (met == met_) return;
            met_ = met;
            update();
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            const auto& colors = synapsys::theme::ThemeColors::instance();
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);

            // The circle level with the capitals, and the tick drawn from its corner.
            const qreal top = std::clamp(centre_ - kMark / 2.0, 0.0, qreal(height() - kMark));
            const QRectF r = QRectF(0, top, kMark, kMark).adjusted(1, 1, -1, -1);

            if (!met_) {
                p.setPen(QPen(colors.color(QStringLiteral("text-faint")), 2));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(r.adjusted(1, 1, -1, -1));
                return;
            }

            p.setPen(Qt::NoPen);
            p.setBrush(colors.color(QStringLiteral("status-online")));
            p.drawEllipse(r);

            QPen tick(colors.color(QStringLiteral("bg-base")), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(tick);
            p.drawPolyline(QPolygonF{ QPointF(4.5, top + 8.2), QPointF(7.0, top + 10.7), QPointF(11.5, top + 5.5) });
        }

    private:
        bool met_ = false;

        /** @brief Where the middle of the text's capitals is, from the top; see matchLine(). */
        qreal centre_ = kMark / 2.0;
    };
}

PasswordChecklist::PasswordChecklist(QLineEdit* password, QLineEdit* confirm, QWidget* parent)
    : QWidget(parent), password_(password), confirm_(confirm)
{
    setObjectName(QStringLiteral("passwordChecklist"));

    // As tall as its rules, never more: a form with room to spare spreads them apart otherwise.
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

    grid_ = new QGridLayout(this);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setHorizontalSpacing(16);
    grid_->setVerticalSpacing(5);

    for (int i = 0; i < RowCount; ++i) {
        Row row;
        row.row = new QWidget(this);
        row.row->setObjectName(QStringLiteral("passwordRule"));

        auto* h = new QHBoxLayout(row.row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);

        row.mark = new RuleMark(row.row);
        row.text = new QLabel(row.row);
        row.text->setObjectName(QStringLiteral("passwordRuleText"));
        row.text->setTextFormat(Qt::PlainText);

        // Its first line level with the mark, however tall the grid row is.
        row.text->setAlignment(Qt::AlignLeft | Qt::AlignTop);

        h->addWidget(row.mark, 0, Qt::AlignTop);
        h->addWidget(row.text, 1);
        grid_->addWidget(row.row, i, 0, Qt::AlignTop);
        rows_.append(row);
    }

    // The username's rule only once there is a username; the second field's only with one.
    rows_[Username].row->hide();
    rows_[Match].row->setVisible(confirm_ != nullptr);

    if (password_) {
        password_->setMaxLength(synapsys::utils::kPasswordMaxLength);
        connect(password_, &QLineEdit::textChanged, this, &PasswordChecklist::refresh);
    }
    if (confirm_) {
        confirm_->setMaxLength(synapsys::utils::kPasswordMaxLength);
        connect(confirm_, &QLineEdit::textChanged, this, &PasswordChecklist::refresh);
    }

    // The marks and words take the theme's colours, so they follow a switch of it.
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, &PasswordChecklist::refresh);

    retranslate();
    refresh();
}

void PasswordChecklist::setWrapping(bool wrap) {
    for (const Row& row : std::as_const(rows_)) row.text->setWordWrap(wrap);
}

void PasswordChecklist::setUsername(const QString& username) {
    username_ = username;
    refresh();
}

void PasswordChecklist::followUsername(QLineEdit* field) {
    usernameField_ = field;
    if (field) connect(field, &QLineEdit::textChanged, this, &PasswordChecklist::refresh);
    refresh();
}

void PasswordChecklist::refresh() {
    const QString password = password_ ? password_->text() : QString();
    const QString username = usernameField_ ? usernameField_->text().trimmed() : username_;
    const synapsys::utils::PasswordCheck check = synapsys::utils::checkPassword(password, username);

    // Both typed and the same; nothing to agree on before the first is there.
    const bool match = !confirm_ || (!password.isEmpty() && confirm_->text() == password);

    const bool met[RowCount] = { check.longEnough, check.mixedCase, check.digit, check.special,
                                 check.notUsername, check.notCommon, match };
    const auto& colors = synapsys::theme::ThemeColors::instance();
    for (int i = 0; i < RowCount; ++i) {
        static_cast<RuleMark*>(rows_[i].mark)->setMet(met[i]);

        // What is left to do stands out; what is done steps back.
        rows_[i].text->setStyleSheet(QStringLiteral("color: %1;")
            .arg(colors.color(met[i] ? QStringLiteral("text-muted") : QStringLiteral("text-primary")).name()));
    }

    rows_[Username].row->setVisible(username.size() >= 3);

    satisfied_ = check.passes() && match;
    emit changed(satisfied_);
}

void PasswordChecklist::retranslate() {
    rows_[Length].text->setText(tr("label.passwordRuleLength").arg(synapsys::utils::kPasswordMinLength));
    rows_[Case].text->setText(tr("label.passwordRuleCase"));
    rows_[Digit].text->setText(tr("label.passwordRuleDigit"));
    rows_[Special].text->setText(tr("label.passwordRuleSpecial"));
    rows_[Username].text->setText(tr("label.passwordRuleUsername"));
    rows_[Common].text->setText(tr("label.passwordRuleCommon"));
    rows_[Match].text->setText(tr("label.passwordRuleMatch"));
}

void PasswordChecklist::alignMarks() {
    for (const Row& row : std::as_const(rows_))
        static_cast<RuleMark*>(row.mark)->matchLine(row.text->fontMetrics());
}

void PasswordChecklist::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();

    // The theme's font lands at polish, after the rows were built.
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) alignMarks();
    QWidget::changeEvent(event);
}

void PasswordChecklist::showEvent(QShowEvent* event) {
    alignMarks();
    QWidget::showEvent(event);
}

void PasswordChecklist::setColumns(int columns) {
    // Down the first column, then the next, in the rules' own order.
    columns = std::max(1, columns);
    const int perColumn = (RowCount + columns - 1) / columns;
    for (int i = 0; i < RowCount; ++i) {
        grid_->removeWidget(rows_[i].row);
        grid_->addWidget(rows_[i].row, i % perColumn, i / perColumn, Qt::AlignTop);
    }
}
