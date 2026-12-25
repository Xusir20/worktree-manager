#include "core/IdeLauncher.h"

#include "core/GitRunner.h"

#include <QDir>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSet>
#include <QThread>
#include <QtConcurrent>

namespace wt {

namespace {

struct KnownIdeSpec {
    const char *id;
    const char *displayName;
    QStringList appBundleNames;
};

QList<KnownIdeSpec> knownIdeSpecs() {
    return {
        {"pycharm", "PyCharm", {QStringLiteral("PyCharm.app"), QStringLiteral("PyCharm CE.app"), QStringLiteral("PyCharm Professional Edition.app")}},
        {"idea", "IntelliJ IDEA", {QStringLiteral("IntelliJ IDEA.app"), QStringLiteral("IntelliJ IDEA CE.app"), QStringLiteral("IntelliJ IDEA Ultimate.app")}},
        {"zed", "Zed", {QStringLiteral("Zed.app")}},
        {"vscode", "VS Code", {QStringLiteral("Visual Studio Code.app"), QStringLiteral("Visual Studio Code - Insiders.app")}},
        {"kiro", "Kiro", {QStringLiteral("Kiro.app")}},
        {"cursor", "Cursor", {QStringLiteral("Cursor.app")}},
        {"webstorm", "WebStorm", {QStringLiteral("WebStorm.app")}},
        {"goland", "GoLand", {QStringLiteral("GoLand.app")}},
        {"clion", "CLion", {QStringLiteral("CLion.app")}},
        {"qtcreator", "Qt Creator", {QStringLiteral("Qt Creator.app")}},
        {"xcode", "Xcode", {QStringLiteral("Xcode.app")}},
        {"opencode", "OpenCode", {QStringLiteral("OpenCode.app")}},
        {"openidea", "OpenIDEA", {QStringLiteral("OpenIDEA.app")}},
        {"zcode", "ZCode", {QStringLiteral("ZCode.app")}},
        {"orca", "Orca", {QStringLiteral("Orca.app")}},
        {"orca-agent", "Orca Agent", {QStringLiteral("Orca.app")}}
    };
}

QStringList applicationSearchDirs() {
    return {
        QStringLiteral("/Applications"),
        QDir::homePath() + QStringLiteral("/Applications"),
        QDir::homePath() + QStringLiteral("/Applications/JetBrains Toolbox")
    };
}

QString findBundleInDirs(const QStringList &bundleNames) {
    for (const QString &dirPath : applicationSearchDirs()) {
        QDir dir(dirPath);
        if (!dir.exists()) {
            continue;
        }
        for (const QString &bundle : bundleNames) {
            const QString candidate = dir.filePath(bundle);
            if (QFileInfo::exists(candidate)) {
                return candidate;
            }
        }
    }
    return {};
}

bool hasAnyFile(const QString &dirPath, const QStringList &names) {
    QDir dir(dirPath);
    for (const QString &name : names) {
        if (dir.exists(name)) {
            return true;
        }
    }
    return false;
}

bool hasFileWithSuffix(const QString &dirPath, const QString &suffix) {
    QDir dir(dirPath);
    const QStringList matches = dir.entryList({QStringLiteral("*") + suffix}, QDir::Files);
    return !matches.isEmpty();
}

QString normalizeComparablePath(const QString &path) {
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    if (QFileInfo::exists(trimmed)) {
        return GitRunner::canonicalPath(trimmed);
    }
    return QDir::cleanPath(trimmed);
}

struct OrcaCliResult {
    bool ok = false;
    int exitCode = -1;
    bool timedOut = false;
    QByteArray stdoutBytes;
    QString stderrText;
    QJsonObject json;
};

OrcaCliResult runOrcaCli(const QString &cliPath, const QStringList &args, int timeoutMs = 15000) {
    OrcaCliResult res;
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString currentPath = env.value(QStringLiteral("PATH"));
    QStringList pathParts = currentPath.split(QLatin1Char(':'), Qt::SkipEmptyParts);
    for (const QString &extra : {QStringLiteral("/opt/homebrew/bin"), QStringLiteral("/usr/local/bin")}) {
        if (!pathParts.contains(extra)) {
            pathParts.append(extra);
        }
    }
    env.insert(QStringLiteral("PATH"), pathParts.join(QLatin1Char(':')));
    proc.setProcessEnvironment(env);

    proc.start(cliPath, args);
    if (!proc.waitForStarted(5000)) {
        res.stderrText = QStringLiteral("无法启动 Orca CLI: ") + proc.errorString();
        return res;
    }

    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(1000);
        res.timedOut = true;
        res.stderrText = QStringLiteral("Orca CLI 命令执行超时");
        return res;
    }

    res.exitCode = proc.exitCode();
    res.stdoutBytes = proc.readAllStandardOutput();
    res.stderrText = QString::fromUtf8(proc.readAllStandardError());

    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(res.stdoutBytes, &parseErr);
    if (parseErr.error == QJsonParseError::NoError && doc.isObject()) {
        res.json = doc.object();
    }

    const bool jsonExplicitlyFailed = res.json.contains(QStringLiteral("ok"))
        && res.json.value(QStringLiteral("ok")).isBool()
        && !res.json.value(QStringLiteral("ok")).toBool();
    res.ok = (proc.exitStatus() == QProcess::NormalExit && res.exitCode == 0 && !jsonExplicitlyFailed);
    return res;
}

void focusOrcaMainWindow(const QString &cliPath, const QString &appPath) {
    const OrcaCliResult focusRes = runOrcaCli(
        cliPath,
        {QStringLiteral("window"), QStringLiteral("focus"), QStringLiteral("main"), QStringLiteral("--json")},
        8000
    );
    if (!focusRes.ok && !appPath.isEmpty()) {
        QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-a"), appPath});
    }
}

bool ensureOrcaAgentChat(
    const QString &cliPath,
    const QString &appPath,
    const QString &worktreeSelector,
    IdeOpenResult &out
) {
    // 1. 若该工作区已存在打开的 Agent Chat 对话，直接聚焦，避免重复新建
    const OrcaCliResult agentListRes = runOrcaCli(
        cliPath,
        {QStringLiteral("agent"), QStringLiteral("list"), QStringLiteral("--worktree"),
         worktreeSelector, QStringLiteral("--json")},
        10000
    );
    if (agentListRes.ok && IdeLauncher::hasOpenOrcaAgentChatInListJson(agentListRes.stdoutBytes)) {
        focusOrcaMainWindow(cliPath, appPath);
        out.ok = true;
        out.message = QStringLiteral("已在 Orca 中聚焦已有 Agent 对话区");
        return true;
    }

    // 2. 获取 Orca 当前默认 Agent
    OrcaCliResult installedRes = runOrcaCli(
        cliPath,
        {QStringLiteral("agent"), QStringLiteral("installed"), QStringLiteral("--worktree"),
         worktreeSelector, QStringLiteral("--json")},
        10000
    );
    if (!installedRes.ok) {
        installedRes = runOrcaCli(
            cliPath,
            {QStringLiteral("agent"), QStringLiteral("installed"), QStringLiteral("--json")},
            10000
        );
    }

    QString agentDisplayName;
    const QString agentId = installedRes.ok
        ? IdeLauncher::pickDefaultOrcaAgentId(installedRes.stdoutBytes, &agentDisplayName)
        : QString();
    if (agentId.isEmpty()) {
        out.errorMessage = QStringLiteral("未在 Orca 中检测到可用的 Agent，请先在 Orca 中配置至少一个 Agent");
        return false;
    }

    // 3. 在目标工作区拉起并聚焦 Chat 对话区
    const OrcaCliResult launchRes = runOrcaCli(
        cliPath,
        {QStringLiteral("agent"), QStringLiteral("launch"), QStringLiteral("--agent"), agentId,
         QStringLiteral("--worktree"), worktreeSelector, QStringLiteral("--surface"), QStringLiteral("chat"),
         QStringLiteral("--focus"), QStringLiteral("--json")},
        20000
    );
    if (!launchRes.ok) {
        const QString detail = IdeLauncher::extractOrcaErrorMessage(launchRes.stdoutBytes, launchRes.stderrText);
        out.errorMessage = QStringLiteral("在 Orca 中启动 %1 对话区失败").arg(agentDisplayName.isEmpty() ? agentId : agentDisplayName)
            + (detail.isEmpty() ? QString() : QStringLiteral(": ") + detail);
        return false;
    }

    focusOrcaMainWindow(cliPath, appPath);
    out.ok = true;
    out.message = QStringLiteral("已在 Orca 中打开 %1 对话区").arg(agentDisplayName.isEmpty() ? agentId : agentDisplayName);
    return true;
}

IdeOpenResult openInOrca(
    const IdeInfo &ide,
    const QString &dirPath,
    const IdeOpenOptions &options,
    bool launchAgentChat
) {
    IdeOpenResult out;
    const QString cliPath = IdeLauncher::findOrcaCliPath(ide.appPath);
    if (cliPath.isEmpty()) {
        out.errorMessage = QStringLiteral("未找到 Orca CLI 可执行文件，请确认 Orca.app 安装完整");
        return out;
    }

    const QString canonicalDir = GitRunner::canonicalPath(dirPath);

    // 1. 确保 Orca 桌面应用与运行时已就绪
    const OrcaCliResult statusRes = runOrcaCli(cliPath, {QStringLiteral("status"), QStringLiteral("--json")}, 8000);
    const QJsonObject statusResult = statusRes.json.value(QStringLiteral("result")).toObject();
    const bool appRunning = statusResult.value(QStringLiteral("app")).toObject().value(QStringLiteral("running")).toBool(false);
    const bool runtimeReachable = statusResult.value(QStringLiteral("runtime")).toObject().value(QStringLiteral("reachable")).toBool(false);
    if (!statusRes.ok || !appRunning || !runtimeReachable) {
        const OrcaCliResult openRes = runOrcaCli(cliPath, {QStringLiteral("open"), QStringLiteral("--json")}, 25000);
        if (!openRes.ok) {
            const QString detail = IdeLauncher::extractOrcaErrorMessage(openRes.stdoutBytes, openRes.stderrText);
            out.errorMessage = QStringLiteral("启动 Orca 失败") + (detail.isEmpty() ? QString() : QStringLiteral(": ") + detail);
            return out;
        }
    }

    // 2. 识别目标类型（Git Worktree 或 多仓库工作空间文件夹）
    const OrcaTargetKind targetKind = IdeLauncher::resolveOrcaTargetKind(canonicalDir, options);
    const bool isGitTarget = (targetKind == OrcaTargetKind::GitWorktree);
    const QString repoTargetPath = isGitTarget
        ? IdeLauncher::resolveGitMainRepoRoot(canonicalDir, options.repoPath)
        : canonicalDir;
    const QString kindArg = isGitTarget ? QStringLiteral("git") : QStringLiteral("folder");

    // 3. 检查是否已在 Orca 注册，未注册则自动导入
    const OrcaCliResult repoListRes = runOrcaCli(
        cliPath,
        {QStringLiteral("repo"), QStringLiteral("list"), QStringLiteral("--json")},
        10000
    );
    const bool alreadyRegistered = repoListRes.ok
        && IdeLauncher::isPathRegisteredInOrcaRepoListJson(repoListRes.stdoutBytes, repoTargetPath);

    if (!alreadyRegistered) {
        const OrcaCliResult addRes = runOrcaCli(
            cliPath,
            {QStringLiteral("repo"), QStringLiteral("add"), QStringLiteral("--path"), repoTargetPath,
             QStringLiteral("--kind"), kindArg, QStringLiteral("--json")},
            15000
        );
        if (!addRes.ok) {
            const QString detail = IdeLauncher::extractOrcaErrorMessage(addRes.stdoutBytes, addRes.stderrText);
            out.errorMessage = QStringLiteral("向 Orca 导入项目失败") + (detail.isEmpty() ? QString() : QStringLiteral(": ") + detail);
            return out;
        }
    }

    // 尝试取消侧栏隐藏（若未隐藏则静默忽略）
    runOrcaCli(
        cliPath,
        {QStringLiteral("repo"), QStringLiteral("unhide"), QStringLiteral("--repo"),
         QStringLiteral("path:") + repoTargetPath, QStringLiteral("--json")},
        8000
    );

    if (!isGitTarget) {
        if (launchAgentChat) {
            QString folderSelector = QStringLiteral("path:") + canonicalDir;
            const OrcaCliResult wtListRes = runOrcaCli(
                cliPath,
                {QStringLiteral("worktree"), QStringLiteral("list"), QStringLiteral("--json")},
                10000
            );
            if (wtListRes.ok) {
                const QString wtId = IdeLauncher::findOrcaWorktreeIdInListJson(wtListRes.stdoutBytes, canonicalDir);
                if (!wtId.isEmpty()) {
                    folderSelector = QStringLiteral("id:") + wtId;
                }
            }
            IdeOpenResult chatRes;
            if (ensureOrcaAgentChat(cliPath, ide.appPath, folderSelector, chatRes)) {
                return chatRes;
            }
            focusOrcaMainWindow(cliPath, ide.appPath);
            const QString folderName = QFileInfo(canonicalDir).fileName();
            out.ok = true;
            out.message = QStringLiteral("已聚焦 Orca 主窗口，请在左侧栏点击「%1」进入 Agent 对话区").arg(folderName);
            return out;
        }

        focusOrcaMainWindow(cliPath, ide.appPath);
        const QString folderName = QFileInfo(canonicalDir).fileName();
        out.ok = true;
        out.message = alreadyRegistered
            ? QStringLiteral("已聚焦 Orca 主窗口，请在左侧栏点击「%1」进入工作空间").arg(folderName)
            : QStringLiteral("已导入「%1」到 Orca 并聚焦主窗口，请在左侧栏点击进入").arg(folderName);
        return out;
    }

    // 对 Git 仓库开启外部 Worktree 可见性，确保 WorktreeManager 创建的 Worktree 在 Orca 中可见
    runOrcaCli(
        cliPath,
        {QStringLiteral("repo"), QStringLiteral("set"), QStringLiteral("--repo"),
         QStringLiteral("path:") + repoTargetPath, QStringLiteral("--external-worktree-visibility"),
         QStringLiteral("show"), QStringLiteral("--json")},
        10000
    );

    // 4. 激活目标 Worktree（刚导入仓库时等待 Orca 索引同步，最多重试 3 次）
    QString lastActivateErr;
    QString activeWorktreeSelector = QStringLiteral("path:") + canonicalDir;
    bool activated = false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        const OrcaCliResult actRes = runOrcaCli(
            cliPath,
            {QStringLiteral("worktree"), QStringLiteral("activate"), QStringLiteral("--worktree"),
             QStringLiteral("path:") + canonicalDir, QStringLiteral("--json")},
            15000
        );
        if (actRes.ok) {
            activeWorktreeSelector = QStringLiteral("path:") + canonicalDir;
            activated = true;
            break;
        }
        lastActivateErr = IdeLauncher::extractOrcaErrorMessage(actRes.stdoutBytes, actRes.stderrText);

        // 尝试按 worktree list 返回的精确 id 激活
        const OrcaCliResult wtListRes = runOrcaCli(
            cliPath,
            {QStringLiteral("worktree"), QStringLiteral("list"), QStringLiteral("--repo"),
             QStringLiteral("path:") + repoTargetPath, QStringLiteral("--json")},
            10000
        );
        if (wtListRes.ok) {
            const QString wtId = IdeLauncher::findOrcaWorktreeIdInListJson(wtListRes.stdoutBytes, canonicalDir);
            if (!wtId.isEmpty()) {
                const QString idSelector = QStringLiteral("id:") + wtId;
                const OrcaCliResult actByIdRes = runOrcaCli(
                    cliPath,
                    {QStringLiteral("worktree"), QStringLiteral("activate"), QStringLiteral("--worktree"),
                     idSelector, QStringLiteral("--json")},
                    15000
                );
                if (actByIdRes.ok) {
                    activeWorktreeSelector = idSelector;
                    activated = true;
                    break;
                }
                lastActivateErr = IdeLauncher::extractOrcaErrorMessage(actByIdRes.stdoutBytes, actByIdRes.stderrText);
            }
        }

        if (attempt < 2) {
            QThread::msleep(400);
        }
    }

    if (!activated) {
        out.errorMessage = QStringLiteral("在 Orca 中激活工作树失败")
            + (lastActivateErr.isEmpty() ? QString() : QStringLiteral(": ") + lastActivateErr);
        return out;
    }

    if (launchAgentChat) {
        ensureOrcaAgentChat(cliPath, ide.appPath, activeWorktreeSelector, out);
        return out;
    }

    focusOrcaMainWindow(cliPath, ide.appPath);
    out.ok = true;
    out.message = QStringLiteral("已在 Orca 中打开并聚焦工作树");
    return out;
}

} // namespace

QList<IdeInfo> IdeLauncher::detectInstalledIdes() {
    QList<IdeInfo> found;
    QSet<QString> seenIds;
    QFileIconProvider iconProvider;

    for (const auto &spec : knownIdeSpecs()) {
        const QString id = QString::fromUtf8(spec.id);
        if (seenIds.contains(id)) {
            continue;
        }
        const QString appPath = findBundleInDirs(spec.appBundleNames);
        if (!appPath.isEmpty()) {
            IdeInfo info;
            info.id = id;
            info.name = QString::fromUtf8(spec.displayName);
            info.appPath = appPath;
            info.icon = iconProvider.icon(QFileInfo(appPath));
            found.append(info);
            seenIds.insert(id);
        }
    }
    return found;
}

QString IdeLauncher::inferIdeForRepo(const QString &repoPath, const QList<IdeInfo> &installedIdes) {
    auto pickFirstInstalled = [&](const QStringList &preferredIds) -> QString {
        for (const QString &id : preferredIds) {
            if (findIdeById(installedIdes, id) != nullptr) {
                return id;
            }
        }
        return installedIdes.isEmpty() ? QString() : installedIdes.first().id;
    };

    if (hasAnyFile(repoPath, {QStringLiteral("pyproject.toml"), QStringLiteral("requirements.txt"),
                              QStringLiteral("setup.py"), QStringLiteral("Pipfile"), QStringLiteral("uv.lock")})) {
        return pickFirstInstalled({QStringLiteral("pycharm"), QStringLiteral("vscode"), QStringLiteral("zed"), QStringLiteral("kiro")});
    }

    if (hasAnyFile(repoPath, {QStringLiteral("pom.xml"), QStringLiteral("build.gradle"), QStringLiteral("build.gradle.kts")})) {
        return pickFirstInstalled({QStringLiteral("idea"), QStringLiteral("vscode"), QStringLiteral("zed")});
    }

    if (hasAnyFile(repoPath, {QStringLiteral("CMakeLists.txt")}) || hasFileWithSuffix(repoPath, QStringLiteral(".pro"))) {
        return pickFirstInstalled({QStringLiteral("clion"), QStringLiteral("qtcreator"), QStringLiteral("zed"), QStringLiteral("vscode")});
    }

    if (hasAnyFile(repoPath, {QStringLiteral("go.mod")})) {
        return pickFirstInstalled({QStringLiteral("goland"), QStringLiteral("zed"), QStringLiteral("vscode")});
    }

    if (hasAnyFile(repoPath, {QStringLiteral("package.json"), QStringLiteral("pnpm-lock.yaml"), QStringLiteral("tsconfig.json")})) {
        return pickFirstInstalled({QStringLiteral("webstorm"), QStringLiteral("vscode"), QStringLiteral("kiro"), QStringLiteral("zed"), QStringLiteral("cursor")});
    }

    return pickFirstInstalled({QStringLiteral("vscode"), QStringLiteral("zed"), QStringLiteral("kiro"), QStringLiteral("pycharm"), QStringLiteral("idea")});
}

const IdeInfo *IdeLauncher::findIdeById(const QList<IdeInfo> &ides, const QString &ideId) {
    for (const auto &ide : ides) {
        if (ide.id == ideId) {
            return &ide;
        }
    }
    return nullptr;
}

bool IdeLauncher::requiresAsyncOpen(const IdeInfo &ide) {
    return ide.id == QStringLiteral("orca") || ide.id == QStringLiteral("orca-agent");
}

QString IdeLauncher::findOrcaCliPath(const QString &appPath) {
    QStringList candidates;
    if (!appPath.trimmed().isEmpty()) {
        candidates.append(QDir(appPath).filePath(QStringLiteral("Contents/Resources/bin/orca")));
    }
    candidates.append(QStringLiteral("/Applications/Orca.app/Contents/Resources/bin/orca"));
    candidates.append(QDir::homePath() + QStringLiteral("/Applications/Orca.app/Contents/Resources/bin/orca"));
    candidates.append(QDir::homePath() + QStringLiteral("/.local/bin/orca"));
    candidates.append(QStringLiteral("/opt/homebrew/bin/orca"));
    candidates.append(QStringLiteral("/usr/local/bin/orca"));

    for (const QString &candidate : candidates) {
        const QFileInfo fi(candidate);
        if (fi.exists() && fi.isExecutable()) {
            return candidate;
        }
    }
    return {};
}

OrcaTargetKind IdeLauncher::resolveOrcaTargetKind(const QString &dirPath, const IdeOpenOptions &options) {
    if (options.isWorkspaceFolder) {
        return OrcaTargetKind::FolderWorkspace;
    }
    if (QFileInfo::exists(QDir(dirPath).filePath(QStringLiteral(".git")))) {
        return OrcaTargetKind::GitWorktree;
    }
    return OrcaTargetKind::FolderWorkspace;
}

QString IdeLauncher::resolveGitMainRepoRoot(const QString &dirPath, const QString &hintRepoPath) {
    if (!hintRepoPath.trimmed().isEmpty() && QFileInfo::exists(hintRepoPath)) {
        return GitRunner::canonicalPath(hintRepoPath);
    }
    const GitCommandResult res = GitRunner::run(
        dirPath,
        {QStringLiteral("rev-parse"), QStringLiteral("--path-format=absolute"), QStringLiteral("--git-common-dir")},
        8000,
        true
    );
    if (res.ok) {
        const QString commonDir = res.stdoutText.trimmed();
        const QFileInfo fi(commonDir);
        if (fi.fileName() == QStringLiteral(".git")) {
            return GitRunner::canonicalPath(fi.absolutePath());
        }
    }
    return GitRunner::canonicalPath(dirPath);
}

bool IdeLauncher::isPathRegisteredInOrcaRepoListJson(
    const QByteArray &jsonData,
    const QString &targetPath,
    QString *matchedKindOut
) {
    const QString normalizedTarget = normalizeComparablePath(targetPath);
    if (normalizedTarget.isEmpty()) {
        return false;
    }

    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(jsonData, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }

    const QJsonArray repos = doc.object().value(QStringLiteral("result")).toObject().value(QStringLiteral("repos")).toArray();
    for (const QJsonValue &val : repos) {
        const QJsonObject repoObj = val.toObject();
        const QString repoPath = normalizeComparablePath(repoObj.value(QStringLiteral("path")).toString());
        if (repoPath == normalizedTarget) {
            if (matchedKindOut != nullptr) {
                *matchedKindOut = repoObj.value(QStringLiteral("kind")).toString();
            }
            return true;
        }
    }
    return false;
}

QString IdeLauncher::findOrcaWorktreeIdInListJson(const QByteArray &jsonData, const QString &targetPath) {
    const QString normalizedTarget = normalizeComparablePath(targetPath);
    if (normalizedTarget.isEmpty()) {
        return {};
    }

    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(jsonData, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        return {};
    }

    const QJsonArray worktrees = doc.object().value(QStringLiteral("result")).toObject().value(QStringLiteral("worktrees")).toArray();
    for (const QJsonValue &val : worktrees) {
        const QJsonObject wtObj = val.toObject();
        const QString wtPath = normalizeComparablePath(wtObj.value(QStringLiteral("path")).toString());
        if (wtPath == normalizedTarget) {
            return wtObj.value(QStringLiteral("id")).toString();
        }
    }
    return {};
}

QString IdeLauncher::pickDefaultOrcaAgentId(const QByteArray &jsonData, QString *displayNameOut) {
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(jsonData, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        return {};
    }

    const QJsonArray agents = doc.object().value(QStringLiteral("result")).toObject().value(QStringLiteral("agents")).toArray();
    if (agents.isEmpty()) {
        return {};
    }

    auto assignAndReturn = [&](const QJsonObject &obj) -> QString {
        const QString id = obj.value(QStringLiteral("id")).toString().trimmed();
        if (displayNameOut != nullptr) {
            const QString name = obj.value(QStringLiteral("name")).toString().trimmed();
            *displayNameOut = name.isEmpty() ? id : name;
        }
        return id;
    };

    for (const QJsonValue &val : agents) {
        const QJsonObject obj = val.toObject();
        if (obj.value(QStringLiteral("default")).toBool(false) && !obj.value(QStringLiteral("id")).toString().trimmed().isEmpty()) {
            return assignAndReturn(obj);
        }
    }

    const QStringList preferredIds = {
        QStringLiteral("codex"),
        QStringLiteral("claude"),
        QStringLiteral("antigravity"),
        QStringLiteral("opencode"),
        QStringLiteral("gemini"),
        QStringLiteral("kiro")
    };
    for (const QString &pref : preferredIds) {
        for (const QJsonValue &val : agents) {
            const QJsonObject obj = val.toObject();
            if (obj.value(QStringLiteral("id")).toString().trimmed() == pref) {
                return assignAndReturn(obj);
            }
        }
    }

    for (const QJsonValue &val : agents) {
        const QJsonObject obj = val.toObject();
        if (!obj.value(QStringLiteral("id")).toString().trimmed().isEmpty()) {
            return assignAndReturn(obj);
        }
    }
    return {};
}

bool IdeLauncher::hasOpenOrcaAgentChatInListJson(const QByteArray &jsonData) {
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(jsonData, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }

    const QJsonArray agents = doc.object().value(QStringLiteral("result")).toObject().value(QStringLiteral("agents")).toArray();
    for (const QJsonValue &val : agents) {
        const QJsonObject obj = val.toObject();
        if (obj.isEmpty()) {
            continue;
        }
        const QString surface = obj.value(QStringLiteral("surface")).toString().trimmed().toLower();
        const QString kind = obj.value(QStringLiteral("kind")).toString().trimmed().toLower();
        const QString type = obj.value(QStringLiteral("type")).toString().trimmed().toLower();
        if (surface == QStringLiteral("chat") || kind == QStringLiteral("chat") || type == QStringLiteral("chat")) {
            return true;
        }
        if (surface == QStringLiteral("terminal") || surface == QStringLiteral("cli")
            || kind == QStringLiteral("terminal") || kind == QStringLiteral("cli")
            || type == QStringLiteral("terminal") || type == QStringLiteral("cli")) {
            continue;
        }
        if (!obj.value(QStringLiteral("id")).toString().trimmed().isEmpty()
            || !obj.value(QStringLiteral("sessionId")).toString().trimmed().isEmpty()) {
            return true;
        }
    }
    return false;
}

QString IdeLauncher::extractOrcaErrorMessage(const QByteArray &stdoutData, const QString &stderrText) {
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(stdoutData, &parseErr);
    if (parseErr.error == QJsonParseError::NoError && doc.isObject()) {
        const QJsonObject root = doc.object();
        const QJsonValue errVal = root.value(QStringLiteral("error"));
        if (errVal.isObject()) {
            const QString msg = errVal.toObject().value(QStringLiteral("message")).toString().trimmed();
            if (!msg.isEmpty()) {
                return msg;
            }
        } else if (errVal.isString()) {
            const QString msg = errVal.toString().trimmed();
            if (!msg.isEmpty()) {
                return msg;
            }
        }
        const QString rootMsg = root.value(QStringLiteral("message")).toString().trimmed();
        if (!rootMsg.isEmpty()) {
            return rootMsg;
        }
    }

    const QString errTrimmed = stderrText.trimmed();
    if (!errTrimmed.isEmpty()) {
        return errTrimmed;
    }
    return QString::fromUtf8(stdoutData).trimmed();
}

IdeOpenResult IdeLauncher::openInIdeDetailed(
    const IdeInfo &ide,
    const QString &dirPath,
    const IdeOpenOptions &options
) {
    IdeOpenResult out;
    if (!QFileInfo::exists(dirPath)) {
        out.errorMessage = QStringLiteral("目录不存在: ") + dirPath;
        return out;
    }
    if (!QFileInfo::exists(ide.appPath)) {
        out.errorMessage = QStringLiteral("未找到 IDE 应用: ") + ide.appPath;
        return out;
    }

    if (ide.id == QStringLiteral("orca")) {
        return openInOrca(ide, dirPath, options, false);
    }
    if (ide.id == QStringLiteral("orca-agent")) {
        return openInOrca(ide, dirPath, options, true);
    }

    const bool started = QProcess::startDetached(
        QStringLiteral("/usr/bin/open"),
        {QStringLiteral("-a"), ide.appPath, dirPath}
    );
    if (!started) {
        out.errorMessage = QStringLiteral("启动 IDE 失败: ") + ide.name;
        return out;
    }
    out.ok = true;
    return out;
}

bool IdeLauncher::openInIde(
    const IdeInfo &ide,
    const QString &dirPath,
    QString *errorMessage,
    const IdeOpenOptions &options
) {
    const IdeOpenResult res = openInIdeDetailed(ide, dirPath, options);
    if (!res.ok && errorMessage != nullptr) {
        *errorMessage = res.errorMessage;
    }
    return res.ok;
}

void IdeLauncher::openInIdeAsync(
    QObject *context,
    const IdeInfo &ide,
    const QString &dirPath,
    const IdeOpenOptions &options,
    std::function<void(const IdeOpenResult &)> callback
) {
    if (!requiresAsyncOpen(ide)) {
        const IdeOpenResult res = openInIdeDetailed(ide, dirPath, options);
        if (callback) {
            callback(res);
        }
        return;
    }

    QPointer<QObject> guard(context);
    (void)QtConcurrent::run([guard, ide, dirPath, options, cb = std::move(callback)]() mutable {
        const IdeOpenResult res = IdeLauncher::openInIdeDetailed(ide, dirPath, options);
        if (!cb) {
            return;
        }
        if (guard.isNull()) {
            return;
        }
        QMetaObject::invokeMethod(
            guard.data(),
            [guard, res, cb = std::move(cb)]() mutable {
                if (!guard.isNull() && cb) {
                    cb(res);
                }
            },
            Qt::QueuedConnection
        );
    });
}

bool IdeLauncher::openInTerminal(const QString &dirPath, QString *errorMessage) {
    if (!QFileInfo::exists(dirPath)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("目录不存在: ") + dirPath;
        }
        return false;
    }

    QString terminalApp = QStringLiteral("Terminal");
    if (QFileInfo::exists(QStringLiteral("/Applications/iTerm.app"))) {
        terminalApp = QStringLiteral("/Applications/iTerm.app");
    } else if (QFileInfo::exists(QStringLiteral("/Applications/Warp.app"))) {
        terminalApp = QStringLiteral("/Applications/Warp.app");
    }

    const bool started = QProcess::startDetached(
        QStringLiteral("/usr/bin/open"),
        {QStringLiteral("-a"), terminalApp, dirPath}
    );
    if (!started && errorMessage) {
        *errorMessage = QStringLiteral("打开终端失败");
    }
    return started;
}

bool IdeLauncher::revealInFinder(const QString &dirPath, QString *errorMessage) {
    if (!QFileInfo::exists(dirPath)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("目录不存在: ") + dirPath;
        }
        return false;
    }

    const bool started = QProcess::startDetached(QStringLiteral("/usr/bin/open"), {dirPath});
    if (!started && errorMessage) {
        *errorMessage = QStringLiteral("打开 Finder 失败");
    }
    return started;
}

} // namespace wt
