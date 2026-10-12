/**
 * @file ReflexPersonaDialog.h
 * @brief The name and picture a reflex posts under.
 * @author SashexSRB
 */
#pragma once

#include <QDialog>

class QLabel;
class QLineEdit;

/**
 * @class ReflexPersonaDialog
 * @brief Asks for the name a reflex posts under, and its picture or the standard one.
 *
 * Its posts always carry the REFLEX badge; the server refuses a name that
 * looks like a member's.
 */
class ReflexPersonaDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param name The name it has now.
     * @param picture Its picture as base64 PNG; empty for the standard one.
     */
    ReflexPersonaDialog(const QString& name, const QString& picture, QWidget* parent = nullptr);

    QString name() const;

    /** @return The picture as base64 PNG; empty for the standard one. */
    QString picture() const { return picture_; }

private:
    void choosePicture();
    void showPicture();

    QLineEdit* name_ = nullptr;
    QLabel* preview_ = nullptr;
    QString picture_;
};
