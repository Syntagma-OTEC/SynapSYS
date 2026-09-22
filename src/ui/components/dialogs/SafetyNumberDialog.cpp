#include "SafetyNumberDialog.h"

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
    /**
     * @brief Breaks the fingerprint into rows so it can be read aloud.
     *
     * Sixteen colon-separated groups on one line is a wall of hex that people
     * lose their place in halfway through, which is exactly when they give up
     * and click the button anyway.
     */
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
    intro->setWordWrap(true);
    layout->addWidget(intro);

    layout->addSpacing(6);

    auto* number = new QTextEdit(this);
    number->setReadOnly(true);
    number->setFont(QFont("monospace", 12));

    // On the document, not via setAlignment(): that applies only to the block
    // the cursor happens to be in, which after setPlainText is the first one -
    // so exactly one line came out centred and the rest did not.
    QTextOption centred = number->document()->defaultTextOption();
    centred.setAlignment(Qt::AlignCenter);
    number->document()->setDefaultTextOption(centred);

    number->setPlainText(wrapForReading(safetyNumber));

    // Four lines, and nothing to scroll to - a scrollbar here only suggests
    // there is more of the number out of sight, which would be alarming in a
    // dialog whose whole job is "compare these digits".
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
