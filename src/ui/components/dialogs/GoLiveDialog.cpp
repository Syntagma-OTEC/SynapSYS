#include "GoLiveDialog.h"

#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"

#include <QButtonGroup>
#include <QCameraDevice>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMediaDevices>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QVBoxLayout>
#include <QWindowCapture>

#include <algorithm>

using synapsys::voice::VideoSource;

namespace {
    /** @brief The longest title, as the server takes it. */
    constexpr int kMaxTitle = 64;

    /** @brief How large a screen's small picture is. */
    constexpr QSize kThumbnail{ 160, 90 };

    /** @brief Where an item's source is kept: a screen's index, or the window's place in the list. */
    constexpr int kIndexRole = Qt::UserRole + 1;

    QLabel* plain(const QString& words, const char* name, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QLatin1String(name));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    /** @return A section's label: small capitals, as the board has them. */
    QLabel* section(const QString& words, QWidget* parent) {
        QLabel* l = plain(words.toUpper(), "createChannelSection", parent);
        l->setWordWrap(false);
        QFont f = l->font();
        f.setLetterSpacing(QFont::PercentageSpacing, 104);
        l->setFont(f);
        return l;
    }

    /** @brief A note in the column at the right: its heading, then what it says. */
    void note(QVBoxLayout* column, const QString& heading, const QString& words, QWidget* parent) {
        column->addWidget(section(heading, parent));
        column->addWidget(plain(words, "createChannelWhere", parent));
        column->addSpacing(10);
    }
}

GoLiveDialog::GoLiveDialog(const QString& channelName, int videoCap, int liveNow, int maxStreams, Tab tab, QWidget* parent)
    : QDialog(parent), channelName_(channelName) {
    setObjectName(QStringLiteral("goLiveDialog"));
    setWindowTitle(tr("dialog.goLive.title"));
    setMinimumWidth(720);

    auto* columns = new QHBoxLayout(this);
    columns->setSpacing(24);
    auto* root = new QVBoxLayout;
    root->setSpacing(6);
    columns->addLayout(root, 1);

    // Heading: what this is, and where.
    root->addWidget(plain(windowTitle(), "createChannelTitle", this));
    root->addWidget(plain(tr("label.goLiveWhere").arg(channelName), "createChannelWhere", this));
    root->addSpacing(8);

    // Screens, windows, the camera.
    auto* tabRow = new QHBoxLayout;
    tabRow->setSpacing(2);
    tabs_ = new QButtonGroup(this);
    const QString tabNames[] = { tr("label.goLiveScreens"), tr("label.goLiveWindows"), tr("label.goLiveCamera") };
    for (int i = 0; i < 3; ++i) {
        auto* b = new QPushButton(tabNames[i], this);
        b->setCheckable(true);
        b->setProperty("class", "sidebarTab");
        tabs_->addButton(b, i);
        tabRow->addWidget(b);
    }
    tabRow->addStretch(1);
    root->addLayout(tabRow);

    sources_ = new QListWidget(this);
    sources_->setObjectName(QStringLiteral("goLiveSources"));
    sources_->setIconSize(kThumbnail);
    sources_->setMinimumHeight(200);
    sources_->setAccessibleName(tr("label.goLiveSource"));
    root->addWidget(sources_, 1);
    root->addSpacing(8);

    // Quality, never above the channel's.
    static const char* const capNames[] = { "label.goLiveCap720p30", "label.goLiveCap1080p30", "label.goLiveCap1080p60" };
    auto* qualityHead = new QHBoxLayout;
    qualityHead->addWidget(section(tr("label.goLiveQuality"), this));
    qualityHead->addWidget(plain(tr(capNames[std::clamp(videoCap, 0, 2)]), "createChannelWhere", this), 1);
    root->addLayout(qualityHead);
    auto* qualityRow = new QHBoxLayout;
    quality_ = new QButtonGroup(this);
    const QString qualityNames[] = { tr("label.goLive720p30"), tr("label.goLive1080p30"), tr("label.goLive1080p60") };
    for (int i = 0; i < 3; ++i) {
        auto* r = new QRadioButton(qualityNames[i], this);
        r->setEnabled(i <= videoCap);
        quality_->addButton(r, i);
        qualityRow->addWidget(r);
    }
    qualityRow->addStretch(1);
    quality_->button(std::min(1, std::clamp(videoCap, 0, 2)))->setChecked(true);
    root->addLayout(qualityRow);
    root->addSpacing(8);

    // The camera beside a screen.
    alsoCameraRow_ = new QWidget(this);
    alsoCameraRow_->setObjectName(QStringLiteral("goLiveToggleRow"));
    auto* cameraRow = new QHBoxLayout(alsoCameraRow_);
    cameraRow->setContentsMargins(0, 0, 0, 0);
    auto* cameraText = new QVBoxLayout;
    cameraText->setSpacing(2);
    cameraText->addWidget(plain(tr("label.goLiveAlsoCamera"), "voiceRoomPttTitle", alsoCameraRow_));
    cameraText->addWidget(plain(tr("label.goLiveAlsoCameraNote"), "createChannelWhere", alsoCameraRow_));
    cameraRow->addLayout(cameraText, 1);
    alsoCamera_ = new ToggleSwitch(alsoCameraRow_);
    alsoCamera_->setAccessibleName(tr("label.goLiveAlsoCamera"));
    alsoCamera_->setEnabled(!QMediaDevices::videoInputs().isEmpty());
    cameraRow->addWidget(alsoCamera_, 0, Qt::AlignVCenter);
    root->addWidget(alsoCameraRow_);
    root->addSpacing(8);

    // An optional title.
    auto* titleHead = new QHBoxLayout;
    titleHead->addWidget(section(tr("label.goLiveTitle"), this));
    titleHead->addWidget(plain(tr("label.goLiveOptional"), "createChannelWhere", this), 1);
    root->addLayout(titleHead);
    title_ = new QLineEdit(this);
    title_->setMaxLength(kMaxTitle);
    title_->setPlaceholderText(tr("placeholder.goLiveTitle"));
    root->addWidget(title_);
    root->addSpacing(12);

    // How many are live, then Cancel and Go live.
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(plain(tr("label.goLiveCount").arg(liveNow).arg(maxStreams).arg(channelName), "createChannelWhere", this), 1);
    auto* cancel = new QPushButton(tr("button.cancel"), this);
    cancel->setProperty("class", "secondary");
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(cancel);
    goLive_ = new QPushButton(tr("button.goLive"), this);
    goLive_->setProperty("class", "primary");
    goLive_->setDefault(true);
    connect(goLive_, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(goLive_);
    root->addLayout(buttons);

    // What to know, at the right.
    auto* notes = new QVBoxLayout;
    notes->setSpacing(4);
    note(notes, tr("label.goLiveNoteWaylandHead"), tr("label.goLiveNoteWayland"), this);
    note(notes, tr("label.goLiveNoteLiveHead"), tr("label.goLiveNoteLive"), this);
    note(notes, tr("label.goLiveNoteWhoHead"), tr("label.goLiveNoteWho").arg(channelName), this);
    notes->addStretch(1);
    auto* notesBox = new QWidget(this);
    notesBox->setObjectName(QStringLiteral("goLiveNotes"));
    notesBox->setFixedWidth(220);
    notesBox->setLayout(notes);
    columns->addWidget(notesBox);

    // A full channel takes nobody new.
    full_ = liveNow >= maxStreams;

    connect(tabs_, &QButtonGroup::idClicked, this, [this](int id) { showTab(Tab(id)); });
    connect(sources_, &QListWidget::currentRowChanged, this, &GoLiveDialog::refreshGoLive);
    tabs_->button(int(tab))->setChecked(true);
    showTab(tab);
}

void GoLiveDialog::showTab(Tab tab) {
    tab_ = tab;
    sources_->clear();
    setWindowTitle(tab == Tab::Camera ? tr("dialog.goLiveCamera.title") : tr("dialog.goLive.title"));
    alsoCameraRow_->setVisible(tab != Tab::Camera);

    switch (tab) {
        case Tab::Screens: {
            // A small picture of each, taken once, here and now.
            const QList<QScreen*> screens = QGuiApplication::screens();
            for (int i = 0; i < screens.size(); ++i) {
                QScreen* s = screens[i];
                const QSize px = s->size() * s->devicePixelRatio();
                const QPixmap shot = s->grabWindow(0).scaled(kThumbnail, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                auto* item = new QListWidgetItem(QIcon(shot), tr("label.goLiveScreenItem").arg(i + 1).arg(px.width()).arg(px.height()), sources_);
                item->setData(kIndexRole, i);
            }
            break;
        }
        case Tab::Windows: {
            // Empty on Wayland: the system's own picker opens on Go live instead.
            const QList<QCapturableWindow> windows = QWindowCapture::capturableWindows();
            for (int i = 0; i < windows.size(); ++i) {
                if (!windows[i].isValid() || windows[i].description().trimmed().isEmpty()) continue;
                auto* item = new QListWidgetItem(windows[i].description().simplified().left(120), sources_);
                item->setData(kIndexRole, i);
            }
            if (sources_->count() == 0) {
                auto* item = new QListWidgetItem(tr("label.goLiveSystemPicker"), sources_);
                item->setData(kIndexRole, -1);
            }
            break;
        }
        case Tab::Camera:
            for (const QCameraDevice& d : QMediaDevices::videoInputs()) {
                auto* item = new QListWidgetItem(d.description(), sources_);
                item->setData(Qt::UserRole, d.id());
            }
            break;
    }
    if (sources_->count() > 0) sources_->setCurrentRow(0);
    refreshGoLive();
}

void GoLiveDialog::refreshGoLive() {
    goLive_->setEnabled(!full_ && sources_->currentItem());
}

std::optional<VideoSource> GoLiveDialog::screenSource() const {
    const QListWidgetItem* item = sources_->currentItem();
    if (tab_ == Tab::Camera || !item) return std::nullopt;

    VideoSource s;
    if (tab_ == Tab::Screens) {
        s.kind = VideoSource::Kind::Screen;
        s.screen = item->data(kIndexRole).toInt();
        return s;
    }

    // A window as listed now; on Wayland the portal's picker chooses.
    s.kind = VideoSource::Kind::Window;
    const int index = item->data(kIndexRole).toInt();
    const QList<QCapturableWindow> windows = QWindowCapture::capturableWindows();
    if (index >= 0 && index < windows.size()) s.window = windows[index];
    return s;
}

std::optional<VideoSource> GoLiveDialog::cameraSource() const {
    VideoSource s;
    s.kind = VideoSource::Kind::Camera;
    if (tab_ == Tab::Camera) {
        const QListWidgetItem* item = sources_->currentItem();
        if (!item) return std::nullopt;
        s.camera = item->data(Qt::UserRole).toByteArray();
        return s;
    }
    if (alsoCamera_->isChecked()) return s;
    return std::nullopt;
}

int GoLiveDialog::level() const {
    return std::max(0, quality_->checkedId());
}

QString GoLiveDialog::title() const {
    return title_->text().simplified().left(kMaxTitle);
}
