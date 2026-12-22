#include "core/WorktreeService.h"

#include "core/GitRunner.h"
#include "core/MetadataStore.h"
#include "core/RepoScanner.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace wt {

namespace {

QStringList syncIgnoredFiles(
    const QString &mainRepoPath,
    const QString &targetWorktreePath,
    const QStringList &syncFiles,
    const QString &syncMode
) {
    QStringList warnings;
    const QDir mainDir(mainRepoPath);
    const QDir targetDir(targetWorktreePath);

    for (const QString &rawRel : syncFiles) {
        const QString rel = QDir::cleanPath(rawRel.trimmed());
        if (rel.isEmpty() || rel.startsWith(QStringLiteral("..")) || QDir::isAbsolutePath(rel)) {
            continue;
        }

        const QString srcPath = mainDir.filePath(rel);
        const QFileInfo srcInfo(srcPath);
        if (!srcInfo.exists() || !srcInfo.isFile()) {
            continue;
        }

        const QString dstPath = targetDir.filePath(rel);
        const QFileInfo dstInfo(dstPath);
        if (dstInfo.exists() || dstInfo.isSymLink()) {
            warnings.append(QStringLiteral("目标已存在，跳过同步: ") + rel);
            continue;
        }

        QDir().mkpath(dstInfo.absolutePath());
        bool ok = false;
        if (syncMode == QStringLiteral("symlink")) {
            ok = QFile::link(srcPath, dstPath);
        } else {
            ok = QFile::copy(srcPath, dstPath);
        }
        if (!ok) {
            warnings.append(QStringLiteral("同步忽略文件失败: ") + rel);
        }
    }

    return warnings;
}

QString detectRepoDefaultBranch(const QString &repoPath, const QString &hint) {
    const QString trimmedHint = hint.trimmed();
    if (!trimmedHint.isEmpty()) {
        return trimmedHint;
    }

    const auto sym = GitRunner::run(repoPath, {
        QStringLiteral("symbolic-ref"),
        QStringLiteral("--short"),
        QStringLiteral("refs/remotes/origin/HEAD")
    });
    if (sym.ok) {
        QString name = sym.stdoutText.trimmed();
        if (name.startsWith(QStringLiteral("origin/"))) {
            name = name.mid(7);
        }
        if (!name.isEmpty()) {
            return name;
        }
    }

    for (const QString &candidate : {QStringLiteral("main"), QStringLiteral("master"), QStringLiteral("develop")}) {
        const auto verify = GitRunner::run(repoPath, {
            QStringLiteral("show-ref"),
            QStringLiteral("--verify"),
            QStringLiteral("--quiet"),
            QStringLiteral("refs/heads/") + candidate
        });
        if (verify.ok) {
            return candidate;
        }
    }
    return {};
}

QHash<QString, QString> loadBranchDescriptions(const QString &repoPath) {
    QHash<QString, QString> descriptions;
    const auto res = GitRunner::run(repoPath, {
        QStringLiteral("config"),
        QStringLiteral("--null"),
        QStringLiteral("--get-regexp"),
        QStringLiteral(R"(^branch\..*\.description$)")
    });
    if (!res.ok) {
        return descriptions;
    }

    const QString prefix = QStringLiteral("branch.");
    const QString suffix = QStringLiteral(".description");
    const QStringList entries = res.stdoutText.split(QChar(0), Qt::SkipEmptyParts);
    for (const QString &entry : entries) {
        const int nl = entry.indexOf(QLatin1Char('\n'));
        if (nl <= 0) {
            continue;
        }
        const QString key = entry.left(nl);
        const QString val = entry.mid(nl + 1).trimmed();
        if (key.startsWith(prefix) && key.endsWith(suffix)
            && key.size() > prefix.size() + suffix.size()) {
            const QString branchName = key.mid(prefix.size(), key.size() - prefix.size() - suffix.size());
            descriptions.insert(branchName, val);
        }
    }
    return descriptions;
}

} // namespace

QString WorktreeService::slugifyBranch(const QString &branchName) {
    QString slug = branchName.trimmed();
    static const QRegularExpression invalidChars(QStringLiteral(R"([/\\:\*\?"<>|\s]+)"));
    slug.replace(invalidChars, QStringLiteral("-"));
    static const QRegularExpression multiDash(QStringLiteral("-{2,}"));
    slug.replace(multiDash, QStringLiteral("-"));
    while (slug.startsWith(QLatin1Char('-')) || slug.startsWith(QLatin1Char('.'))) {
        slug.remove(0, 1);
    }
    while (slug.endsWith(QLatin1Char('-'))) {
        slug.chop(1);
    }
    return slug.isEmpty() ? QStringLiteral("worktree") : slug;
}

QString WorktreeService::computeTargetPath(
    const QString &worktreeBaseDir,
    const QString &repoName,
    const QString &branchName
) {
    const QString base = worktreeBaseDir.trimmed();
    const QString safeRepo = slugifyBranch(repoName);
    const QString safeBranch = slugifyBranch(branchName);
    return QDir::cleanPath(base + QLatin1Char('/') + safeRepo + QLatin1Char('/') + safeBranch);
}

QStringList WorktreeService::listLocalBranches(const QString &repoPath) {
    QStringList branches;
    const auto res = GitRunner::run(repoPath, {
        QStringLiteral("for-each-ref"),
        QStringLiteral("--format=%(refname:short)"),
        QStringLiteral("refs/heads")
    });
    if (!res.ok) {
        return branches;
    }
    for (const QString &line : res.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString b = line.trimmed();
        if (!b.isEmpty()) {
            branches.append(b);
        }
    }
    return branches;
}

QStringList WorktreeService::listRemoteBranches(const QString &repoPath) {
    QStringList branches;
    const auto res = GitRunner::run(repoPath, {
        QStringLiteral("for-each-ref"),
        QStringLiteral("--format=%(refname:short)"),
        QStringLiteral("refs/remotes")
    });
    if (!res.ok) {
        return branches;
    }
    for (const QString &line : res.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString b = line.trimmed();
        if (!b.isEmpty() && !b.endsWith(QStringLiteral("/HEAD"))) {
            branches.append(b);
        }
    }
    return branches;
}

QStringList WorktreeService::listBranches(const QString &repoPath, bool includeRemote) {
    QStringList branches = listLocalBranches(repoPath);
    if (!includeRemote) {
        return branches;
    }

    QSet<QString> seen(branches.begin(), branches.end());
    for (const QString &b : listRemoteBranches(repoPath)) {
        if (!seen.contains(b)) {
            branches.append(b);
            seen.insert(b);
        }
    }
    return branches;
}

QList<LocalBranchInfo> WorktreeService::listLocalBranchDetails(
    const QString &repoPath,
    const QString &defaultBranchHint
) {
    QList<LocalBranchInfo> branches;
    if (repoPath.trimmed().isEmpty() || !QDir(repoPath).exists()) {
        return branches;
    }

    const QString defaultBranch = detectRepoDefaultBranch(repoPath, defaultBranchHint);

    // 1. 映射所有已绑定到 Worktree 的分支
    struct BoundInfo {
        QString path;
        bool isMain = false;
    };
    QHash<QString, BoundInfo> boundMap;
    const auto wtRes = GitRunner::run(repoPath, {
        QStringLiteral("worktree"),
        QStringLiteral("list"),
        QStringLiteral("--porcelain")
    });
    if (wtRes.ok) {
        const QString repoName = QFileInfo(repoPath).fileName();
        const QList<WorktreeInfo> wts = RepoScanner::parseWorktreeListPorcelain(wtRes.stdoutText, repoName);
        for (const auto &wt : wts) {
            if (!wt.isDetached && !wt.isBare && !wt.branch.isEmpty()) {
                boundMap.insert(wt.branch, {wt.path, wt.isMainWorktree});
            }
        }
    }

    // 2. 识别已合入默认分支（本地默认分支或远端默认分支）的候选分支集合，并保留默认分支 ref 用于精确校验
    QSet<QString> mergedSet;
    QStringList defaultBaseRefs;
    if (!defaultBranch.isEmpty()) {
        const QString localBase = QStringLiteral("refs/heads/") + defaultBranch;
        if (GitRunner::run(repoPath, {QStringLiteral("show-ref"), QStringLiteral("--verify"), QStringLiteral("--quiet"), localBase}).ok) {
            defaultBaseRefs.append(localBase);
        }
        const QString remoteBase = QStringLiteral("refs/remotes/origin/") + defaultBranch;
        if (GitRunner::run(repoPath, {QStringLiteral("show-ref"), QStringLiteral("--verify"), QStringLiteral("--quiet"), remoteBase}).ok) {
            defaultBaseRefs.append(remoteBase);
        }
        for (const QString &baseRef : defaultBaseRefs) {
            const auto mergedRes = GitRunner::run(repoPath, {
                QStringLiteral("for-each-ref"),
                QStringLiteral("--merged=") + baseRef,
                QStringLiteral("--format=%(refname:short)"),
                QStringLiteral("refs/heads")
            });
            if (mergedRes.ok) {
                for (const QString &line : mergedRes.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                    const QString b = line.trimmed();
                    if (!b.isEmpty()) {
                        mergedSet.insert(b);
                    }
                }
            }
        }
    }

    bool defaultFirstParentsLoaded = false;
    QSet<QString> defaultFirstParents;
    auto ensureDefaultFirstParents = [&]() {
        if (defaultFirstParentsLoaded) {
            return;
        }
        defaultFirstParentsLoaded = true;
        for (const QString &baseRef : defaultBaseRefs) {
            const auto fpRes = GitRunner::run(repoPath, {
                QStringLiteral("rev-list"),
                QStringLiteral("--first-parent"),
                baseRef
            });
            if (fpRes.ok) {
                for (const QString &line : fpRes.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                    const QString sha = line.trimmed();
                    if (!sha.isEmpty()) {
                        defaultFirstParents.insert(sha);
                    }
                }
            }
        }
    };

    // 3. 收集现有远端分支集合，用于与语言无关地判断上游是否已删除
    const QStringList remoteList = listRemoteBranches(repoPath);
    const QSet<QString> remoteSet(remoteList.begin(), remoteList.end());

    // 4. 批量读取分支备注
    const QHash<QString, QString> descriptions = loadBranchDescriptions(repoPath);

    // 5. 批量读取所有本地分支元数据
    const auto refRes = GitRunner::run(repoPath, {
        QStringLiteral("for-each-ref"),
        QStringLiteral("--format=%(refname:short)%1f%(objectname:short)%1f%(objectname)%1f%(committerdate:unix)%1f%(upstream:short)%1f%(upstream:track)%1f%(HEAD)%1f%(contents:subject)"),
        QStringLiteral("refs/heads")
    });
    if (!refRes.ok) {
        return branches;
    }

    QSet<QString> localSet;
    const QStringList rawLines = refRes.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &line : rawLines) {
        const QStringList cols = line.split(QChar(0x1f));
        if (!cols.isEmpty() && !cols.at(0).trimmed().isEmpty()) {
            localSet.insert(cols.at(0).trimmed());
        }
    }

    static const QRegularExpression aheadRe(QStringLiteral(R"((?:ahead|领先)\s+(\d+))"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression behindRe(QStringLiteral(R"((?:behind|落后)\s+(\d+))"), QRegularExpression::CaseInsensitiveOption);

    for (const QString &line : rawLines) {
        const QStringList cols = line.split(QChar(0x1f));
        if (cols.size() < 8) {
            continue;
        }
        LocalBranchInfo info;
        info.name = cols.at(0).trimmed();
        if (info.name.isEmpty()) {
            continue;
        }
        info.shortCommit = cols.at(1).trimmed();
        info.fullCommit = cols.at(2).trimmed();
        bool okTs = false;
        const qint64 ts = cols.at(3).trimmed().toLongLong(&okTs);
        if (okTs && ts > 0) {
            info.lastCommitTime = QDateTime::fromSecsSinceEpoch(ts);
        }
        info.upstreamBranch = cols.at(4).trimmed();
        const QString track = cols.at(5).trimmed();
        info.isCurrentHead = (cols.at(6).trimmed() == QStringLiteral("*"));
        info.lastCommitSubject = cols.mid(7).join(QChar(0x1f)).trimmed();

        if (!info.upstreamBranch.isEmpty()) {
            const bool existsAsRef = remoteSet.contains(info.upstreamBranch) || localSet.contains(info.upstreamBranch);
            const bool trackSaysGone = track.contains(QStringLiteral("gone"), Qt::CaseInsensitive)
                || track.contains(QStringLiteral("丢失"));
            info.upstreamGone = !existsAsRef || trackSaysGone;

            if (!info.upstreamGone && !track.isEmpty()) {
                const auto aMatch = aheadRe.match(track);
                if (aMatch.hasMatch()) {
                    info.aheadCount = aMatch.captured(1).toInt();
                }
                const auto bMatch = behindRe.match(track);
                if (bMatch.hasMatch()) {
                    info.behindCount = bMatch.captured(1).toInt();
                }
                if (!aMatch.hasMatch() && !bMatch.hasMatch()) {
                    const auto lrRes = GitRunner::run(repoPath, {
                        QStringLiteral("rev-list"),
                        QStringLiteral("--left-right"),
                        QStringLiteral("--count"),
                        info.upstreamBranch + QStringLiteral("...") + info.name
                    });
                    if (lrRes.ok) {
                        const QStringList counts = lrRes.stdoutText.trimmed().split(QRegularExpression(QStringLiteral(R"(\s+)")), Qt::SkipEmptyParts);
                        if (counts.size() == 2) {
                            info.behindCount = counts.at(0).toInt();
                            info.aheadCount = counts.at(1).toInt();
                        }
                    }
                }
            }
        }

        info.isDefaultBranch = (!defaultBranch.isEmpty() && info.name == defaultBranch);
        if (!info.isDefaultBranch && mergedSet.contains(info.name)) {
            const RepoScanner::BranchHeadProvenance prov =
                RepoScanner::inspectBranchHeadProvenance(repoPath, info.name, info.fullCommit);
            if (prov.staysAtCreatedBase || prov.latestIsResetOrCheckout) {
                info.isMergedToDefault = false;
            } else {
                ensureDefaultFirstParents();
                if (defaultFirstParents.contains(info.fullCommit)) {
                    info.isMergedToDefault = prov.headCreatedByBranchCommit;
                } else {
                    info.isMergedToDefault = true;
                }
            }
        } else {
            info.isMergedToDefault = false;
        }

        const auto boundIt = boundMap.constFind(info.name);
        if (boundIt != boundMap.constEnd()) {
            info.boundWorktreePath = boundIt.value().path;
            info.boundToMainWorktree = boundIt.value().isMain;
        }
        info.description = descriptions.value(info.name);
        branches.append(info);
    }

    std::sort(branches.begin(), branches.end(), [](const LocalBranchInfo &a, const LocalBranchInfo &b) {
        if (a.isDefaultBranch != b.isDefaultBranch) return a.isDefaultBranch;
        if (a.isCurrentHead != b.isCurrentHead) return a.isCurrentHead;
        if (a.isBoundToWorktree() != b.isBoundToWorktree()) return a.isBoundToWorktree();
        if (a.lastCommitTime != b.lastCommitTime) return a.lastCommitTime > b.lastCommitTime;
        return a.name.toLower() < b.name.toLower();
    });

    return branches;
}

OperationResult WorktreeService::deleteLocalBranches(
    const QString &repoPath,
    const QStringList &branchNames,
    bool force,
    const QString &defaultBranchHint
) {
    OperationResult result;
    if (repoPath.trimmed().isEmpty() || !QDir(repoPath).exists()) {
        result.message = QStringLiteral("项目仓库路径不存在");
        return result;
    }
    if (branchNames.isEmpty()) {
        result.message = QStringLiteral("未选择需要删除的本地分支");
        return result;
    }

    const QList<LocalBranchInfo> details = listLocalBranchDetails(repoPath, defaultBranchHint);
    QHash<QString, LocalBranchInfo> infoMap;
    for (const auto &item : details) {
        infoMap.insert(item.name, item);
    }

    int deletedCount = 0;
    QStringList failures;
    const QString flag = force ? QStringLiteral("-D") : QStringLiteral("-d");

    QSet<QString> seen;
    for (const QString &rawName : branchNames) {
        const QString name = rawName.trimmed();
        if (name.isEmpty() || seen.contains(name)) {
            continue;
        }
        seen.insert(name);

        const auto it = infoMap.constFind(name);
        if (it == infoMap.constEnd()) {
            failures.append(QStringLiteral("%1: 本地分支不存在").arg(name));
            continue;
        }
        if (it->isProtected()) {
            failures.append(QStringLiteral("%1: 受保护分支，禁止删除（%2）").arg(name, it->protectionReason()));
            continue;
        }

        const auto delRes = GitRunner::run(
            repoPath,
            {QStringLiteral("branch"), flag, name},
            15000,
            false
        );
        if (delRes.ok) {
            ++deletedCount;
        } else {
            failures.append(QStringLiteral("%1: %2").arg(name, delRes.errorSummary()));
        }
    }

    if (deletedCount == 0) {
        result.ok = false;
        result.message = failures.isEmpty()
            ? QStringLiteral("未删除任何本地分支")
            : failures.join(QLatin1Char('\n'));
        result.warnings = failures;
        return result;
    }

    result.ok = true;
    result.warnings = failures;
    if (failures.isEmpty()) {
        result.message = QStringLiteral("已成功删除 %1 个本地分支").arg(deletedCount);
    } else {
        result.message = QStringLiteral("已删除 %1 个本地分支，%2 个失败或跳过").arg(deletedCount).arg(failures.size());
    }
    return result;
}

OperationResult WorktreeService::renameLocalBranch(
    const QString &repoPath,
    const QString &oldName,
    const QString &newName
) {
    OperationResult result;
    if (repoPath.trimmed().isEmpty() || !QDir(repoPath).exists()) {
        result.message = QStringLiteral("项目仓库路径不存在");
        return result;
    }

    const QString src = oldName.trimmed();
    const QString dst = newName.trimmed();
    if (src.isEmpty() || dst.isEmpty()) {
        result.message = QStringLiteral("分支名称不能为空");
        return result;
    }
    if (src == dst) {
        result.message = QStringLiteral("新分支名与原分支名相同");
        return result;
    }

    const auto checkFmt = GitRunner::run(repoPath, {
        QStringLiteral("check-ref-format"),
        QStringLiteral("--branch"),
        dst
    });
    if (!checkFmt.ok) {
        result.message = QStringLiteral("新分支名格式不合法: ") + dst;
        return result;
    }

    const auto existCheck = GitRunner::run(repoPath, {
        QStringLiteral("show-ref"),
        QStringLiteral("--verify"),
        QStringLiteral("--quiet"),
        QStringLiteral("refs/heads/") + dst
    });
    if (existCheck.ok) {
        result.message = QStringLiteral("目标分支名已存在: ") + dst;
        return result;
    }

    const auto renameRes = GitRunner::run(
        repoPath,
        {QStringLiteral("branch"), QStringLiteral("-m"), src, dst},
        15000,
        false
    );
    if (!renameRes.ok) {
        result.message = QStringLiteral("重命名分支失败: ") + renameRes.errorSummary();
        return result;
    }

    result.ok = true;
    result.message = QStringLiteral("已将分支 %1 重命名为 %2").arg(src, dst);
    return result;
}

OperationResult WorktreeService::fetchAndPrune(const QString &repoPath) {
    OperationResult result;
    if (repoPath.trimmed().isEmpty() || !QDir(repoPath).exists()) {
        result.message = QStringLiteral("项目仓库路径不存在");
        return result;
    }
    const auto res = GitRunner::run(
        repoPath,
        {QStringLiteral("fetch"), QStringLiteral("--all"), QStringLiteral("--prune")},
        60000,
        false
    );
    result.ok = res.ok;
    result.message = res.ok
        ? QStringLiteral("已同步远端并清理失效的远端跟踪分支")
        : QStringLiteral("执行 git fetch --all --prune 失败: ") + res.errorSummary();
    return result;
}

OperationResult WorktreeService::createWorktree(const CreateWorktreeRequest &request, MetadataStore *store) {
    OperationResult result;
    const QString branch = request.branchName.trimmed();
    if (branch.isEmpty()) {
        result.message = QStringLiteral("分支名称不能为空");
        return result;
    }
    if (request.repoPath.trimmed().isEmpty() || !QDir(request.repoPath).exists()) {
        result.message = QStringLiteral("项目仓库路径不存在");
        return result;
    }
    if (request.worktreeBaseDir.trimmed().isEmpty()) {
        result.message = QStringLiteral("未配置 Worktree 存放目录");
        return result;
    }

    const QString targetPath = computeTargetPath(request.worktreeBaseDir, request.repoName, branch);
    if (QFileInfo::exists(targetPath)) {
        result.message = QStringLiteral("目标目录已存在: ") + targetPath;
        return result;
    }

    const QFileInfo targetInfo(targetPath);
    if (!QDir().mkpath(targetInfo.absolutePath())) {
        result.message = QStringLiteral("无法创建父目录: ") + targetInfo.absolutePath();
        return result;
    }

    const QString baseRef = request.baseRef.trimmed();
    if (request.createNewBranch && request.fetchBeforeCreate) {
        QString remoteName = QStringLiteral("origin");
        const int slashPos = baseRef.indexOf(QLatin1Char('/'));
        if (slashPos > 0) {
            const QString candidateRemote = baseRef.left(slashPos);
            const auto remCheck = GitRunner::run(
                request.repoPath,
                {QStringLiteral("remote"), QStringLiteral("get-url"), candidateRemote},
                5000,
                false
            );
            if (remCheck.ok) {
                remoteName = candidateRemote;
            }
        }
        const auto fetchRes = GitRunner::run(
            request.repoPath,
            {QStringLiteral("fetch"), remoteName},
            60000,
            false
        );
        if (!fetchRes.ok) {
            result.message = QStringLiteral("拉取远端最新代码失败 (git fetch %1): %2\n若当前离线，请取消勾选“创建前拉取远端”后重试。")
                                 .arg(remoteName, fetchRes.errorSummary());
            return result;
        }
    }

    QStringList args = {QStringLiteral("worktree"), QStringLiteral("add")};
    if (request.createNewBranch) {
        bool baseIsRemoteRef = false;
        if (!baseRef.isEmpty()) {
            const auto verifyRemote = GitRunner::run(request.repoPath, {
                QStringLiteral("show-ref"),
                QStringLiteral("--verify"),
                QStringLiteral("--quiet"),
                QStringLiteral("refs/remotes/") + baseRef
            });
            baseIsRemoteRef = verifyRemote.ok;
        }
        if (baseIsRemoteRef) {
            // 防止基于 origin/develop 切出新分支时把 upstream 误绑到 origin/develop
            args << QStringLiteral("--no-track");
        }
        args << QStringLiteral("-b") << branch << targetPath;
        if (!baseRef.isEmpty()) {
            args << baseRef;
        }
    } else {
        args << targetPath << branch;
    }

    const auto gitRes = GitRunner::run(request.repoPath, args, 60000, false);
    if (!gitRes.ok) {
        result.message = QStringLiteral("创建 Worktree 失败: ") + gitRes.errorSummary();
        return result;
    }

    const QString canonicalTarget = GitRunner::canonicalPath(targetPath);
    result.warnings = syncIgnoredFiles(request.repoPath, canonicalTarget, request.syncFiles, request.syncMode);

    if (store != nullptr) {
        store->saveWorktreeNote(canonicalTarget, request.note, request.status);
        if (request.createNewBranch && !request.baseRef.trimmed().isEmpty()) {
            store->saveWorktreeCreatedFrom(canonicalTarget, request.baseRef.trimmed());
        }
        store->touchWorktreeOpened(canonicalTarget);
    }

    if (request.syncNoteToGitDescription && !request.note.trimmed().isEmpty()) {
        if (!updateBranchDescription(request.repoPath, branch, request.note.trimmed())) {
            result.warnings.append(QStringLiteral("同步分支描述到 git config 失败"));
        }
    }

    result.ok = true;
    result.createdPath = canonicalTarget;
    result.message = QStringLiteral("Worktree 创建成功");
    return result;
}

bool WorktreeService::updateBranchDescription(
    const QString &repoPath,
    const QString &branchName,
    const QString &description
) {
    if (repoPath.isEmpty() || branchName.isEmpty() || branchName.startsWith(QLatin1Char('('))) {
        return false;
    }
    const QString key = QStringLiteral("branch.") + branchName + QStringLiteral(".description");
    if (description.trimmed().isEmpty()) {
        const auto res = GitRunner::run(repoPath, {QStringLiteral("config"), QStringLiteral("--unset"), key}, 10000, false);
        // exit code 5 means key did not exist, which is fine
        return res.ok || res.exitCode == 5;
    }
    const auto res = GitRunner::run(repoPath, {QStringLiteral("config"), key, description.trimmed()}, 10000, false);
    return res.ok;
}

RemovalCheckResult WorktreeService::inspectRemovalSafety(const WorktreeInfo &worktree) {
    RemovalCheckResult check;
    check.isMainWorktree = worktree.isMainWorktree;
    check.existsOnDisk = QDir(worktree.path).exists();
    if (!check.existsOnDisk || check.isMainWorktree) {
        return check;
    }

    const auto statusRes = GitRunner::run(worktree.path, {QStringLiteral("status"), QStringLiteral("--porcelain")});
    if (statusRes.ok) {
        for (const QString &line : statusRes.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (!line.trimmed().isEmpty()) {
                check.dirtyFiles.append(line);
            }
        }
    }

    auto upstreamRes = GitRunner::run(worktree.path, {
        QStringLiteral("rev-list"),
        QStringLiteral("--oneline"),
        QStringLiteral("@{u}..HEAD")
    });
    if (upstreamRes.ok) {
        for (const QString &line : upstreamRes.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (!line.trimmed().isEmpty()) {
                check.unpushedCommits.append(line.trimmed());
            }
        }
    } else if (worktree.mergedIntoBranches.isEmpty()
               && !worktree.baseBranch.isEmpty()
               && worktree.branch != worktree.baseBranch) {
        auto baseRes = GitRunner::run(worktree.path, {
            QStringLiteral("rev-list"),
            QStringLiteral("--oneline"),
            worktree.baseBranch + QStringLiteral("..HEAD")
        });
        if (baseRes.ok) {
            for (const QString &line : baseRes.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                if (!line.trimmed().isEmpty()) {
                    check.unpushedCommits.append(line.trimmed());
                }
            }
        }
    }

    const auto subRes = GitRunner::run(worktree.path, {QStringLiteral("submodule"), QStringLiteral("status")});
    if (subRes.ok) {
        const QDir wtDir(worktree.path);
        for (const QString &rawLine : subRes.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (rawLine.size() < 2) {
                continue;
            }
            const QChar prefix = rawLine.at(0);
            const QString rest = rawLine.mid(1).trimmed();
            const QStringList parts = rest.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (parts.size() < 2) {
                continue;
            }
            const QString subRelPath = parts.at(1);
            check.submodules.append(subRelPath);

            // '-' means uninitialized submodule
            if (prefix == QLatin1Char('-')) {
                continue;
            }
            const QString subFullPath = wtDir.filePath(subRelPath);
            if (!QDir(subFullPath).exists()) {
                continue;
            }

            const auto subStatus = GitRunner::run(subFullPath, {QStringLiteral("status"), QStringLiteral("--porcelain")});
            if (subStatus.ok) {
                for (const QString &sLine : subStatus.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                    if (!sLine.trimmed().isEmpty()) {
                        check.submoduleRisks.append(QStringLiteral("子模块 %1 未提交: %2").arg(subRelPath, sLine.trimmed()));
                    }
                }
            }

            const auto subUnpushed = GitRunner::run(subFullPath, {
                QStringLiteral("rev-list"),
                QStringLiteral("--oneline"),
                QStringLiteral("@{u}..HEAD")
            });
            if (subUnpushed.ok) {
                for (const QString &uLine : subUnpushed.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                    if (!uLine.trimmed().isEmpty()) {
                        check.submoduleRisks.append(QStringLiteral("子模块 %1 未推送: %2").arg(subRelPath, uLine.trimmed()));
                    }
                }
            }
        }
    }

    return check;
}

QString WorktreeService::computeRecycleTargetPreview(
    const QString &recycleDir,
    const QString &repoName,
    const QString &branchName
) {
    const QString base = recycleDir.trimmed();
    const QString safeRepo = slugifyBranch(repoName);
    const QString safeBranch = slugifyBranch(branchName);
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    return QDir::cleanPath(base + QLatin1Char('/') + safeRepo + QStringLiteral("__") + safeBranch + QStringLiteral("__") + stamp);
}

int WorktreeService::countRecycledItems(const QString &recycleDir) {
    const QDir dir(recycleDir.trimmed());
    if (!dir.exists()) {
        return 0;
    }
    return dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot).size();
}

OperationResult WorktreeService::recycleWorktree(
    const WorktreeInfo &worktree,
    const QString &recycleDir,
    bool force,
    bool deleteLocalBranch,
    MetadataStore *store
) {
    OperationResult result;
    if (worktree.isMainWorktree) {
        result.message = QStringLiteral("禁止回收主仓库工作树");
        return result;
    }
    if (recycleDir.trimmed().isEmpty()) {
        result.message = QStringLiteral("未配置 Worktree 回收目录");
        return result;
    }

    // 二次核验：目标路径必须是主仓库当前登记的非主关联工作树
    const auto listRes = GitRunner::run(worktree.repoPath, {
        QStringLiteral("worktree"),
        QStringLiteral("list"),
        QStringLiteral("--porcelain")
    });
    if (!listRes.ok) {
        result.message = QStringLiteral("无法校验主仓库 worktree 列表: ") + listRes.errorSummary();
        return result;
    }
    const QList<WorktreeInfo> registered = RepoScanner::parseWorktreeListPorcelain(listRes.stdoutText, worktree.repoName);
    const QString targetCanonical = GitRunner::canonicalPath(worktree.path);
    bool verifiedLinked = false;
    bool isLocked = worktree.isLocked;
    for (const auto &item : registered) {
        if (item.path == targetCanonical) {
            if (item.isMainWorktree) {
                result.message = QStringLiteral("禁止回收主仓库工作树");
                return result;
            }
            verifiedLinked = true;
            isLocked = item.isLocked;
            break;
        }
    }
    if (!verifiedLinked) {
        result.message = QStringLiteral("未在主仓库中找到该 worktree 登记记录，已中止移动");
        return result;
    }

    const RemovalCheckResult safety = inspectRemovalSafety(worktree);
    if (!force && safety.hasRisks()) {
        result.message = QStringLiteral("工作树存在未提交改动或未推送提交，已阻止移入回收目录");
        return result;
    }

    if (isLocked) {
        GitRunner::run(worktree.repoPath, {QStringLiteral("worktree"), QStringLiteral("unlock"), targetCanonical}, 15000, false);
    }

    if (safety.existsOnDisk) {
        const QString cleanRecycleRoot = QDir::cleanPath(recycleDir.trimmed());
        if (!QDir().mkpath(cleanRecycleRoot)) {
            result.message = QStringLiteral("无法创建回收目录: ") + cleanRecycleRoot;
            return result;
        }

        const QString baseTarget = computeRecycleTargetPreview(cleanRecycleRoot, worktree.repoName, worktree.branch);
        QString dstPath = baseTarget;
        int suffix = 2;
        while (QFileInfo::exists(dstPath)) {
            dstPath = baseTarget + QStringLiteral("_%1").arg(suffix++);
        }

        bool moved = QDir().rename(targetCanonical, dstPath);
        if (!moved) {
            // 跨文件系统兜底，使用系统 mv 完整迁移（不删除源文件直到移动成功）
            QProcess mvProc;
            mvProc.start(QStringLiteral("/bin/mv"), {QStringLiteral("--"), targetCanonical, dstPath});
            if (mvProc.waitForStarted(5000) && mvProc.waitForFinished(120000)) {
                moved = (mvProc.exitStatus() == QProcess::NormalExit && mvProc.exitCode() == 0 && QDir(dstPath).exists());
            }
            if (!moved) {
                const QString err = QString::fromUtf8(mvProc.readAllStandardError()).trimmed();
                result.message = QStringLiteral("移动到回收目录失败: ") + (err.isEmpty() ? dstPath : err);
                return result;
            }
        }
        result.recycledPath = dstPath;
    }

    const auto pruneRes = GitRunner::run(worktree.repoPath, {QStringLiteral("worktree"), QStringLiteral("prune")}, 15000, false);
    if (!pruneRes.ok) {
        result.warnings.append(QStringLiteral("目录已移入回收站，但 git worktree prune 返回提示: ") + pruneRes.errorSummary());
    }

    if (deleteLocalBranch && !worktree.isDetached && !worktree.branch.isEmpty()
        && worktree.branch != worktree.baseBranch) {
        const QString flag = force ? QStringLiteral("-D") : QStringLiteral("-d");
        const auto brRes = GitRunner::run(
            worktree.repoPath,
            {QStringLiteral("branch"), flag, worktree.branch},
            15000,
            false
        );
        if (!brRes.ok) {
            result.warnings.append(QStringLiteral("工作树已移入回收目录，但删除本地分支失败: ") + brRes.errorSummary());
        }
    }

    if (store != nullptr) {
        store->deleteWorktreeMeta(worktree.path);
    }

    result.ok = true;
    result.message = QStringLiteral("已移入回收目录");
    return result;
}

OperationResult WorktreeService::pruneWorktrees(const QString &repoPath) {
    OperationResult result;
    const auto res = GitRunner::run(repoPath, {QStringLiteral("worktree"), QStringLiteral("prune")}, 15000, false);
    result.ok = res.ok;
    result.message = res.ok ? QStringLiteral("Worktree 元数据清理完成") : res.errorSummary();
    return result;
}

} // namespace wt
