#include "SettingsCard.h"

#include "src/ui/base/PlainText.h"

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

using synapsys::ui::SaveBar;
using synapsys::ui::SettingsCard;
using synapsys::ui::SettingsRow;

namespace {
    /** @brief Room inside a card, left and right of its rows. */
    constexpr int kCardSide = 16;

    /** @brief How far a row that depends on the one above is moved in. */
    constexpr int kIndent = 24;

    /** @brief How tall a row is at least, so rows line up from page to page. */
    constexpr int kRowHeight = 52;

    /** @brief Room above and below a row's words. */
    constexpr int kRowPad = 12;

    /** @brief Under this width of the section, names go over their fields and wrapping rows stack. */
    constexpr int kNarrowBelow = 600;

    /** @brief Between the cards of a column. */
    constexpr int kCardGap = 12;

    /** @brief Sets a property and lets the style sheet see it. */
    void setStyleProperty(QWidget* widget, const char* name, const QVariant& value) {
        widget->setProperty(name, value);
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
    }
}

SettingsRow::SettingsRow(QWidget* control, QWidget* parent)
    : QWidget(parent), control_(control) {
    setObjectName("settingsRow");
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumHeight(kRowHeight);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(kCardSide, kRowPad, kCardSide, kRowPad);
    layout->setSpacing(16);

    // The name over its hint, taking what the control leaves.
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    name_ = new QLabel(this);
    name_->setObjectName("settingsRowName");
    name_->setWordWrap(true);
    hint_ = new QLabel(this);
    hint_->setObjectName("settingsRowHint");
    hint_->setWordWrap(true);
    hint_->hide();
    words->addWidget(name_);
    words->addWidget(hint_);
    layout->addLayout(words, 1);

    if (control_) {
        if (auto* button = qobject_cast<QPushButton*>(control_)) fitButton(button);
        layout->addWidget(control_, 0, Qt::AlignVCenter);
    }
}

void SettingsRow::setText(const QString& name, const QString& hint) {
    name_->setText(name);
    name_->setVisible(!name.isEmpty());
    hint_->setText(hint);
    hint_->setVisible(!hint.isEmpty());

    // A switch says nothing itself: a screen reader names it by its row.
    auto* button = qobject_cast<QAbstractButton*>(control_);
    if (button && button->text().isEmpty()) button->setAccessibleName(name);
}

void SettingsRow::setIndented(bool indented) {
    layout()->setContentsMargins(kCardSide + (indented ? kIndent : 0), kRowPad, kCardSide, kRowPad);
    setStyleProperty(this, "indented", indented);
}

SettingsCard::SettingsCard(QWidget* parent)
    : QFrame(parent) {
    setObjectName("settingsCard");

    body_ = new QVBoxLayout(this);
    body_->setContentsMargins(0, 0, 0, 0);
    body_->setSpacing(0);

    // The heading: the title, then its note, then room for a button at the right end.
    auto* head = new QWidget(this);
    head_ = head;
    head->setObjectName("settingsCardHead");
    head->setAttribute(Qt::WA_StyledBackground, true);
    header_ = new QHBoxLayout(head);
    header_->setContentsMargins(kCardSide, 14, kCardSide, 6);  // A button at the right end lines up with the rows under it.
    header_->setSpacing(6);

    // A heading can be a role's or a channel's own name: shown as it is, never as markup.
    title_ = synapsys::ui::plainLabel(new QLabel(head));
    title_->setObjectName("settingsCardTitle");
    title_->setWordWrap(true);

    hint_ = synapsys::ui::plainLabel(new QLabel(head));
    hint_->setObjectName("settingsCardHint");
    hint_->setWordWrap(true);
    hint_->hide();

    header_->addWidget(title_);
    header_->addWidget(hint_, 1);
    body_->addWidget(head);

    // A card without a heading, as About's, starts with its first row.
    head->hide();
}

void SettingsCard::setTitle(const QString& title, const QString& hint) {
    title_->setText(title);
    hint_->setText(hint.isEmpty() ? QString() : QStringLiteral("· ") + hint);
    hint_->setVisible(!hint.isEmpty());
    head_->setVisible(!title.isEmpty() || header_->count() > 2);
}

void SettingsCard::setDanger(bool danger) {
    setStyleProperty(this, "danger", danger);
}

void SettingsCard::addHeaderWidget(QWidget* widget) {
    if (auto* button = qobject_cast<QPushButton*>(widget)) fitButton(button);
    header_->addWidget(widget, 0, Qt::AlignVCenter);
    head_->show();
}

SettingsRow* SettingsCard::addRow(QWidget* control, const QString& name, const QString& hint) {
    auto* row = new SettingsRow(control, this);
    row->setText(name, hint);
    append(row);
    return row;
}

QWidget* SettingsCard::addField(QLabel* name, QWidget* field, QLabel* hint, int nameWidth) {
    auto* row = new QWidget(this);
    row->setObjectName("settingsRow");
    row->setAttribute(Qt::WA_StyledBackground, true);

    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(kCardSide, kRowPad, kCardSide, kRowPad);
    layout->setSpacing(16);

    // The name lines up with the field's first line; a hint goes under the field.
    name->setParent(row);
    name->setObjectName("settingsFieldName");
    name->setFixedWidth(nameWidth);
    name->setWordWrap(true);
    name->setBuddy(field);
    layout->addWidget(name, 0, Qt::AlignTop);

    auto* column = new QVBoxLayout;
    column->setSpacing(4);
    column->addWidget(field);
    if (hint) {
        hint->setParent(row);
        hint->setObjectName("settingsRowHint");
        hint->setWordWrap(true);
        column->addWidget(hint);
    }
    layout->addLayout(column, 1);

    // Centred on the field's height, as the field's own text is.
    name->setMinimumHeight(field->sizeHint().height());
    fieldRows_.append({ layout, name, nameWidth });
    append(row);
    return row;
}

void SettingsCard::addWrappingRow(QBoxLayout* row) {
    wrappingRows_.append(row);
}

void SettingsCard::showEvent(QShowEvent* event) {
    QFrame::showEvent(event);
    if (viewport_) return;

    // The section's scroll area: its width is what the card may have, whatever the card's own least width.
    for (QWidget* up = parentWidget(); up; up = up->parentWidget()) {
        if (auto* area = qobject_cast<QAbstractScrollArea*>(up)) {
            viewport_ = area->viewport();
            viewport_->installEventFilter(this);
            fitToWidth(viewport_->width());
            break;
        }
    }
}

bool SettingsCard::eventFilter(QObject* watched, QEvent* event) {
    if (watched == viewport_ && event->type() == QEvent::Resize) fitToWidth(viewport_->width());
    return QFrame::eventFilter(watched, event);
}

void SettingsCard::fitToWidth(int room) {
    const bool narrow = room < kNarrowBelow;
    if (narrow == narrow_) return;
    narrow_ = narrow;

    for (const FieldRow& field : std::as_const(fieldRows_)) {
        field.row->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        field.row->setSpacing(narrow ? 6 : 16);
        if (narrow) {
            field.name->setMinimumWidth(0);
            field.name->setMaximumWidth(QWIDGETSIZE_MAX);
        } else {
            field.name->setFixedWidth(field.nameWidth);
        }
    }
    for (QBoxLayout* row : std::as_const(wrappingRows_))
        row->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
}

void SettingsCard::append(QWidget* widget) {
    // A block left without its line keeps none; anything else first gets the stronger one.
    const QVariant ruled = widget->property("ruled");
    if (!hasBody_ && (!ruled.isValid() || ruled.toBool())) widget->setProperty("first", true);
    hasBody_ = true;
    body_->addWidget(widget);
}

void SettingsCard::addBlock(QWidget* widget, bool ruled) {
    widget->setParent(this);
    widget->setProperty("settingsBlock", true);
    widget->setAttribute(Qt::WA_StyledBackground, true);
    widget->setProperty("ruled", ruled);
    append(widget);
}

QWidget* SettingsCard::addBlock(QLayout* layout, bool ruled) {
    auto* block = new QWidget(this);
    block->setProperty("settingsBlock", true);
    block->setAttribute(Qt::WA_StyledBackground, true);
    block->setProperty("ruled", ruled);
    layout->setContentsMargins(kCardSide, 10, kCardSide, 12);
    block->setLayout(layout);
    append(block);
    return block;
}

QLabel* SettingsCard::addNote(const QString& text) {
    auto* note = new QLabel(text, this);
    note->setObjectName("settingsCardNote");
    note->setWordWrap(true);
    note->setContentsMargins(kCardSide, 8, kCardSide, 12);
    body_->addWidget(note);
    return note;
}

SaveBar::SaveBar(QWidget* parent)
    : QFrame(parent) {
    setObjectName("saveBar");

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(16, 10, 12, 10);
    layout->setSpacing(10);

    text_ = new QLabel(this);
    text_->setObjectName("saveBarText");
    text_->setWordWrap(true);

    discard_ = new QPushButton(this);
    discard_->setProperty("class", "secondary");
    discard_->setCursor(Qt::PointingHandCursor);

    save_ = new QPushButton(this);
    save_->setProperty("class", "primary");
    save_->setCursor(Qt::PointingHandCursor);
    save_->setDefault(false);

    layout->addWidget(text_, 1);
    layout->addWidget(discard_);
    layout->addWidget(save_);

    connect(discard_, &QPushButton::clicked, this, &SaveBar::discardRequested);
    connect(save_, &QPushButton::clicked, this, &SaveBar::saveRequested);

    retranslate();
    hide();
}

void SaveBar::setDirty(bool dirty) {
    dirty_ = dirty;
    setVisible(dirty);
}

void SaveBar::setSaveEnabled(bool enabled) {
    save_->setEnabled(enabled);
}

void SaveBar::retranslate() {
    text_->setText(QCoreApplication::translate("SettingsCard", "label.unsavedChanges"));
    discard_->setText(QCoreApplication::translate("SettingsCard", "button.discard"));
    save_->setText(QCoreApplication::translate("SettingsCard", "button.saveChanges"));
}

QLabel* synapsys::ui::settingsIntro(const QString& text, QWidget* parent) {
    auto* intro = new QLabel(text, parent);
    intro->setObjectName("settingsIntro");
    intro->setWordWrap(true);
    return intro;
}

QLabel* synapsys::ui::settingsSideHeading(QWidget* parent) {
    auto* title = new QLabel(parent);
    title->setObjectName("settingsSideHeading");
    QFont capitals = title->font();
    capitals.setCapitalization(QFont::AllUppercase);
    title->setFont(capitals);
    return title;
}

void synapsys::ui::fitButton(QPushButton* button) {
    // As wide as its words, whatever the row leaves it: a narrow window wraps the words beside it instead.
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

QPushButton* synapsys::ui::settingsButton(const char* kind, QWidget* parent) {
    auto* button = new QPushButton(parent);
    button->setProperty("class", QString::fromLatin1(kind));
    button->setCursor(Qt::PointingHandCursor);
    fitButton(button);
    return button;
}

synapsys::ui::SettingsColumn::SettingsColumn(QWidget* parent)
    : QWidget(parent) {
    layout_ = new QVBoxLayout(this);
    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->setSpacing(kCardGap);
    layout_->addStretch(1);
}

int synapsys::ui::SettingsColumn::heightForWidth(int width) const {
    return isHidden() ? 0 : QWidget::heightForWidth(width);
}

QSize synapsys::ui::SettingsColumn::minimumSizeHint() const {
    return isHidden() ? QSize(0, 0) : QWidget::minimumSizeHint();
}

void synapsys::ui::SettingsColumn::addCard(QWidget* card) {
    // Above the stretch that keeps the cards at the top.
    layout_->insertWidget(layout_->count() - 1, card);
}
