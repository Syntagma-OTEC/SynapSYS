#include "ConfigController.h"
#include <QTextStream>
#include <QInputDialog>
#include <QDebug>
#include <QDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QDialogButtonBox>
#include <QIntValidator>

using nerv::controller::ConfigController;

ConfigController::ConfigController() {}

void ConfigController::initializeConfigFile(QWidget* parent) {
    QString configFilePath = QDir::currentPath() + "/connection.conf";
    QFile file(configFilePath);
    if (!file.exists()) {
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream out(&file);
            out << DEFAULT_IP << " " << DEFAULT_PORT << "\n";
            qDebug() << "connection.conf created successfully in" << configFilePath;
            file.close();
        } else {
            qWarning() << "Failed to create connection.conf in" << configFilePath;
            if (parent) {
                QMessageBox::warning(parent, "Config Error", "Failed to create connection.conf.");
            }
        }
    }
}

std::pair<QString, quint16> ConfigController::readConnection(QWidget* parent) {
    QString configFilePath = QDir::currentPath() + "/connection.conf";
    QFile file(configFilePath);
    QString serverIP = DEFAULT_IP;
    quint16 serverPort = DEFAULT_PORT;

    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream in(&file);
        QString line = in.readLine().trimmed();
        QStringList parts = line.split(' ', Qt::SkipEmptyParts);
        file.close();

        if (parts.size() == 2) {
            // Validate IP
            QHostAddress address(parts[0]);
            if (address.isNull() && parts[0] != "localhost") {
                qWarning() << "Invalid IP address in connection.conf:" << parts[0];
                if (parent) {
                    QMessageBox::warning(parent, "Config Error", QString("Invalid IP address in connection.conf. Using default: %1").arg(DEFAULT_IP));
                }
            } else {
                serverIP = parts[0];
            }

            // Validate port
            bool ok;
            quint16 port = parts[1].toUShort(&ok);
            if (!ok || port == 0) {
                qWarning() << "Invalid or zero port in connection.conf:" << parts[1];
                if (parent) {
                    QMessageBox::warning(parent, "Config Error", QString("Invalid or zero port in connection.conf. Using default: %1").arg(DEFAULT_PORT));
                }
            } else {
                serverPort = port;
            }
        } else {
            qWarning() << "Invalid format in connection.conf";
            if (parent) {
                QMessageBox::warning(parent, "Config Error", QString("Invalid format in connection.conf. Using defaults: %1 %2").arg(DEFAULT_IP).arg(DEFAULT_PORT));
            }
        }
    } else {
        qWarning() << "Failed to open connection.conf for reading";
        if (parent) {
            QMessageBox::warning(parent, "Config Error", QString("Failed to open connection.conf. Using defaults: %1 %2").arg(DEFAULT_IP).arg(DEFAULT_PORT));
        }
    }

    return {serverIP, serverPort};
}

void ConfigController::editConnection(QWidget* parent) {
    QDialog dialog(parent);
    dialog.setWindowTitle("Edit Connection");
    QFormLayout form(&dialog);
    dialog.setMinimumSize(300, 150);

    // IP Address input
    QLineEdit* ipEdit = new QLineEdit(&dialog);
    ipEdit->setPlaceholderText(DEFAULT_IP);
    form.addRow("Server IP:", ipEdit);

    // Port input
    QLineEdit* portEdit = new QLineEdit(&dialog);
    portEdit->setPlaceholderText(QString::number(DEFAULT_PORT));
    portEdit->setValidator(new QIntValidator(1, 65535, &dialog));
    form.addRow("Server Port:", portEdit);

    // Dialog buttons
    QDialogButtonBox buttonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, Qt::Horizontal, &dialog);
    form.addRow(&buttonBox);
    QObject::connect(&buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(&buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    // Show dialog
    if (dialog.exec() == QDialog::Accepted) {
        QString ip = ipEdit->text().trimmed();
        QString portStr = portEdit->text().trimmed();

        // Validate IP
        QHostAddress address(ip);
        if (ip.isEmpty() || (address.isNull() && ip != "localhost")) {
            QMessageBox::warning(parent, "Invalid Input", "Please enter a valid IP address or 'localhost'.");
            return;
        }

        // Validate port
        bool ok;
        quint16 port = portStr.toUShort(&ok);
        if (!ok || port == 0) {
            QMessageBox::warning(parent, "Invalid Input", "Please enter a valid port number (1–65535).");
            return;
        }

        // Save to file
        QString configFilePath = QDir::currentPath() + "/connection.conf";
        QFile file(configFilePath);
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream out(&file);
            out << ip << " " << port << "\n";
            file.close();
        } else {
            QMessageBox::warning(parent, "Error", "Failed to save connection settings.");
        }
    }
}
