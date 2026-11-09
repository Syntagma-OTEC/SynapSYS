#include "SafetyNumberDialog.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include <QCoreApplication>
#include <QFont>
#include <QTextOption>
#include <QTextDocument>
#include <QFontMetricsF>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTextEdit>
#include <QVBoxLayout>

namespace {
    // Broken into rows: sixteen groups on one line is a wall of hex people lose
    // their place in, which is when they give up and click the button anyway.
    QString wrapForReading(const QString& safetyNumber) {
        const QStringList groups = safetyNumber.split(QLatin1Char(':'));
        QStringList lines;
        for (int i = 0; i < groups.size(); i += 4)
            lines << QStringList(groups.mid(i, 4)).join(QLatin1Char(' '));
        return lines.join(QLatin1Char('\n'));
    }
}

SafetyNumberDialog::SafetyNumberDialog(const QString& peerName,
                                       const QString& safetyNumber,
                                       bool alreadyVerified,
                                       QWidget* parent)
    : QDialog(parent), verified_(alreadyVerified)
{
    setWindowTitle(QCoreApplication::translate("SafetyNumberDialog", "label.safetyNumberTitle"));
    setMinimumWidth(460);
    setModal(true);

    auto* layout = new QVBoxLayout(this);

    auto* intro = new QLabel(
        QCoreApplication::translate("SafetyNumberDialog", "label.safetyNumberIntro").arg(peerName), this);
    // Names the peer, in their own words: shown as text, never as markup.
    intro->setTextFormat(Qt::PlainText);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    layout->addSpacing(6);

    auto* number = new QTextEdit(this);
    number->setReadOnly(true);
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPixelSize(synapsys::theme::textSize(synapsys::theme::Text::Body));
    number->setFont(mono);

    // On the document, not setAlignment(): that applies only to the block the
    // cursor is in, so exactly one line came out centred.
    QTextOption centred = number->document()->defaultTextOption();
    centred.setAlignment(Qt::AlignCenter);
    number->document()->setDefaultTextOption(centred);

    number->setPlainText(wrapForReading(safetyNumber));

    // A scrollbar here would suggest there is more of the number out of sight.
    number->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    number->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    number->setFixedHeight(
        static_cast<int>(QFontMetricsF(number->font()).lineSpacing() * 4) + 24);
    layout->addWidget(number);

    layout->addSpacing(6);

    auto* status = new QLabel(this);
    status->setWordWrap(true);
    status->setText(alreadyVerified
        ? QCoreApplication::translate("SafetyNumberDialog", "label.safetyNumberIsVerified")
        : QCoreApplication::translate("SafetyNumberDialog", "label.safetyNumberNotVerified"));
    layout->addWidget(status);

    layout->addSpacing(8);

    auto* buttons = new QHBoxLayout();
    auto* toggle = new QPushButton(
        alreadyVerified
            ? QCoreApplication::translate("SafetyNumberDialog", "label.safetyNumberUnmark")
            : QCoreApplication::translate("SafetyNumberDialog", "label.safetyNumberMark"),
        this);
    auto* close = new QPushButton(
        QCoreApplication::translate("SafetyNumberDialog", "label.closeButton"), this);

    buttons->addWidget(toggle);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    connect(toggle, &QPushButton::clicked, this, [this, alreadyVerified] {
        verified_ = !alreadyVerified;
        accept();
    });

    // Rejected, so the caller leaves the stored state alone rather than
    // rewriting it with what it already was.
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
}
