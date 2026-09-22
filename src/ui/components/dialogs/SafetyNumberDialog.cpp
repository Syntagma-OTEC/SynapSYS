#include "SafetyNumberDialog.h"

#include <QCoreApplication>
#include <QFont>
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
    number->setPlainText(wrapForReading(safetyNumber));
    number->setFixedHeight(110);
    number->setAlignment(Qt::AlignCenter);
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
