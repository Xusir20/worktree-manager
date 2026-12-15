#pragma once

#include "model/Types.h"

#include <QString>
#include <QStringList>

namespace wt {

class MetadataStore;

class WorktreeService {
public:
    static QString slugifyBranch(const QString &branchName);
    static QString computeTargetPath(
        const QString &worktreeBaseDir,
        const QString &repoName,
        const QString &branchName
    );

    static QStringList listBranches(const QString &repoPath, bool includeRemote = true);
    static QStringList listLocalBranches(const QString &repoPath);
    static QStringList listRemoteBranches(const QString &repoPath);

    static QList<LocalBranchInfo> listLocalBranchDetails(
        const QString &repoPath,
        const QString &defaultBranchHint = {}
    );

    static OperationResult deleteLocalBranches(
        const QString &repoPath,
        const QStringList &branchNames,
        bool force = false,
        const QString &defaultBranchHint = {}
    );

    static OperationResult renameLocalBranch(
        const QString &repoPath,
        const QString &oldName,
        const QString &newName
    );

    static OperationResult fetchAndPrune(const QString &repoPath);

    static OperationResult createWorktree(
        const CreateWorktreeRequest &request,
        MetadataStore *store = nullptr
    );

    static bool updateBranchDescription(
        const QString &repoPath,
        const QString &branchName,
        const QString &description
    );

    static RemovalCheckResult inspectRemovalSafety(const WorktreeInfo &worktree);

    static QString computeRecycleTargetPreview(
        const QString &recycleDir,
        const QString &repoName,
        const QString &branchName
    );

    static OperationResult recycleWorktree(
        const WorktreeInfo &worktree,
        const QString &recycleDir,
        bool force,
        bool deleteLocalBranch,
        MetadataStore *store = nullptr
    );

    static int countRecycledItems(const QString &recycleDir);

    static OperationResult pruneWorktrees(const QString &repoPath);
};

} // namespace wt
