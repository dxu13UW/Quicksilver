#pragma once
// Starts the downloaded update installer (0.5.0; PROTOCOL "Updates"), only
// from UpdateController::install(), i.e. only after the user clicked
// "Restart and update" and the file passed update::verifyInstaller.
//
// Windows: ShellExecuteExW ("open"), not CreateProcess/QProcess: the
// installer's manifest asks for administrator rights (Inno Setup
// PrivilegesRequired=admin), which CreateProcess refuses with
// ERROR_ELEVATION_REQUIRED; ShellExecuteEx shows the UAC prompt. If the user
// says no, it fails with ERROR_CANCELLED -> LaunchResult::cancelled.
// Elsewhere: a stub that never starts anything.

#include "core/updates.h"

namespace qs::platform {

update::LaunchResult launchInstaller(const QString &program, const QStringList &args);

} // namespace qs::platform
