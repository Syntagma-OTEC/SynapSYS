/**
 * @file ShareContactDialog.h
 * @brief "Share your contact": one's contact link as text and as a QR code (board ShareContact, Phase 17b-1).
 * @author SashexSRB
 *
 * The link holds no secret: it pins this account's DM identity and the
 * server's, so whoever opens it starts a conversation verified from the first
 * message. Opened from the profile menu and from Settings › Privacy, as an
 * in-app pop-up (Overlay::open()).
 */

#pragma once

#include "src/ui/base/dialogs/PopupDialog.h"

#include <QString>

class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace synapsys::ui { class QrCodeView; }

/**
 * @class ShareContactDialog
 * @brief Shows a contact link, copies it, saves its code as a PNG.
 */
class ShareContactDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT
public:
    /**
     * @param link The link, from ContactLink::text().
     * @param parent Parent widget.
     */
    explicit ShareContactDialog(const QString& link, QWidget* parent = nullptr);

    /** @return The link shown. */
    const QString& link() const { return link_; }

protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void copyLink();
    void saveImage();
    void fitLinkHeight();

    QString link_;
    synapsys::ui::QrCodeView* code_ = nullptr;
    QPlainTextEdit* text_ = nullptr;
    QPushButton* copy_ = nullptr;
    QPushButton* save_ = nullptr;
    bool fitting_ = false;   ///< Inside fitLinkHeight(): its own resize is not measured again.
};
