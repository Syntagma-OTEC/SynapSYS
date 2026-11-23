/** @file PersonPicture.h @brief A person's round picture with their server's badge at its bottom right (none for someone here). */

#pragma once

#include <QString>
#include <QWidget>

class PersonPicture : public QWidget {
    Q_OBJECT
public:
    /** @brief A picture of side px with a badge of badge px, ringed in the palette role of what it sits on. */
    PersonPicture(int side, int badge, const QString& ringRole, QWidget* parent = nullptr);

    /** @brief Whose picture, their server's alias (empty for someone here) and their picture's hash. */
    void setPerson(const QString& name, const QString& server, const QString& pictureHash = QString());

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    int side_;
    int badge_;
    QString ringRole_;
    QString name_;
    QString server_;
    QString pictureHash_;
};
