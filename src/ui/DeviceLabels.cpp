#include "DeviceLabels.h"

#include "src/network/DeviceIdentity.h"

#include <QCoreApplication>

namespace synapsys::ui {

    QString platformLabel(const QString& platform) {
        auto tr = [](const char* key) { return QCoreApplication::translate("DeviceLabels", key); };

        if (platform == QLatin1String("linux"))   return tr("label.platformLinux");
        if (platform == QLatin1String("windows")) return tr("label.platformWindows");
        if (platform == QLatin1String("macos"))   return tr("label.platformMacos");
        return tr("label.platformOther");
    }

    QString deviceLabel(const QString& name, const QString& platform) {
        const QString cleaned = network::DeviceIdentity::cleanName(name);
        if (!cleaned.isEmpty()) return cleaned;

        // Nameless: by what it runs on, when that is known.
        if (platform == QLatin1String("linux") || platform == QLatin1String("windows") || platform == QLatin1String("macos"))
            return QCoreApplication::translate("DeviceLabels", "label.unnamedDevice").arg(platformLabel(platform));
        return QCoreApplication::translate("DeviceLabels", "label.unnamedDeviceOther");
    }

}
