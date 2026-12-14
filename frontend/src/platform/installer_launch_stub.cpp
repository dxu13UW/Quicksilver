#include "platform/installer_launch.h"

namespace qs::platform {

update::LaunchResult launchInstaller(const QString &, const QStringList &)
{
    update::LaunchResult result;
    result.error = QStringLiteral("installing updates is only supported on Windows");
    return result;
}

} // namespace qs::platform
