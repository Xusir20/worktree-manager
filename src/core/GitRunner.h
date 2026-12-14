#pragma once

#include <QString>
#include <QStringList>

namespace wt {

struct GitCommandResult {
    bool ok = false;
    int exitCode = -1;
    QString stdoutText;
    QString stderrText;
    bool timedOut = false;

    QString errorSummary() const {
        if (timedOut) {
            return QStringLiteral("Git 命令执行超时");
        }
        const QString err = stderrText.trimmed();
        if (!err.isEmpty()) {
            return err;
        }
        return stdoutText.trimmed();
    }
};

class GitRunner {
public:
    static GitCommandResult run(
        const QString &workingDir,
        const QStringList &args,
        int timeoutMs = 15000,
        bool disableOptionalLocks = true
    );

    static QString canonicalPath(const QString &path);
};

} // namespace wt
