#include "core/IdeLauncher.h"

#include <QDir>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSet>
#include <QStandardPaths>

namespace wt {

namespace {

#ifdef Q_OS_WIN

struct WinIdeSpec {
    const char *id;
    const char *displayName;
    QStringList exeNames;       // PATH 候选命令
    QStringList directRelPaths; // 相对于常见根目录的直接路径
    QStringList globDirs;       // 含版本号的子目录前缀，如 "PyCharm*"
    QString globSubExe;         // 如 "bin/pycharm64.exe"
};

QList<WinIdeSpec> windowsIdeSpecs() {
    return {
        {"pycharm", "PyCharm",
         {QStringLiteral("pycharm64.exe"), QStringLiteral("pycharm.cmd"), QStringLiteral("pycharm.bat")},
         {QStringLiteral("PyCharm/bin/pycharm64.exe")},
         {QStringLiteral("PyCharm*")}, QStringLiteral("bin/pycharm64.exe")},
        {"idea", "IntelliJ IDEA",
         {QStringLiteral("idea64.exe"), QStringLiteral("idea.cmd"), QStringLiteral("idea.bat")},
         {QStringLiteral("IntelliJ IDEA/bin/idea64.exe")},
         {QStringLiteral("IntelliJ IDEA*")}, QStringLiteral("bin/idea64.exe")},
        {"zed", "Zed",
         {QStringLiteral("zed.exe"), QStringLiteral("Zed.exe")},
         {QStringLiteral("Zed/Zed.exe")},
         {}, QString()},
        {"vscode", "VS Code",
         {QStringLiteral("Code.exe"), QStringLiteral("code.cmd")},
         {QStringLiteral("Microsoft VS Code/Code.exe")},
         {}, QString()},
        {"kiro", "Kiro",
         {QStringLiteral("Kiro.exe"), QStringLiteral("kiro.cmd")},
         {QStringLiteral("Kiro/Kiro.exe")},
         {}, QString()},
        {"cursor", "Cursor",
         {QStringLiteral("Cursor.exe"), QStringLiteral("cursor.cmd")},
         {QStringLiteral("cursor/Cursor.exe"), QStringLiteral("Cursor/Cursor.exe")},
         {}, QString()},
        {"webstorm", "WebStorm",
         {QStringLiteral("webstorm64.exe"), QStringLiteral("webstorm.cmd")},
         {QStringLiteral("WebStorm/bin/webstorm64.exe")},
         {QStringLiteral("WebStorm*")}, QStringLiteral("bin/webstorm64.exe")},
        {"goland", "GoLand",
         {QStringLiteral("goland64.exe"), QStringLiteral("goland.cmd")},
         {QStringLiteral("GoLand/bin/goland64.exe")},
         {QStringLiteral("GoLand*")}, QStringLiteral("bin/goland64.exe")},
        {"clion", "CLion",
         {QStringLiteral("clion64.exe"), QStringLiteral("clion.cmd")},
         {QStringLiteral("CLion/bin/clion64.exe")},
         {QStringLiteral("CLion*")}, QStringLiteral("bin/clion64.exe")},
        {"qtcreator", "Qt Creator",
         {QStringLiteral("qtcreator.exe")},
         {QStringLiteral("Qt/Tools/QtCreator/bin/qtcreator.exe")},
         {}, QString()}
    };
}

QStringList windowsInstallRoots() {
    const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString localAppData = env.value(QStringLiteral("LOCALAPPDATA"));
    const QString programFiles = env.value(QStringLiteral("ProgramFiles"), QStringLiteral("C:/Program Files"));
    const QString programFilesX86 = env.value(QStringLiteral("ProgramFiles(x86)"), QStringLiteral("C:/Program Files (x86)"));

    QStringList roots;
    if (!localAppData.isEmpty()) {
        roots << (localAppData + QStringLiteral("/Programs"));
        roots << (localAppData + QStringLiteral("/JetBrains/Toolbox/scripts"));
    }
    roots << programFiles;
    roots << (programFiles + QStringLiteral("/JetBrains"));
    roots << programFilesX86;
    roots << QStringLiteral("C:/");
    return roots;
}

QString findWindowsIdePath(const WinIdeSpec &spec) {
    const QStringList roots = windowsInstallRoots();

    // 1. 优先搜索图形界面 .exe 安装目录（比 .cmd 包装脚本体验更好，且能提取原生图标）
    for (const QString &root : roots) {
        QDir rootDir(root);
        if (!rootDir.exists()) {
            continue;
        }
        for (const QString &rel : spec.directRelPaths) {
            const QString candidate = rootDir.filePath(rel);
            if (QFileInfo::exists(candidate)) {
                return QDir::cleanPath(candidate);
            }
        }
        if (!spec.globDirs.isEmpty() && !spec.globSubExe.isEmpty()) {
            const QFileInfoList subDirs = rootDir.entryInfoList(
                spec.globDirs,
                QDir::Dirs | QDir::NoDotAndDotDot,
                QDir::Name | QDir::Reversed
            );
            for (const QFileInfo &sub : subDirs) {
                const QString candidate = QDir(sub.absoluteFilePath()).filePath(spec.globSubExe);
                if (QFileInfo::exists(candidate)) {
                    return QDir::cleanPath(candidate);
                }
            }
        }
    }

    // 2. 回退在 PATH 及 Toolbox scripts 中查找可执行文件
    for (const QString &exe : spec.exeNames) {
        const QString found = QStandardPaths::findExecutable(exe);
        if (!found.isEmpty()) {
            return QDir::cleanPath(found);
        }
        for (const QString &root : roots) {
            const QString candidate = QDir(root).filePath(exe);
            if (QFileInfo::exists(candidate)) {
                return QDir::cleanPath(candidate);
            }
        }
    }
    return {};
}

#else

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

#endif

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

#ifdef Q_OS_WIN
    for (const auto &spec : windowsIdeSpecs()) {
        const QString id = QString::fromUtf8(spec.id);
        if (seenIds.contains(id)) {
            continue;
        }
        const QString exePath = findWindowsIdePath(spec);
        if (!exePath.isEmpty()) {
            IdeInfo info;
            info.id = id;
            info.name = QString::fromUtf8(spec.displayName);
            info.appPath = exePath;
            info.icon = iconProvider.icon(QFileInfo(exePath));
            found.append(info);
            seenIds.insert(id);
        }
    }
#else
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
#endif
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

#ifdef Q_OS_WIN
    const QString nativeDir = QDir::toNativeSeparators(dirPath);
    bool started = false;
    const QString lowerApp = ide.appPath.toLower();
    if (lowerApp.endsWith(QStringLiteral(".cmd")) || lowerApp.endsWith(QStringLiteral(".bat"))) {
        started = QProcess::startDetached(
            QStringLiteral("cmd.exe"),
            {QStringLiteral("/c"), QDir::toNativeSeparators(ide.appPath), nativeDir}
        );
    } else {
        started = QProcess::startDetached(ide.appPath, {nativeDir});
    }
#else
    const bool started = QProcess::startDetached(
        QStringLiteral("/usr/bin/open"),
        {QStringLiteral("-a"), ide.appPath, dirPath}
    );
#endif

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

#ifdef Q_OS_WIN
    const QString nativeDir = QDir::toNativeSeparators(dirPath);
    bool started = false;
    const QString wtExe = QStandardPaths::findExecutable(QStringLiteral("wt.exe"));
    if (!wtExe.isEmpty()) {
        started = QProcess::startDetached(wtExe, {QStringLiteral("-d"), nativeDir});
    }
    if (!started) {
        const QString psExe = QStandardPaths::findExecutable(QStringLiteral("powershell.exe"));
        if (!psExe.isEmpty()) {
            started = QProcess::startDetached(psExe, {}, nativeDir);
        }
    }
    if (!started) {
        started = QProcess::startDetached(QStringLiteral("cmd.exe"), {}, nativeDir);
    }
#else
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
#endif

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

#ifdef Q_OS_WIN
    const bool started = QProcess::startDetached(
        QStringLiteral("explorer.exe"),
        {QDir::toNativeSeparators(dirPath)}
    );
    if (!started && errorMessage) {
        *errorMessage = QStringLiteral("打开资源管理器失败");
    }
    return started;
#else
    const bool started = QProcess::startDetached(QStringLiteral("/usr/bin/open"), {dirPath});
    if (!started && errorMessage) {
        *errorMessage = QStringLiteral("打开 Finder 失败");
    }
    return started;
#endif
}

} // namespace wt
