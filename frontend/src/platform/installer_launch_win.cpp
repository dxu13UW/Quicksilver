#include "platform/installer_launch.h"

#include <QDir>
#include <QFileInfo>

#include <windows.h>
#include <shellapi.h>

namespace qs::platform {

update::LaunchResult launchInstaller(const QString &program, const QStringList &args)
{
    update::LaunchResult result;
    const std::wstring file = QDir::toNativeSeparators(program).toStdWString();
    const std::wstring params = args.join(QLatin1Char(' ')).toStdWString(); // fixed switches, no quoting needed
    const std::wstring dir = QDir::toNativeSeparators(QFileInfo(program).absolutePath()).toStdWString();
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = L"open";
    info.lpFile = file.c_str();
    info.lpParameters = params.c_str();
    info.lpDirectory = dir.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&info)) {
        result.started = true;
        return result;
    }
    const DWORD code = GetLastError();
    if (code == ERROR_CANCELLED) {
        result.cancelled = true;
        return result;
    }
    result.error = QStringLiteral("Windows error %1").arg(code);
    return result;
}

} // namespace qs::platform
