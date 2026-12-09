/**
 * @file LicenseTexts.cpp
 * @brief Implementation of LicenseTexts.h.
 * @author SashexSRB
 */

#include "LicenseTexts.h"
#include "src/theme/Typography.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QFile>
#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace synapsys::ui::licenses {

namespace {

    QString text(const char* key) { return QCoreApplication::translate("UserSettingsPage", key); }

    QString path(const char* name) { return QStringLiteral("LICENSES/%1").arg(QLatin1String(name)); }
}

Component app() {
    return { QStringLiteral("SynapSYS Client"), text("label.appLicenseShort"), { QStringLiteral("LICENSE") } };
}

Component sounds() {
    return { text("label.soundsByCytoxic"), QStringLiteral("CC BY-NC-SA 4.0"), { path("CC-BY-NC-SA-4.0.txt") } };
}

QVector<Component> thirdParty() {
    QVector<Component> parts = {
        { QStringLiteral("Qt 6"), text("label.qtLicense"),
          { path("LGPL-3.0.txt"), path("GPL-3.0.txt"), path("Qt-third-party.txt") } },
        { text("label.componentFfmpeg"), text("label.ffmpegLicense"), { path("LGPL-2.1.txt") } },
        { QStringLiteral("libsodium"), text("label.sodiumLicense"), { path("libsodium-LICENSE.txt") } },
        { text("label.componentLivekit"), text("label.livekitLicense"), { path("LiveKit-LICENSE.txt") } },
        { QStringLiteral("Protocol Buffers"), text("label.bsd3License"), { path("protobuf-LICENSE.txt") } },
        { QStringLiteral("Abseil"), text("label.livekitLicense"), { path("Apache-2.0.txt") } },
        { QStringLiteral("spdlog, {fmt}"), text("label.mitLicense"), { path("spdlog-LICENSE.txt"), path("fmt-LICENSE.txt") } },
        { text("label.componentWebrtc"), text("label.webrtcLicense"), { path("WebRTC-LICENSE.txt") } },
        { text("label.componentMesa"), text("label.mitLicense"), { path("Mesa-LICENSE.txt"), path("Apache-2.0.txt") } },
        { text("label.componentMicrosoft"), text("label.microsoftLicense"), { path("Microsoft-redistributables.txt") } },
        { text("label.componentPipewire"), text("label.mitLicense"), { path("PipeWire-COPYING.txt") } },
        { QStringLiteral("MicroTeX"), text("label.mitLicense"), { path("MicroTeX-LICENSE.txt") } },
        { QStringLiteral("QR Code generator (Nayuki)"), text("label.mitLicense"), { path("qrcodegen-LICENSE.txt") } },
        { QStringLiteral("Latin Modern Math"), text("label.gustLicense"),
          { path("GUST-FONT-LICENSE.txt"), path("LatinModernMath-NOTICE.txt"), path("LPPL-1.3c.txt") } },
        { QStringLiteral("IBM Plex Sans, IBM Plex Mono"), text("label.plexLicense"), { path("OFL-IBM-Plex.txt") } },
        { text("label.componentUnicode"), text("label.unicodeLicense"), { path("Unicode-3.0.txt") } },
    };

    const QString crates = QStringLiteral("livekit-ffi/CRATES.txt");
    if (QFile::exists(QStringLiteral(":/licenses/") + crates))
        parts.insert(4, { text("label.componentCrates"), text("label.cratesLicense"), { crates } });
    return parts;
}
}

namespace synapsys::ui {

namespace {

    QString text(const char* key) { return QCoreApplication::translate("LicenseTextsDialog", key); }

    /** @brief A text that asks for room to read in; the pop-up fits it to the window, down to its minimum. */
    class LicenseText : public QPlainTextEdit {
    public:
        using QPlainTextEdit::QPlainTextEdit;
        QSize sizeHint() const override { return { 640, 420 }; }
    };
}

LicenseTextsDialog::LicenseTextsDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("licenseTextsDialog"));
    setWindowTitle(text("dialog.licenseTexts.title"));
    setMinimumWidth(480);

    components_ = { licenses::app(), licenses::sounds() };
    components_ += licenses::thirdParty();

    auto* v = new QVBoxLayout(this);
    v->setSpacing(10);

    pick_ = new QComboBox(this);
    pick_->setAccessibleName(text("label.licenseComponent"));
    for (const licenses::Component& c : components_)
        pick_->addItem(QStringLiteral("%1 · %2").arg(c.name, c.license));
    v->addWidget(pick_);

    // The texts as written: monospace, wrapped to the width, never markup.
    text_ = new LicenseText(this);
    text_->setObjectName(QStringLiteral("licenseText"));
    text_->setReadOnly(true);
    text_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    text_->setFont(synapsys::theme::monospaceFont(synapsys::theme::Text::Meta));
    text_->setMinimumHeight(160);
    v->addWidget(text_, 1);

    auto* foot = new QHBoxLayout;
    foot->addStretch(1);
    auto* close = new QPushButton(text("button.close"), this);
    close->setProperty("class", "secondary");
    close->setCursor(Qt::PointingHandCursor);
    foot->addWidget(close);
    v->addLayout(foot);

    connect(pick_, &QComboBox::currentIndexChanged, this, &LicenseTextsDialog::showComponent);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    showComponent(0);
}

void LicenseTextsDialog::showComponent(int index) {
    if (index < 0 || index >= components_.size()) return;

    // A component with several texts shows them one after the other, each under its file's name.
    const QStringList& files = components_.at(index).files;
    QStringList parts;
    for (const QString& file : files) {
        QFile f(QStringLiteral(":/licenses/") + file);
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QString body = QString::fromUtf8(f.readAll());
        parts << (files.size() > 1 ? QStringLiteral("── %1 ──\n\n%2").arg(file.section(QLatin1Char('/'), -1), body) : body);
    }
    text_->setPlainText(parts.join(QStringLiteral("\n\n")));
    text_->moveCursor(QTextCursor::Start);
}
}
