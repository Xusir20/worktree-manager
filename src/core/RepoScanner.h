#pragma once

#include "model/Types.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace wt {

class RepoScanner {
public:
    static QStringList discoverRepoRoots(
        const QStringList &scanRoots,
        int maxDepth = 3,
        const QStringList &excludedDirs = {}
    );

    static ProjectInfo inspectProject(
        const QString &repoRoot,
        const QHash<QString, WorktreeMeta> &metaMap,
        const QHash<QString, ProjectConfig> &projectConfigMap,
        const QList<IdeInfo> &installedIdes
    );

    static QList<ProjectInfo> scanAllProjects(
        const QStringList &scanRoots,
        const QHash<QString, WorktreeMeta> &metaMap,
        const QHash<QString, ProjectConfig> &projectConfigMap,
        const QList<IdeInfo> &installedIdes,
        const QStringList &excludedDirs = {},
        const QStringList &manualProjectPaths = {}
    );

    static QList<WorktreeInfo> parseWorktreeListPorcelain(const QString &output, const QString &repoName);
};

} // namespace wt
