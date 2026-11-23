/**
 * @file CreateChannelDialog.h
 * @brief Asks what kind of channel to make, and what to call it.
 * @author SashexSRB
 *
 * One card per kind that can be made, with what it is for; the kind is kept
 * for good once the channel is made. Under the name, when offered, the
 * Private switch and who may still see it, as Channels settings has them.
 */

#pragma once

#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/ui/pages/settings/server/SubjectPicker.h"

#include <QDialog>
#include <QVector>

#include <functional>

class QGridLayout;
class QButtonGroup;
class QLineEdit;
class QPushButton;
class QVBoxLayout;
class PrivateAccessBox;

/**
 * @class CreateChannelDialog
 * @brief Picks a new channel's kind and name.
 */
class CreateChannelDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param categoryName The category it will be in, to say so.
     * @param parent Parent widget.
     */
    explicit CreateChannelDialog(const QString& categoryName, QWidget* parent = nullptr);

    /** @return The kind picked. */
    synapsys::model::ChannelType type() const;

    /** @return The name given, trimmed. */
    QString name() const;

    /**
     * @brief Offers a kind no more, saying why, as when the server already has the one it may.
     * @param type The kind.
     * @param why Shown on the card.
     */
    void setTypeUnavailable(synapsys::model::ChannelType type, const QString& why);

    /**
     * @brief Offers the Private switch under the name.
     * @param allowed Whether it may be used: Manage Permissions. Otherwise it is greyed and says why.
     * @param roles The roles that may be let in, highest first.
     * @param members The members that may be let in, in the order to offer them.
     * @param keepsSight Given who is let in, whether this account would still see it; asked before it is made.
     */
    void offerPrivate(bool allowed, const QVector<SubjectPicker::Candidate>& roles,
                      const QVector<SubjectPicker::Candidate>& members,
                      std::function<bool(const QVector<synapsys::model::Overwrite>&)> keepsSight);

    /** @return Whether it is to be made private. */
    bool isPrivate() const { return private_; }

    /** @return Who may still see it when private, @everyone aside. */
    QVector<synapsys::model::Overwrite> access() const { return access_; }

public slots:
    /** @brief Made, after asking when this account would not see a private one. */
    void accept() override;

protected:
    /** @brief As many columns of kinds as the width holds, three at most. */
    void resizeEvent(QResizeEvent* event) override;

private:
    /** @brief Lays the kinds out again in @p columns columns. */
    void placeTypes(int columns);

    /** @brief Shows the private box again for what is picked. */
    void refreshPrivate();

    /** @brief Offers the roles and members not let in yet, under @p anchor. */
    void openPicker(const QRect& anchor);

    QGridLayout* typeGrid_ = nullptr;
    QVector<QWidget*> typeCards_;
    int typeColumns_ = 3;

    QButtonGroup* types_ = nullptr;
    QLineEdit* name_ = nullptr;
    QPushButton* create_ = nullptr;

    QVBoxLayout* root_ = nullptr;
    PrivateAccessBox* privateBox_ = nullptr;
    SubjectPicker* picker_ = nullptr;
    bool privateOffered_ = false;
    bool privateAllowed_ = false;
    bool private_ = false;
    QVector<synapsys::model::Overwrite> access_;
    QVector<SubjectPicker::Candidate> roles_;
    QVector<SubjectPicker::Candidate> members_;
    std::function<bool(const QVector<synapsys::model::Overwrite>&)> keepsSight_;
    bool confirmed_ = false;
};
