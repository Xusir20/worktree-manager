#include "core/GitRunner.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>

namespace wt {

GitCommandResult GitRunner::run(
    const QString &workingDir,
    const QStringList &args,
    int timeoutMs,
    bool disableOptionalLocks
) {
    GitCommandResult result;
    QProcess proc;
    proc.setWorkingDirectory(workingDir);

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    if (disableOptionalLocks) {
        env.insert(QStringLiteral("GIT_OPTIONAL_LOCKS"), QStringLiteral("0"));
    }
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    proc.setProcessEnvironment(env);

    QStringList finalArgs;
    finalArgs << QStringLiteral("-c") << QStringLiteral("core.quotepath=false");
    finalArgs << args;

    proc.start(QStringLiteral("git"), finalArgs);
    if (!proc.waitForStarted(5000)) {
        result.stderrText = QStringLiteral("无法启动 git 进程，请确认系统已安装 git");
        return result;
    }

    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(2000);
        result.timedOut = true;
        return result;
    }

    result.exitCode = proc.exitCode();
    result.ok = (proc.exitStatus() == QProcess::NormalExit && result.exitCode == 0);
    result.stdoutText = QString::fromUtf8(proc.readAllStandardOutput());
    result.stderrText = QString::fromUtf8(proc.readAllStandardError());
    return result;
}

QString GitRunner::canonicalPath(const QString &path) {
    if (path.isEmpty()) {
        return {};
    }
    QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    if (!canonical.isEmpty()) {
        return canonical;
    }
    return QDir::cleanPath(info.absoluteFilePath());
}

} // namespace wt
