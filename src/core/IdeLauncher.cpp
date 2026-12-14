#include "core/IdeLauncher.h"

#include <QDir>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QProcess>
#include <QSet>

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
        {"zcode", "ZCode", {QStringLiteral("ZCode.app")}}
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

bool IdeLauncher::openInIde(const IdeInfo &ide, const QString &dirPath, QString *errorMessage) {
    if (!QFileInfo::exists(dirPath)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("目录不存在: ") + dirPath;
        }
        return false;
    }
    if (!QFileInfo::exists(ide.appPath)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("未找到 IDE 应用: ") + ide.appPath;
        }
        return false;
    }

    const bool started = QProcess::startDetached(
        QStringLiteral("/usr/bin/open"),
        {QStringLiteral("-a"), ide.appPath, dirPath}
    );
    if (!started && errorMessage) {
        *errorMessage = QStringLiteral("启动 IDE 失败: ") + ide.name;
    }
    return started;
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
