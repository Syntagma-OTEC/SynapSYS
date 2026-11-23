/**
 * @file NewMessageDialog.h
 * @brief New message (17g-2b, board PlexusNewDM): a name here, name@server for a linked server, or a contact link.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/plexus/PlexusUi.h"
#include "src/ui/base/dialogs/PopupDialog.h"

#include <QStringList>

#include <functional>

class QLabel;
class QLineEdit;
class QPushButton;
class QWidget;
namespace synapsys::ui { class Chip; class PersonPicture; }

/**
 * @class NewMessageDialog
 * @brief An in-app pop-up with the To field, the linked servers, and what writing to someone there means.
 *
 * Nothing is asked from here: "Write to <name>" hands the address on. Whether a name exists on a linked server is
 * never shown (its server does not say, and a name not found opens the same pending conversation as one found).
 */
class NewMessageDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT
public:
    /**
     * @param homeName This server, as its saved entry names it ("Syntagma").
     * @param linkedAliases The linked servers that carry DMs, by their aliases here.
     * @param linkedKnown Whether the linked servers were fetched at all.
     */
    NewMessageDialog(const QString& homeName, const QStringList& linkedAliases, bool linkedKnown, QWidget* parent = nullptr);

    /** @return The To field, for the UI harness. */
    QLineEdit* toField() const { return to_; }

    /** @return The To field as read now. */
    synapsys::controller::plexusui::To reading() const { return reading_; }

    /**
     * @brief How a pasted contact link's server is checked here (17g-3b): the link's label when its server part names
     *        no server this one is on or links with (the board's "not linked" line, Write held), else empty.
     */
    void setLinkCheck(std::function<QString(const QString& link)> check) {
        linkCheck_ = std::move(check);
        refresh();
    }

    /** @return The "not linked" line, for the UI harness. */
    QLabel* errorLine() const { return error_; }

    /** @return "Write to <name>", for the UI harness. */
    QPushButton* writeButton() const { return write_; }

signals:
    /** @brief Write to someone on this server. */
    void writeLocal(const QString& name);

    /** @brief Write to name@alias on a linked server. */
    void writeRemote(const QString& name, const QString& alias);

    /** @brief A contact link was pasted: the 17b link path checks it. */
    void openLink(const QString& link);

private:
    /** @brief Reads the field again and shows what follows from it. */
    void refresh();

    /** @brief Writes, if what is typed allows it. */
    void write();

    /** @brief A linked server's chip was clicked: @alias put after the name. */
    void pickServer(const QString& alias);

    QString homeName_;
    QStringList linked_;
    bool linkedKnown_ = false;
    synapsys::controller::plexusui::To reading_;
    QString chipAlias_;   ///< The server last picked from a chip: "@alias" alone is no address yet.
    std::function<QString(const QString&)> linkCheck_;   ///< setLinkCheck(): a pasted link's label when its server is not known here.

    QLineEdit* to_ = nullptr;
    QList<synapsys::ui::Chip*> chips_;
    QWidget* identity_ = nullptr;
    synapsys::ui::PersonPicture* picture_ = nullptr;
    QLabel* address_ = nullptr;
    QLabel* identityNote_ = nullptr;
    QWidget* requestNote_ = nullptr;
    QLabel* requestText_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* write_ = nullptr;
};
