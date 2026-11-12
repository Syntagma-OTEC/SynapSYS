#include "ShareContactDialog.h"

#include "src/theme/Typography.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/dialogs/DevicePopupParts.h"
#include "src/ui/components/elements/FirstContact/FirstContactParts.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/Icons.h"
#include "src/ui/pages/OverlayMessages.h"

#include <QClipboard>
#include <QFileDialog>
#include <QEvent>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPointer>
#include <QScopeGuard>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTextDocument>
#include <algorithm>
#include <QTimer>
#include <QVBoxLayout>

namespace {
    /** @brief The board's width of the pop-up's card: the overlay's 8 px padding and 1 px border on each side come off. */
    constexpr int kWidth = 520 - 2 * 8 - 2;

    /** @brief A saved code's module, in pixels: large enough to print. */
    constexpr int kSavedModule = 10;
}

ShareContactDialog::ShareContactDialog(const QString& link, QWidget* parent) : QDialog(parent), link_(link) {
    setObjectName(QStringLiteral("shareContactDialog"));
    setWindowTitle(tr("label.shareContactTitle"));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    // The title, with the cross beside it.
    auto* head = new QHBoxLayout;
    head->setSpacing(12);
    auto* title = synapsys::ui::plainLabel(new QLabel(windowTitle(), this));
    title->setObjectName(QStringLiteral("devicePopupTitle"));
    title->setWordWrap(true);
    auto* cross = new QPushButton(this);
    cross->setObjectName(QStringLiteral("devicePopupClose"));
    cross->setFixedSize(32, 32);
    cross->setIcon(synapsys::ui::themedIcon(u"close"));
    cross->setIconSize(QSize(16, 16));
    cross->setToolTip(tr("button.close"));
    cross->setAccessibleName(cross->toolTip());
    cross->setAutoDefault(false);
    connect(cross, &QPushButton::clicked, this, &QDialog::reject);
    head->addWidget(title, 1);
    head->addWidget(cross, 0, Qt::AlignTop);
    v->addLayout(head);

    auto* intro = synapsys::ui::plainLabel(new QLabel(tr("label.shareContactIntro"), this));
    intro->setObjectName(QStringLiteral("devicePopupText"));
    intro->setWordWrap(true);
    v->addWidget(intro);

    // The code, and beside it the link with what to do with it.
    auto* row = new QHBoxLayout;
    row->setSpacing(16);
    code_ = new synapsys::ui::QrCodeView(this);
    code_->setText(link_);
    row->addWidget(code_, 0, Qt::AlignVCenter);

    auto* side = new QVBoxLayout;
    side->setSpacing(8);
    auto* name = new QLabel(tr("label.yourLink"), this);
    name->setObjectName(QStringLiteral("devicePopupFieldName"));
    side->addWidget(name);

    // The whole link, broken anywhere: it has no spaces to break at.
    text_ = new QPlainTextEdit(link_, this);
    text_->setObjectName(QStringLiteral("contactLinkText"));
    text_->setReadOnly(true);
    text_->setWordWrapMode(QTextOption::WrapAnywhere);
    text_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    text_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPixelSize(synapsys::theme::textSize(synapsys::theme::Text::FinePrint));
    text_->setFont(mono);
    name->setBuddy(text_);
    text_->installEventFilter(this);
    side->addWidget(text_);

    // The two buttons side by side, one under the other where they do not fit.
    auto* actions = new QWidget(this);
    actions->setObjectName(QStringLiteral("shareContactActions"));
    auto* flow = new FlowLayout(actions, 8);
    flow->setContentsMargins(0, 0, 0, 0);
    copy_ = new QPushButton(tr("button.copyLink"), actions);
    copy_->setObjectName(QStringLiteral("devicePopupConfirm"));
    copy_->setAutoDefault(false);
    save_ = new QPushButton(tr("button.saveCodeImage"), actions);
    save_->setProperty("class", "secondary");
    save_->setAutoDefault(false);
    save_->setEnabled(code_->modules() > 0);

    // As wide as the longer of its two words, so "Copied" does not move the other button.
    copy_->setMinimumWidth(std::max(copy_->sizeHint().width(),
                                    QFontMetrics(copy_->font()).horizontalAdvance(tr("button.linkCopied")) + 32));
    flow->addWidget(copy_);
    flow->addWidget(save_);
    side->addWidget(actions);
    side->addStretch(1);
    row->addLayout(side, 1);
    v->addLayout(row);

    connect(copy_, &QPushButton::clicked, this, &ShareContactDialog::copyLink);
    connect(save_, &QPushButton::clicked, this, &ShareContactDialog::saveImage);

    // What the link is, and is not.
    v->addWidget(synapsys::ui::devicePopupNotes({ tr("label.shareContactPoint1"), tr("label.shareContactPoint2"),
                                                  tr("label.shareContactPoint3") }, this));

    fitLinkHeight();
}

void ShareContactDialog::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    fitLinkHeight();
}

bool ShareContactDialog::eventFilter(QObject* watched, QEvent* event) {
    // Its width is known once the row is laid out: as tall as the link then needs.
    if (watched == text_ && event->type() == QEvent::Resize) fitLinkHeight();
    return QDialog::eventFilter(watched, event);
}

void ShareContactDialog::fitLinkHeight() {
    // Its own resize comes back here before the viewport has followed: measured once, from a settled state.
    if (fitting_) return;
    fitting_ = true;
    const auto done = qScopeGuard([this] { fitting_ = false; });

    // Every line of it shown, no scroll bar: as tall as the text at the width it has (a monospace face,
    // broken anywhere, so a line holds as many characters as fit).
    const QFontMetrics fm(text_->font());
    const int margin = static_cast<int>(text_->document()->documentMargin());
    const int room = std::max(1, text_->viewport()->width() - 2 * margin);
    const int perLine = std::max(1, room / std::max(1, fm.horizontalAdvance(QLatin1Char('0'))));
    const int lines = std::max(2, static_cast<int>((link_.size() + perLine - 1) / perLine));
    const int chrome = std::max(0, text_->height() - text_->viewport()->height());
    const int wanted = lines * fm.lineSpacing() + 2 * margin + chrome;
    if (text_->minimumHeight() != wanted) text_->setFixedHeight(wanted);
}

void ShareContactDialog::copyLink() {
    QGuiApplication::clipboard()->setText(link_);

    // Said on the button for a moment.
    copy_->setText(tr("button.linkCopied"));
    QPointer<QPushButton> button = copy_;
    QTimer::singleShot(1600, this, [button] {
        if (button) button->setText(tr("button.copyLink"));
    });
}

void ShareContactDialog::saveImage() {
    const QImage image = code_->image(kSavedModule);
    if (image.isNull()) return;

    QSettings settings;
    const QString dir = settings.value(QStringLiteral("viewer/saveDir"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
    QString path = QFileDialog::getSaveFileName(this, tr("dialog.saveContactCode.title"),
        dir + QLatin1Char('/') + tr("label.contactCodeFileName") + QStringLiteral(".png"), QStringLiteral("*.png"));
    if (path.isEmpty()) return;

    // Typed without it: the kind's extension goes on the end.
    while (path.endsWith(QLatin1Char('.')) || path.endsWith(QLatin1Char(' '))) path.chop(1);
    if (QFileInfo(path).suffix().compare(QLatin1String("png"), Qt::CaseInsensitive) != 0) path += QStringLiteral(".png");
    settings.setValue(QStringLiteral("viewer/saveDir"), QFileInfo(path).absolutePath());

    // All or nothing.
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly) || !image.save(&out, "PNG") || !out.commit())
        synapsys::ui::showNotice(this, QMessageBox::Warning, tr("messageBox.saveContactCodeFailed.title"),
                                 tr("messageBox.saveContactCodeFailed.body"));
}
