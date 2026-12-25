#pragma once

#include <QDateTime>
#include <QIcon>
#include <QList>
#include <QString>
#include <QStringList>

namespace wt {

struct IdeInfo {
    QString id;
    QString name;
    QString appPath;
    QIcon icon;
};

struct WorktreeMeta {
    QString worktreePath;
    QString note;
    QString status = QStringLiteral("active"); // active, testing, pr, paused, cleanup
    QString createdFromBranch;
    QDateTime lastOpenedAt;
};

struct ProjectConfig {
    QString repoPath;
    QString preferredIdeId;
    QStringList syncFiles;                     // e.g. {".env", ".env.local"}
    QString syncMode = QStringLiteral("copy"); // copy, symlink
    QString note;
};

struct WorktreeInfo {
    QString path;
    QString repoPath;
    QString repoName;
    QString branch;
    QString headCommit;
    QString fullHeadCommit;
    QString upstreamBranch;
    QString remoteBranch;
    bool isMainWorktree = false;
    bool isBare = false;
    bool isDetached = false;
    bool isLocked = false;
    bool isPrunable = false;

    int modifiedCount = 0;
    int stagedCount = 0;
    int untrackedCount = 0;
    int aheadCount = 0;
    int behindCount = 0;
    bool hasUpstream = false;

    QDateTime lastCommitTime;
    QDateTime lastModifiedTime;
    QString lastCommitSubject;
    QStringList mergedIntoBranches;
    QString baseBranch;
    QString parentBaseBranch;

    // Enriched metadata
    QString note;
    QString gitDescription;
    QString status = QStringLiteral("active");
    QDateTime lastOpenedAt;

    bool isDirty() const {
        return modifiedCount > 0 || stagedCount > 0 || untrackedCount > 0;
    }

    bool hasRemoteBranch() const {
        return !remoteBranch.isEmpty();
    }

    int totalDirtyCount() const {
        return modifiedCount + stagedCount + untrackedCount;
    }

    QString displayNote() const {
        return !note.trimmed().isEmpty() ? note.trimmed() : gitDescription.trimmed();
    }

    bool isMerged() const {
        return !mergedIntoBranches.isEmpty();
    }

    QString mergedSummary() const {
        if (mergedIntoBranches.isEmpty()) {
            return {};
        }
        if (mergedIntoBranches.size() <= 2) {
            return mergedIntoBranches.join(QStringLiteral(", "));
        }
        return QStringLiteral("%1, %2 +%3")
            .arg(mergedIntoBranches.at(0), mergedIntoBranches.at(1))
            .arg(mergedIntoBranches.size() - 2);
    }

    bool isCleanupViewItem() const {
        if (isMainWorktree || isBare) {
            return false;
        }
        return status == QStringLiteral("cleanup") || !mergedIntoBranches.isEmpty();
    }
};

struct ProjectInfo {
    QString name;
    QString mainRepoPath;
    QString defaultBranch;
    QString preferredIdeId;
    QString inferredIdeId;
    QStringList syncFiles;
    QString syncMode = QStringLiteral("copy");
    QString note;
    bool isWorkspaceFolder = false;
    bool isManualProject = false;
    QDateTime folderModifiedTime;
    QList<WorktreeInfo> worktrees;

    QString effectiveIdeId() const {
        return !preferredIdeId.isEmpty() ? preferredIdeId : inferredIdeId;
    }

    int dirtyWorktreeCount() const {
        int count = 0;
        for (const auto &wtItem : worktrees) {
            if (wtItem.isDirty()) {
                ++count;
            }
        }
        return count;
    }

    QDateTime lastModifiedTime() const {
        QDateTime latest;
        for (const auto &wtItem : worktrees) {
            const QDateTime candidate = wtItem.lastModifiedTime.isValid()
                ? wtItem.lastModifiedTime
                : wtItem.lastCommitTime;
            if (candidate.isValid() && (!latest.isValid() || candidate > latest)) {
                latest = candidate;
            }
        }
        if (!latest.isValid()) {
            return folderModifiedTime;
        }
        return latest;
    }
};

struct AppSettings {
    QStringList scanRoots;
    QString worktreeBaseDir;
    QString recycleDir;
    QString defaultIdeId;
    QString theme = QStringLiteral("light"); // light, dark
    bool syncNoteToGitDescription = true;
    bool minimizeToTrayOnClose = true;
    bool autoOpenIdeAfterCreate = true;

    // AI 分支名生成配置（OpenAI 兼容接口）
    QString aiApiBaseUrl;
    QString aiApiKey;
    QString aiModel;
    QString aiBranchPrompt;
};

struct CreateWorktreeRequest {
    QString repoPath;
    QString repoName;
    QString worktreeBaseDir;
    QString branchName;
    QString baseRef;
    bool createNewBranch = true;
    bool fetchBeforeCreate = false;
    QString note;
    QString status = QStringLiteral("active");
    QStringList syncFiles;
    QString syncMode = QStringLiteral("copy");
    bool syncNoteToGitDescription = true;
};

struct OperationResult {
    bool ok = false;
    QString message;
    QString createdPath;
    QString recycledPath;
    QStringList warnings;
};

struct RemovalCheckResult {
    bool isMainWorktree = false;
    bool existsOnDisk = true;
    QStringList dirtyFiles;
    QStringList unpushedCommits;
    QStringList submodules;
    QStringList submoduleRisks;

    bool hasRisks() const {
        return !dirtyFiles.isEmpty() || !unpushedCommits.isEmpty() || !submoduleRisks.isEmpty();
    }

    bool canSafelyRemove() const {
        return !isMainWorktree && !hasRisks();
    }
};

struct LocalBranchInfo {
    QString name;
    QString shortCommit;
    QString fullCommit;
    QDateTime lastCommitTime;
    QString lastCommitSubject;
    QString upstreamBranch;
    bool upstreamGone = false;
    int aheadCount = 0;
    int behindCount = 0;
    bool isCurrentHead = false;
    bool isDefaultBranch = false;
    bool isMergedToDefault = false;
    QString boundWorktreePath;
    bool boundToMainWorktree = false;
    QString description;

    bool isBoundToWorktree() const {
        return !boundWorktreePath.isEmpty();
    }

    bool isProtected() const {
        return isCurrentHead || isDefaultBranch || isBoundToWorktree();
    }

    QString protectionReason() const {
        if (isCurrentHead) {
            return QStringLiteral("当前主仓库检出分支");
        }
        if (isDefaultBranch) {
            return QStringLiteral("默认主分支");
        }
        if (isBoundToWorktree()) {
            return QStringLiteral("已绑定工作树: ") + boundWorktreePath;
        }
        return {};
    }

    bool isSafeCleanupCandidate() const {
        return !isProtected() && (isMergedToDefault || upstreamGone);
    }
};

inline QString statusLabel(const QString &statusKey) {
    if (statusKey == QStringLiteral("testing")) return QStringLiteral("待测试");
    if (statusKey == QStringLiteral("pr")) return QStringLiteral("已提PR");
    if (statusKey == QStringLiteral("paused")) return QStringLiteral("暂搁置");
    if (statusKey == QStringLiteral("cleanup")) return QStringLiteral("待清理");
    return QStringLiteral("开发中");
}

inline QStringList allStatusKeys() {
    return {
        QStringLiteral("active"),
        QStringLiteral("testing"),
        QStringLiteral("pr"),
        QStringLiteral("paused"),
        QStringLiteral("cleanup")
    };
}

} // namespace wt
