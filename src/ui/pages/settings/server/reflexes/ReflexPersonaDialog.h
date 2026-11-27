/**
 * @file ReflexPersonaDialog.h
 * @brief The name and picture a reflex posts under.
 * @author SashexSRB
 */
#pragma once

#include <QDialog>

class QLabel;
class QLineEdit;

/** @brief Asks for the name a reflex posts under, and its picture or the standard one. */
class ReflexPersonaDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief @p picture: Its picture as base64 PNG; empty for the standard one. */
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
