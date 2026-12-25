#pragma once

#include "model/Types.h"

#include <QByteArray>
#include <QList>
#include <QString>

#include <functional>

class QObject;

namespace wt {

struct IdeOpenOptions {
    QString repoPath;
    bool isWorkspaceFolder = false;
};

struct IdeOpenResult {
    bool ok = false;
    QString message;
    QString errorMessage;
};

enum class OrcaTargetKind {
    GitWorktree,
    FolderWorkspace
};

class IdeLauncher {
public:
    static QList<IdeInfo> detectInstalledIdes();
    static QString inferIdeForRepo(const QString &repoPath, const QList<IdeInfo> &installedIdes);
    static const IdeInfo *findIdeById(const QList<IdeInfo> &ides, const QString &ideId);
    static bool requiresAsyncOpen(const IdeInfo &ide);
    static QString findOrcaCliPath(const QString &appPath = {});

    static OrcaTargetKind resolveOrcaTargetKind(
        const QString &dirPath,
        const IdeOpenOptions &options = {}
    );
    static QString resolveGitMainRepoRoot(
        const QString &dirPath,
        const QString &hintRepoPath = {}
    );
    static bool isPathRegisteredInOrcaRepoListJson(
        const QByteArray &jsonData,
        const QString &targetPath,
        QString *matchedKindOut = nullptr
    );
    static QString findOrcaWorktreeIdInListJson(
        const QByteArray &jsonData,
        const QString &targetPath
    );
    static QString pickDefaultOrcaAgentId(
        const QByteArray &jsonData,
        QString *displayNameOut = nullptr
    );
    static bool hasOpenOrcaAgentChatInListJson(const QByteArray &jsonData);
    static QString extractOrcaErrorMessage(
        const QByteArray &stdoutData,
        const QString &stderrText
    );

    static IdeOpenResult openInIdeDetailed(
        const IdeInfo &ide,
        const QString &dirPath,
        const IdeOpenOptions &options = {}
    );
    static bool openInIde(
        const IdeInfo &ide,
        const QString &dirPath,
        QString *errorMessage = nullptr,
        const IdeOpenOptions &options = {}
    );
    static void openInIdeAsync(
        QObject *context,
        const IdeInfo &ide,
        const QString &dirPath,
        const IdeOpenOptions &options,
        std::function<void(const IdeOpenResult &)> callback
    );
    static bool openInTerminal(const QString &dirPath, QString *errorMessage = nullptr);
    static bool revealInFinder(const QString &dirPath, QString *errorMessage = nullptr);
};

} // namespace wt
