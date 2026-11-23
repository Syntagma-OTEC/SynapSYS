#include "LinkDeviceDialog.h"

#include "src/controllers/devices/LinkController.h"
#include "src/crypto/DeviceIdentity.h"
#include "src/theme/Typography.h"
#include "src/ui/DeviceLabels.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/dialogs/DevicePopupParts.h"
#include "src/crypto/LinkWords.h"

#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QRegularExpression>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

#include <cmath>

using synapsys::controller::LinkController;
using synapsys::crypto::LinkWords;

namespace {
    /** @brief The board's width of the pop-up's card: the overlay's 8 px padding and 1 px border on each side come off. */
    constexpr int kWidth = 520 - 2 * 8 - 2;

    /** @brief Most characters a word field takes: a pasted phrase of six words is spread out from the first. */
    constexpr int kFieldMaxLength = 200;

    /** @brief Sets a property and lets the style sheet see it. */
    void setStyleProperty(QWidget* widget, const char* name, const QVariant& value) {
        if (widget->property(name) == value) return;
        widget->setProperty(name, value);
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
    }

    /** @brief A page of the steps, with the board's 14 px between its parts. */
    QVBoxLayout* stepLayout(QWidget* page) {
        auto* v = new QVBoxLayout(page);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(14);
        return v;
    }

    /** @brief Buttons at the right end of a step. */
    QHBoxLayout* buttonRow(std::initializer_list<QPushButton*> buttons) {
        auto* row = new QHBoxLayout;
        row->setSpacing(8);
        row->addStretch(1);
        for (QPushButton* button : buttons) row->addWidget(button);
        return row;
    }

    QLabel* textLabel(const QString& name, QWidget* parent) {
        auto* label = synapsys::ui::plainLabel(new QLabel(parent));
        label->setObjectName(name);
        label->setWordWrap(true);
        return label;
    }
}

LinkDeviceDialog::LinkDeviceDialog(LinkController* link, const QString& ownName, QWidget* parent)
    : QDialog(parent), link_(link), ownName_(ownName) {
    ++open_;
    setObjectName("linkDeviceDialog");
    setWindowTitle(tr("label.linkDeviceTitle"));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    // The title, and the cross that closes the pop-up.
    auto* head = new QHBoxLayout;
    head->setSpacing(12);
    auto* title = new QLabel(windowTitle(), this);
    title->setObjectName("devicePopupTitle");
    auto* close = new QPushButton(this);
    close->setObjectName("devicePopupClose");
    close->setIcon(synapsys::ui::tintedIcon(u"close", QStringLiteral("text-muted")));
    close->setIconSize(QSize(16, 16));
    close->setFixedSize(32, 32);
    close->setAccessibleName(tr("button.close"));
    close->setAutoDefault(false);
    head->addWidget(title, 1);
    head->addWidget(close);
    v->addLayout(head);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);

    steps_ = new QWidget(this);
    steps_->setObjectName("linkDeviceSteps");
    auto* stepsLayout = new QVBoxLayout(steps_);
    stepsLayout->setContentsMargins(0, 0, 0, 0);
    v->addWidget(steps_);
    const auto addStep = [this, stepsLayout](QWidget* page) {
        stepsLayout->addWidget(page);
        pages_.append(page);
    };

    // 1. The words, three to a row.
    auto* wordsPage = new QWidget(steps_);
    wordsPage->setObjectName("linkDeviceStep");
    auto* wordsLayout = stepLayout(wordsPage);
    auto* lead = textLabel(QStringLiteral("devicePopupText"), wordsPage);
    lead->setText(tr("label.linkDeviceLead"));
    wordsLayout->addWidget(lead);

    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(8);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono = synapsys::theme::textFont(synapsys::theme::Text::Body, mono);
    for (int i = 0; i < LinkWords::kWordCount; ++i) {
        auto* cell = new QVBoxLayout;
        cell->setSpacing(4);
        auto* label = new QLabel(tr("label.linkWordN").arg(i + 1), wordsPage);
        label->setObjectName("devicePopupSmallLabel");
        auto* field = new QLineEdit(wordsPage);
        field->setObjectName("linkWord");
        field->setFont(mono);
        field->setFixedHeight(40);
        field->setMaxLength(kFieldMaxLength);
        field->setAccessibleName(label->text());
        field->installEventFilter(this);
        label->setBuddy(field);
        cell->addWidget(label);
        cell->addWidget(field);
        grid->addLayout(cell, i / 3, i % 3);
        grid->setColumnStretch(i % 3, 1);
        words_.append(field);
        typedLength_.append(0);
        connect(field, &QLineEdit::textEdited, this, [this, i](const QString& text) { onWordEdited(i, text); });
    }
    wordsLayout->addLayout(grid);

    auto* listHint = textLabel(QStringLiteral("devicePopupSmallLabel"), wordsPage);
    listHint->setText(tr("label.linkDeviceListHint"));
    wordsLayout->addWidget(listHint);
    wordsLayout->addWidget(synapsys::ui::devicePopupNotes({ tr("label.linkDeviceNote1"), tr("label.linkDeviceNote2"),
                                                            tr("label.linkDeviceNote3") }, wordsPage));
    wordsError_ = textLabel(QStringLiteral("stepError"), wordsPage);
    wordsError_->hide();
    wordsLayout->addWidget(wordsError_);

    cancel_ = new QPushButton(tr("button.cancel"), wordsPage);
    cancel_->setProperty("class", "secondary");
    next_ = new QPushButton(tr("button.next"), wordsPage);
    next_->setObjectName("devicePopupConfirm");
    next_->setEnabled(false);
    wordsLayout->addLayout(buttonRow({ cancel_, next_ }));
    addStep(wordsPage);
    connect(cancel_, &QPushButton::clicked, this, &QDialog::reject);
    connect(next_, &QPushButton::clicked, this, &LinkDeviceDialog::next);

    // 2. The device the words belong to: what it runs on, and its name.
    auto* confirmPage = new QWidget(steps_);
    confirmPage->setObjectName("linkDeviceStep");
    auto* confirmLayout = stepLayout(confirmPage);
    confirmText_ = textLabel(QStringLiteral("devicePopupText"), confirmPage);
    confirmLayout->addWidget(confirmText_);
    auto* nameBlock = new QVBoxLayout;
    nameBlock->setSpacing(4);
    auto* nameLabel = new QLabel(tr("label.linkDeviceNameField"), confirmPage);
    nameLabel->setObjectName("devicePopupSmallLabel");
    nameLabel->setWordWrap(true);
    name_ = new QLineEdit(confirmPage);
    name_->setObjectName("devicePopupField");
    name_->setMaxLength(synapsys::network::DeviceIdentity::kMaxNameLength);
    name_->setFixedHeight(32);
    nameLabel->setBuddy(name_);
    nameBlock->addWidget(nameLabel);
    nameBlock->addWidget(name_);
    confirmLayout->addLayout(nameBlock);
    deny_ = new QPushButton(tr("button.deny"), confirmPage);
    deny_->setProperty("class", "secondary");
    accept_ = new QPushButton(tr("button.link"), confirmPage);
    accept_->setObjectName("devicePopupConfirm");
    confirmLayout->addLayout(buttonRow({ deny_, accept_ }));
    addStep(confirmPage);
    connect(deny_, &QPushButton::clicked, this, [this] { if (link_) link_->deny(); });
    connect(accept_, &QPushButton::clicked, this, [this] {
        if (!link_) return;
        newName_ = synapsys::network::DeviceIdentity::cleanName(name_->text());
        link_->accept(newName_);
    });

    // 3. On its way.
    auto* sendingPage = new QWidget(steps_);
    sendingPage->setObjectName("linkDeviceStep");
    auto* sendingLayout = stepLayout(sendingPage);
    sendingLayout->setSpacing(8);
    progressText_ = textLabel(QStringLiteral("devicePopupProgress"), sendingPage);
    progress_ = new QProgressBar(sendingPage);
    progress_->setObjectName("devicePopupBar");
    progress_->setRange(0, 100);
    progress_->setTextVisible(false);
    progress_->setFixedHeight(6);
    auto* background = textLabel(QStringLiteral("devicePopupFine"), sendingPage);
    background->setText(tr("label.linkDeviceBackground"));
    sendingLayout->addWidget(progressText_);
    sendingLayout->addWidget(progress_);
    sendingLayout->addWidget(background);
    sendingLayout->addSpacing(6);
    closeSending_ = new QPushButton(tr("button.close"), sendingPage);
    closeSending_->setProperty("class", "secondary");
    sendingLayout->addLayout(buttonRow({ closeSending_ }));
    addStep(sendingPage);
    connect(closeSending_, &QPushButton::clicked, this, &QDialog::reject);

    // 4. Linked.
    auto* linkedPage = new QWidget(steps_);
    linkedPage->setObjectName("linkDeviceStep");
    auto* linkedLayout = stepLayout(linkedPage);
    linkedText_ = textLabel(QStringLiteral("devicePopupText"), linkedPage);
    linkedLayout->addWidget(linkedText_);
    doneButton_ = new QPushButton(tr("button.done"), linkedPage);
    doneButton_->setObjectName("devicePopupConfirm");
    linkedLayout->addLayout(buttonRow({ doneButton_ }));
    addStep(linkedPage);
    connect(doneButton_, &QPushButton::clicked, this, &QDialog::accept);

    // The link's own word on where it stands.
    if (link_) {
        connect(link_, &LinkController::stateChanged, this, &LinkDeviceDialog::onStateChanged);
        connect(link_, &LinkController::progressChanged, this, &LinkDeviceDialog::refreshProgress);
        connect(link_, &LinkController::failed, this, &LinkDeviceDialog::onFailed);
        connect(link_, &LinkController::linked, this, [this](const QString&, const QString& name, const QString& platform) {
            if (!link_ || link_->role() != LinkController::Role::OldDevice) return;
            linkedText_->setText(tr("label.linkDeviceLinked").arg(synapsys::ui::deviceLabel(name, platform)));
            showStep(Step::Linked);
        });
    }

    // Opened again while an account is still on its way: that, not the words.
    showStep(Step::Words);
    onStateChanged();
    words_.first()->setFocus();
}

LinkDeviceDialog::~LinkDeviceDialog() {
    --open_;
}

void LinkDeviceDialog::done(int result) {
    // Before the account is on its way, closing ends the link; after, it goes on without the pop-up.
    if (link_ && link_->role() == LinkController::Role::OldDevice) {
        const LinkController::State state = link_->state();
        if (state == LinkController::State::Joining || state == LinkController::State::Exchanging
            || state == LinkController::State::Confirm)
            link_->cancel();
    }
    QDialog::done(result);
}

void LinkDeviceDialog::showStep(Step step) {
    step_ = step;
    for (int i = 0; i < pages_.size(); ++i) pages_[i]->setVisible(i == static_cast<int>(step));
    adjustSize();

    // Enter goes on with the step shown: Link, Close, Done (the words' Enter is their own).
    for (QPushButton* button : { next_, accept_, closeSending_, doneButton_ }) button->setDefault(false);
    if (step == Step::Confirm) accept_->setDefault(true);
    else if (step == Step::Sending) closeSending_->setDefault(true);
    else if (step == Step::Linked) doneButton_->setDefault(true);

    if (step == Step::Confirm) {
        name_->setFocus();
        name_->selectAll();
    } else if (step == Step::Sending) {
        closeSending_->setFocus();
    } else if (step == Step::Linked) {
        doneButton_->setFocus();
    }
}

void LinkDeviceDialog::onStateChanged() {
    if (!link_ || link_->role() != LinkController::Role::OldDevice) {
        refreshWords();
        return;
    }

    switch (link_->state()) {
        case LinkController::State::Joining:
        case LinkController::State::Exchanging:
            showStep(Step::Words);
            refreshWords();
            break;
        case LinkController::State::Confirm: {
            // What the words belong to, and a name for it, the platform's word to start with.
            const QString platform = link_->peerPlatform();
            confirmText_->setText(platform == QLatin1String("other") || platform.isEmpty()
                                  ? tr("label.linkDeviceConfirmOther").arg(ownName_)
                                  : tr("label.linkDeviceConfirm").arg(synapsys::ui::platformLabel(platform), ownName_));
            name_->setText(synapsys::ui::deviceLabel(QString(), platform));
            showStep(Step::Confirm);
            break;
        }
        case LinkController::State::Transferring:
        case LinkController::State::Finishing:
            refreshProgress();
            showStep(Step::Sending);
            break;
        default:
            refreshWords();
            break;
    }
}

bool LinkDeviceDialog::eventFilter(QObject* watched, QEvent* event) {
    auto* field = qobject_cast<QLineEdit*>(watched);
    const int index = field ? words_.indexOf(field) : -1;
    if (index < 0) return QDialog::eventFilter(watched, event);

    // A field left holding less than a word is marked; once the focus has moved, so it knows where it is.
    if (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut) {
        // Left, a completed word is taken as it stands: its filled-in rest no longer selected.
        if (event->type() == QEvent::FocusOut) field->deselect();
        QMetaObject::invokeMethod(this, &LinkDeviceDialog::refreshWords, Qt::QueuedConnection);
        return QDialog::eventFilter(watched, event);
    }
    if (event->type() != QEvent::KeyPress) return QDialog::eventFilter(watched, event);

    // Space or Enter takes the word as completed and goes on; Enter on a full set goes on to the next step.
    const int key = static_cast<QKeyEvent*>(event)->key();
    if (key == Qt::Key_Space || key == Qt::Key_Return || key == Qt::Key_Enter) {
        field->deselect();
        field->setCursorPosition(field->text().size());
        refreshWords();
        if ((key == Qt::Key_Return || key == Qt::Key_Enter) && next_->isEnabled()) {
            next();
        } else if (index + 1 < words_.size()) {
            words_[index + 1]->setFocus();
            words_[index + 1]->selectAll();
        }
        return true;
    }
    return QDialog::eventFilter(watched, event);
}

void LinkDeviceDialog::onWordEdited(int index, const QString& typed) {
    if (settingWords_) return;
    wordsError_->hide();

    // Typing elsewhere takes the other fields' completed words as they stand.
    for (int i = 0; i < words_.size(); ++i)
        if (i != index) words_[i]->deselect();

    // A phrase pasted or typed with spaces: one word to a field, from this one on.
    const QStringList parts = typed.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (typed.contains(QRegularExpression(QStringLiteral("\\s"))) && !parts.isEmpty()) {
        settingWords_ = true;
        int at = index;
        for (const QString& part : parts) {
            if (at >= words_.size()) break;
            words_[at]->setText(LinkWords::normalizeWord(part));
            typedLength_[at] = words_[at]->text().size();
            ++at;
        }
        if (parts.size() == 1) words_[index]->setText(LinkWords::normalizeWord(parts.first()));
        settingWords_ = false;
        words_[std::min<int>(at, words_.size() - 1)]->setFocus();
        refreshWords();
        return;
    }

    // Completed as it is typed: once the letters so far fit only one word of the list, the rest of it is
    // filled in and selected, so typing on replaces it. Not while letters are being taken away.
    QLineEdit* field = words_[index];
    const QString prefix = LinkWords::normalizeWord(typed);
    const bool grew = prefix.size() > typedLength_[index];
    typedLength_[index] = prefix.size();
    if (prefix != typed) {
        settingWords_ = true;
        field->setText(prefix);
        settingWords_ = false;
    }
    if (grew) {
        const QString word = LinkWords::uniqueCompletion(prefix);
        if (word.size() > prefix.size() && word.startsWith(prefix)) {
            settingWords_ = true;
            field->setText(word);
            field->setSelection(prefix.size(), word.size() - prefix.size());
            settingWords_ = false;
        }
    }
    refreshWords();
}

void LinkDeviceDialog::refreshWords() {
    const bool joining = link_ && link_->role() == LinkController::Role::OldDevice
        && (link_->state() == LinkController::State::Joining || link_->state() == LinkController::State::Exchanging);

    // A field is marked at once when nothing on the list starts with what it holds, and once left when it
    // holds less than a word.
    bool all = true;
    for (QLineEdit* field : std::as_const(words_)) {
        const QString text = LinkWords::normalizeWord(field->text());
        const bool word = LinkWords::isWord(text);
        const bool wrong = !text.isEmpty() && (LinkWords::completions(text, 1).isEmpty() || (!field->hasFocus() && !word));
        setStyleProperty(field, "invalid", wrong);
        field->setEnabled(!joining);
        all = all && word;
    }

    next_->setEnabled(all && !joining);
    next_->setText(joining ? tr("button.checking") : tr("button.next"));
}

void LinkDeviceDialog::next() {
    if (!link_) return;

    QStringList typed;
    for (QLineEdit* field : std::as_const(words_)) typed << field->text();

    wordsError_->hide();
    if (!link_->startOldDevice(typed)) {
        const QString error = link_->error();
        wordsError_->setText(error == QLatin1String("INVALID_WORDS") ? tr("errorMsg.linkInvalidWords")
                             : error == QLatin1String("BUSY")        ? tr("errorMsg.linkBusy")
                                                                     : tr("errorMsg.linkNotLinked"));
        wordsError_->show();
        adjustSize();
        return;
    }
    refreshWords();
}

void LinkDeviceDialog::refreshProgress() {
    if (!link_) return;

    const qint64 total = link_->bytesTotal();
    const int percent = link_->state() == LinkController::State::Finishing ? 100
                      : total > 0 ? static_cast<int>(std::clamp<qint64>(link_->bytesDone() * 100 / total, 0, 100)) : 0;
    const QString name = synapsys::ui::deviceLabel(newName_, link_->peerPlatform());
    progressText_->setText(tr("label.linkDeviceSending").arg(name, QString::number(percent)));
    progress_->setValue(percent);
}

void LinkDeviceDialog::onFailed(const QString& error, int retryAfterSeconds) {
    if (!link_ || link_->role() != LinkController::Role::OldDevice) return;

    // Denied here: nothing more to say.
    if (error == QLatin1String("DENIED") && step_ == Step::Confirm) {
        reject();
        return;
    }

    // Why, in words; the fields kept for a word mistyped, cleared for a set the new device has replaced.
    QString why;
    bool clear = true;
    if (error == QLatin1String("WORDS_MISMATCH") || error == QLatin1String("NO_PENDING_LINK")) {
        why = tr("errorMsg.linkWordsMismatch");
    } else if (error == QLatin1String("RATE_LIMITED")) {
        const int minutes = std::max(1, static_cast<int>(std::ceil(retryAfterSeconds / 60.0)));
        why = tr("errorMsg.linkRateLimited").arg(minutes);
        clear = false;
    } else if (error == QLatin1String("TOO_MANY_DEVICES")) {
        why = tr("errorMsg.linkTooManyDevices");
    } else if (error == QLatin1String("DISCONNECTED")) {
        why = tr("errorMsg.linkDisconnected");
        clear = false;
    } else if (error == QLatin1String("EXPIRED")) {
        why = tr("errorMsg.linkExpired");
    } else if (error == QLatin1String("DENIED")) {
        why = tr("errorMsg.linkDenied");
    } else {
        why = tr("errorMsg.linkFailed");
    }

    if (clear) {
        settingWords_ = true;
        for (int i = 0; i < words_.size(); ++i) {
            words_[i]->clear();
            typedLength_[i] = 0;
        }
        settingWords_ = false;
    }
    wordsError_->setText(why);
    wordsError_->show();
    showStep(Step::Words);
    refreshWords();
    words_.first()->setFocus();
}
