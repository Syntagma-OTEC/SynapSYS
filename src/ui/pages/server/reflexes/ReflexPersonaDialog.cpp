#include "ReflexPersonaDialog.h"

#include "ReflexUi.h"
#include "src/ui/components/dialogs/ImageCropDialog.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/media/AnimatedPicture.h"
#include "src/content/TextSanitize.h"

#include <QBuffer>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

namespace rx = synapsys::ui::reflexes;

ReflexPersonaDialog::ReflexPersonaDialog(const QString& name, const QString& picture, QWidget* parent)
    : QDialog(parent), picture_(picture) {
    setObjectName(QStringLiteral("reflexPersonaDialog"));
    setWindowTitle(rx::text("dialog.persona.title"));
    setMinimumWidth(420);

    auto* v = new QVBoxLayout(this);
    v->setSpacing(10);

    auto* what = new QLabel(rx::text("label.personaWhat"), this);
    what->setObjectName(QStringLiteral("memberNote"));
    what->setWordWrap(true);
    v->addWidget(what);

    // The picture beside the buttons that change it.
    auto* row = new QHBoxLayout;
    row->setSpacing(12);
    preview_ = new QLabel(this);
    preview_->setFixedSize(56, 56);
    row->addWidget(preview_);
    auto* choose = new QPushButton(rx::text("button.choosePicture"), this);
    choose->setProperty("class", "secondary");
    auto* standard = new QPushButton(rx::text("button.standardPicture"), this);
    standard->setProperty("class", "secondary");
    row->addWidget(choose);
    row->addWidget(standard);
    row->addStretch(1);
    v->addLayout(row);

    v->addWidget(new QLabel(rx::text("label.personaName"), this));
    name_ = new QLineEdit(name, this);
    name_->setMaxLength(rx::kMaxPersonaLength);
    v->addWidget(name_);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* cancel = new QPushButton(rx::text("button.cancel"), this);
    cancel->setProperty("class", "secondary");
    auto* done = new QPushButton(rx::text("button.done"), this);
    done->setProperty("class", "primary");
    buttons->addWidget(cancel);
    buttons->addWidget(done);
    v->addSpacing(6);
    v->addLayout(buttons);

    connect(choose, &QPushButton::clicked, this, &ReflexPersonaDialog::choosePicture);
    connect(standard, &QPushButton::clicked, this, [this] {
        picture_.clear();
        showPicture();
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(done, &QPushButton::clicked, this, &QDialog::accept);

    showPicture();
    name_->setFocus();
}

QString ReflexPersonaDialog::name() const {
    // One line, as the server keeps names; it checks the rest.
    return synapsys::text::displayName(name_->text(), rx::kMaxPersonaLength);
}

void ReflexPersonaDialog::showPicture() {
    preview_->setPixmap(rx::personaPixmap(picture_, 56, devicePixelRatioF()));
}

void ReflexPersonaDialog::choosePicture() {
    namespace AP = synapsys::utils::AnimatedPicture;
    const QString path = QFileDialog::getOpenFileName(this, rx::text("dialog.personaPicture.title"), QString(),
                                                      rx::text("label.imagesFilter"));
    if (path.isEmpty()) return;

    // Held to the size any picture is held to before anything reads it.
    QFile file(path);
    QPixmap chosen;
    if (!file.open(QIODevice::ReadOnly) || file.size() > AP::kMaxSourceBytes || !chosen.loadFromData(file.readAll())) {
        synapsys::ui::showNotice(this, QMessageBox::Warning, rx::text("label.pictureNotUsedTitle"), rx::text("label.pictureNotUsed"));
        return;
    }

    // Square, as every picture beside a name is; a still one, as the server keeps it.
    auto* crop = new ImageCropDialog(chosen);
    connect(crop, &QDialog::accepted, this, [this, crop] {
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        crop->croppedPixmap().save(&buffer, "PNG");
        picture_ = QString::fromLatin1(png.toBase64());
        showPicture();
    });
    synapsys::ui::Overlay::open(crop, this);
}
