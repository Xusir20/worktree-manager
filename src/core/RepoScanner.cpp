#include "core/RepoScanner.h"

#include "core/GitRunner.h"
#include "core/IdeLauncher.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QtConcurrent>

#include <algorithm>
#include <climits>

namespace wt {

namespace {

const QSet<QString> &ignoredDirNames() {
    static const QSet<QString> dirs = {
        QStringLiteral(".git"),
        QStringLiteral(".idea"),
        QStringLiteral(".vscode"),
        QStringLiteral(".venv"),
        QStringLiteral("venv"),
        QStringLiteral("node_modules"),
        QStringLiteral("build"),
        QStringLiteral("dist"),
        QStringLiteral("target"),
        QStringLiteral("__pycache__"),
        QStringLiteral("Pods"),
        QStringLiteral("vendor"),
        QStringLiteral(".cache"),
        QStringLiteral(".gradle")
    };
    return dirs;
}

bool isPathInsideAny(const QString &path, const QStringList &excludedCanonicalDirs) {
    const QString clean = GitRunner::canonicalPath(path);
    for (const QString &ex : excludedCanonicalDirs) {
        if (ex.isEmpty()) {
            continue;
        }
        if (clean == ex || clean.startsWith(ex + QLatin1Char('/'))) {
            return true;
        }
    }
    return false;
}

void collectGitDirsRecursive(
    const QString &dirPath,
    int depth,
    int maxDepth,
    const QStringList &excludedCanonicalDirs,
    QStringList &candidateDirs
) {
    QDir dir(dirPath);
    if (!dir.exists() || isPathInsideAny(dirPath, excludedCanonicalDirs)) {
        return;
    }

    if (QFileInfo::exists(dir.filePath(QStringLiteral(".git")))) {
        candidateDirs.append(dir.absolutePath());
        return;
    }

    if (depth >= maxDepth) {
        return;
    }

    const QFileInfoList entries = dir.entryInfoList(
        QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks
    );
    for (const QFileInfo &entry : entries) {
        const QString name = entry.fileName();
        if (name.startsWith(QLatin1Char('.')) || ignoredDirNames().contains(name)) {
            continue;
        }
        collectGitDirsRecursive(entry.absoluteFilePath(), depth + 1, maxDepth, excludedCanonicalDirs, candidateDirs);
    }
}

QString resolveMainRepoPath(const QString &candidateDir) {
    const auto res = GitRunner::run(candidateDir, {QStringLiteral("worktree"), QStringLiteral("list"), QStringLiteral("--porcelain")});
    if (!res.ok) {
        return {};
    }
    const QStringList lines = res.stdoutText.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (line.startsWith(QStringLiteral("worktree "))) {
            const QString rawPath = line.mid(9).trimmed();
            return GitRunner::canonicalPath(rawPath);
        }
    }
    return GitRunner::canonicalPath(candidateDir);
}

QString detectDefaultBranch(const QString &repoPath, const QString &fallbackBranch) {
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
    return fallbackBranch;
}

struct IntegrationBranchGroup {
    QString baseName;
    QString localRef;  // e.g. "develop"
    QString remoteRef; // e.g. "origin/develop"
};

bool isIntegrationBranchName(const QString &shortName, const QString &defaultBranch) {
    if (shortName.isEmpty()) {
        return false;
    }
    if (!defaultBranch.isEmpty() && shortName == defaultBranch) {
        return true;
    }
    if (shortName == QStringLiteral("main")
        || shortName == QStringLiteral("master")
        || shortName == QStringLiteral("develop")
        || shortName == QStringLiteral("dev")) {
        return true;
    }
    return shortName.startsWith(QStringLiteral("release/"));
}

int branchPriority(const QString &branch, const QString &defaultBranch) {
    if (!defaultBranch.isEmpty() && branch == defaultBranch) return 0;
    if (branch == QStringLiteral("main")) return 1;
    if (branch == QStringLiteral("master")) return 2;
    if (branch == QStringLiteral("develop") || branch == QStringLiteral("dev")) return 3;
    if (branch.startsWith(QStringLiteral("release/"))) return 4;
    return 5;
}

QSet<QString> listRemoteBranches(const QString &repoPath) {
    QSet<QString> remotes;
    const auto res = GitRunner::run(repoPath, {
        QStringLiteral("for-each-ref"),
        QStringLiteral("--format=%(refname:short)"),
        QStringLiteral("refs/remotes")
    });
    if (!res.ok) {
        return remotes;
    }
    for (const QString &line : res.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString name = line.trimmed();
        if (!name.isEmpty() && !name.endsWith(QStringLiteral("/HEAD"))) {
            remotes.insert(name);
        }
    }
    return remotes;
}

QList<IntegrationBranchGroup> collectIntegrationBranches(
    const QString &repoPath,
    const QString &defaultBranch,
    const QSet<QString> &remoteBranches
) {
    QHash<QString, IntegrationBranchGroup> groups;

    const auto localRes = GitRunner::run(repoPath, {
        QStringLiteral("for-each-ref"),
        QStringLiteral("--format=%(refname:short)"),
        QStringLiteral("refs/heads")
    });
    if (localRes.ok) {
        for (const QString &line : localRes.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            const QString name = line.trimmed();
            if (isIntegrationBranchName(name, defaultBranch)) {
                auto &g = groups[name];
                g.baseName = name;
                g.localRef = name;
            }
        }
    }

    for (const QString &remoteRef : remoteBranches) {
        if (!remoteRef.startsWith(QStringLiteral("origin/"))) {
            continue;
        }
        const QString shortName = remoteRef.mid(7);
        if (isIntegrationBranchName(shortName, defaultBranch)) {
            auto &g = groups[shortName];
            g.baseName = shortName;
            g.remoteRef = remoteRef;
        }
    }

    QList<IntegrationBranchGroup> list = groups.values();
    std::sort(list.begin(), list.end(), [&](const IntegrationBranchGroup &a, const IntegrationBranchGroup &b) {
        const int pa = branchPriority(a.baseName, defaultBranch);
        const int pb = branchPriority(b.baseName, defaultBranch);
        if (pa != pb) return pa < pb;
        return a.baseName.toLower() < b.baseName.toLower();
    });
    return list;
}

const QSet<QString> &getFirstParentCommits(
    const QString &repoPath,
    const QString &refName,
    QHash<QString, QSet<QString>> &cache
) {
    auto it = cache.find(refName);
    if (it != cache.end()) {
        return it.value();
    }
    QSet<QString> commits;
    const auto res = GitRunner::run(repoPath, {
        QStringLiteral("rev-list"),
        QStringLiteral("--first-parent"),
        refName
    });
    if (res.ok) {
        for (const QString &line : res.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            const QString sha = line.trimmed();
            if (!sha.isEmpty()) {
                commits.insert(sha);
            }
        }
    }
    return cache.insert(refName, commits).value();
}

// 保留空位：分支 HEAD 来源判定已提取为 RepoScanner::inspectBranchHeadProvenance 供多处复用

bool isCoreTrunkBranch(const QString &branchName) {
    return branchName == QStringLiteral("main")
        || branchName == QStringLiteral("master")
        || branchName == QStringLiteral("develop")
        || branchName == QStringLiteral("dev");
}

QString extractCreatedFromReflog(const QString &repoPath, const QString &branchName) {
    if (branchName.isEmpty()) {
        return {};
    }
    const auto res = GitRunner::run(repoPath, {
        QStringLiteral("reflog"),
        QStringLiteral("show"),
        QStringLiteral("--format=%gs"),
        QStringLiteral("refs/heads/") + branchName
    });
    if (!res.ok) {
        return {};
    }
    const QStringList lines = res.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.isEmpty()) {
        return {};
    }
    const QString oldest = lines.last().trimmed();
    static const QString prefix = QStringLiteral("branch: Created from ");
    if (!oldest.startsWith(prefix)) {
        return {};
    }
    const QString ref = oldest.mid(prefix.size()).trimmed();
    if (ref.isEmpty() || ref == QStringLiteral("HEAD")) {
        return {};
    }
    static const QRegularExpression hexShaRe(QStringLiteral("^[0-9a-fA-F]{7,40}$"));
    if (hexShaRe.match(ref).hasMatch()) {
        return {};
    }
    return ref;
}

QString inferNearestBaseBranch(
    const QString &repoPath,
    const WorktreeInfo &wt,
    const QList<IntegrationBranchGroup> &integrationGroups,
    const QString &defaultBranch
) {
    if (wt.fullHeadCommit.isEmpty()) {
        return {};
    }

    struct CandidateScore {
        QString refName;
        int ahead = INT_MAX;
        int behind = INT_MAX;
        int priority = 99;
        bool isRemote = false;
    };

    CandidateScore best;
    auto evaluateCandidate = [&](const QString &refName, const QString &baseName, bool isRemote) {
        if (refName.isEmpty()) {
            return;
        }
        if (!wt.isDetached && (refName == wt.branch || refName == QStringLiteral("origin/") + wt.branch)) {
            return;
        }
        const auto res = GitRunner::run(repoPath, {
            QStringLiteral("rev-list"),
            QStringLiteral("--left-right"),
            QStringLiteral("--count"),
            refName + QStringLiteral("...") + wt.fullHeadCommit
        });
        if (!res.ok) {
            return;
        }
        const QStringList parts = res.stdoutText.trimmed().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (parts.size() != 2) {
            return;
        }
        const int behind = parts.at(0).toInt();
        const int ahead = parts.at(1).toInt();
        const int prio = branchPriority(baseName, defaultBranch);

        const bool better = best.refName.isEmpty()
            || (ahead < best.ahead)
            || (ahead == best.ahead && behind < best.behind)
            || (ahead == best.ahead && behind == best.behind && prio < best.priority)
            || (ahead == best.ahead && behind == best.behind && prio == best.priority && !isRemote && best.isRemote);
        if (better) {
            best = {refName, ahead, behind, prio, isRemote};
        }
    };

    for (const auto &g : integrationGroups) {
        evaluateCandidate(g.localRef, g.baseName, false);
        evaluateCandidate(g.remoteRef, g.baseName, true);
    }
    return best.refName;
}

QString resolveParentBaseBranch(
    const QString &repoPath,
    const WorktreeInfo &wt,
    const QString &metaCreatedFrom,
    const QList<IntegrationBranchGroup> &integrationGroups,
    const QString &defaultBranch
) {
    if (wt.isBare || wt.isDetached || wt.branch.isEmpty() || isCoreTrunkBranch(wt.branch)) {
        return {};
    }

    // 1. 本工具新建时持久化的基准分支
    if (!metaCreatedFrom.trimmed().isEmpty()) {
        return metaCreatedFrom.trimmed();
    }

    // 2. 分支最早 reflog 记录的 Created from <分支>
    const QString reflogBase = extractCreatedFromReflog(repoPath, wt.branch);
    if (!reflogBase.isEmpty()) {
        return reflogBase;
    }

    // 3. 切自远端基线分支时自动继承的不同名 upstream
    if (!wt.upstreamBranch.isEmpty() && !wt.upstreamBranch.endsWith(QLatin1Char('/') + wt.branch)) {
        return wt.upstreamBranch;
    }

    // 4. 提交图最近分叉点推断
    return inferNearestBaseBranch(repoPath, wt, integrationGroups, defaultBranch);
}

QStringList findMergedTargetBranches(
    const QString &repoPath,
    const WorktreeInfo &wt,
    const QList<IntegrationBranchGroup> &integrationGroups,
    QHash<QString, QSet<QString>> &firstParentCache
) {
    if (wt.isMainWorktree || wt.isBare || wt.fullHeadCommit.isEmpty()) {
        return {};
    }

    RepoScanner::BranchHeadProvenance provenance;
    if (!wt.isDetached) {
        provenance = RepoScanner::inspectBranchHeadProvenance(repoPath, wt.branch, wt.fullHeadCommit);
        // 停留在初始切出基线或刚被 reset/checkout/空 rebase 到基线的分支绝不误判为已合入
        if (provenance.staysAtCreatedBase || provenance.latestIsResetOrCheckout) {
            return {};
        }
    }

    auto isAncestorOfRef = [&](const QString &targetRef) -> bool {
        if (targetRef.isEmpty()) {
            return false;
        }
        if (!wt.isDetached && (targetRef == wt.branch || targetRef == QStringLiteral("origin/") + wt.branch)) {
            return false;
        }
        return GitRunner::run(repoPath, {
            QStringLiteral("merge-base"),
            QStringLiteral("--is-ancestor"),
            wt.fullHeadCommit,
            targetRef
        }).ok;
    };

    struct AncestorMatch {
        int groupIndex = -1;
        bool inLocal = false;
        bool inRemote = false;
    };

    QList<AncestorMatch> matches;
    QStringList ancestorRefs;
    for (int i = 0; i < integrationGroups.size(); ++i) {
        const auto &g = integrationGroups.at(i);
        const bool inLocal = isAncestorOfRef(g.localRef);
        const bool inRemote = isAncestorOfRef(g.remoteRef);
        if (inLocal || inRemote) {
            matches.append({i, inLocal, inRemote});
            if (inLocal) ancestorRefs.append(g.localRef);
            if (inRemote) ancestorRefs.append(g.remoteRef);
        }
    }
    if (matches.isEmpty()) {
        return {};
    }

    // 若当前 HEAD 位于“任意”集成分支的 first-parent 主线上（如从 release/* 切出，而该 release/* 曾被合并到 develop），
    // 则不能仅凭其在另一条分支的非 first-parent 侧链就判为已合入，必须证明该提交确实是本分支提交出来的（Fast-Forward 合并）。
    bool onAnyIntegrationFirstParent = false;
    for (const QString &ref : ancestorRefs) {
        const QSet<QString> &firstParents = getFirstParentCommits(repoPath, ref, firstParentCache);
        if (firstParents.contains(wt.fullHeadCommit)) {
            onAnyIntegrationFirstParent = true;
            break;
        }
    }

    if (onAnyIntegrationFirstParent && (wt.isDetached || !provenance.headCreatedByBranchCommit)) {
        return {};
    }

    QStringList results;
    for (const auto &m : matches) {
        const auto &g = integrationGroups.at(m.groupIndex);
        if (m.inLocal && m.inRemote) {
            results.append(g.baseName + QStringLiteral(" (本地+远端)"));
        } else if (m.inRemote) {
            results.append(g.remoteRef + QStringLiteral(" (远端)"));
        } else if (m.inLocal) {
            results.append(g.baseName + QStringLiteral(" (本地)"));
        }
    }
    return results;
}

QString extractPorcelainV2Path(const QString &line) {
    if (line.startsWith(QStringLiteral("? "))) {
        return line.mid(2).trimmed();
    }

    int spacesBeforePath = 0;
    bool stripTabSuffix = false;
    if (line.startsWith(QStringLiteral("1 "))) {
        spacesBeforePath = 8;
    } else if (line.startsWith(QStringLiteral("2 "))) {
        spacesBeforePath = 9;
        stripTabSuffix = true;
    } else if (line.startsWith(QStringLiteral("u "))) {
        spacesBeforePath = 10;
    } else {
        return {};
    }

    int pos = 0;
    int seenSpaces = 0;
    while (pos < line.size() && seenSpaces < spacesBeforePath) {
        if (line.at(pos) == QLatin1Char(' ')) {
            ++seenSpaces;
        }
        ++pos;
    }
    if (seenSpaces < spacesBeforePath || pos >= line.size()) {
        return {};
    }

    QString path = line.mid(pos);
    if (stripTabSuffix) {
        const int tabPos = path.indexOf(QLatin1Char('\t'));
        if (tabPos >= 0) {
            path = path.left(tabPos);
        }
    }
    return path.trimmed();
}

void enrichWorktreeGitStatus(WorktreeInfo &wt) {
    if (wt.isBare || !QDir(wt.path).exists()) {
        return;
    }

    QDateTime latestDirtyMtime;
    const QDir wtDir(wt.path);
    int checkedDirtyFiles = 0;
    constexpr int kMaxDirtyMtimeChecks = 200;

    auto recordDirtyFileMtime = [&](const QString &line) {
        if (checkedDirtyFiles >= kMaxDirtyMtimeChecks) {
            return;
        }
        const QString relPath = extractPorcelainV2Path(line);
        if (relPath.isEmpty()) {
            return;
        }
        const QFileInfo fi(wtDir.filePath(relPath));
        if (fi.exists()) {
            const QDateTime mtime = fi.lastModified();
            if (mtime.isValid() && (!latestDirtyMtime.isValid() || mtime > latestDirtyMtime)) {
                latestDirtyMtime = mtime;
            }
        }
        ++checkedDirtyFiles;
    };

    const auto statusRes = GitRunner::run(wt.path, {
        QStringLiteral("status"),
        QStringLiteral("--porcelain=v2"),
        QStringLiteral("--branch")
    });
    if (statusRes.ok) {
        const QStringList lines = statusRes.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &line : lines) {
            if (line.startsWith(QStringLiteral("# branch.upstream "))) {
                wt.hasUpstream = true;
                wt.upstreamBranch = line.mid(18).trimmed();
            } else if (line.startsWith(QStringLiteral("# branch.ab "))) {
                const QStringList parts = line.mid(12).split(QLatin1Char(' '), Qt::SkipEmptyParts);
                for (const QString &p : parts) {
                    if (p.startsWith(QLatin1Char('+'))) {
                        wt.aheadCount = p.mid(1).toInt();
                    } else if (p.startsWith(QLatin1Char('-'))) {
                        wt.behindCount = p.mid(1).toInt();
                    }
                }
            } else if (line.startsWith(QStringLiteral("1 ")) || line.startsWith(QStringLiteral("2 "))) {
                if (line.size() >= 4) {
                    const QChar x = line.at(2);
                    const QChar y = line.at(3);
                    if (x != QLatin1Char('.')) {
                        ++wt.stagedCount;
                    }
                    if (y != QLatin1Char('.')) {
                        ++wt.modifiedCount;
                    }
                }
                recordDirtyFileMtime(line);
            } else if (line.startsWith(QStringLiteral("u "))) {
                ++wt.modifiedCount;
                recordDirtyFileMtime(line);
            } else if (line.startsWith(QStringLiteral("? "))) {
                ++wt.untrackedCount;
                recordDirtyFileMtime(line);
            }
        }
    }

    const auto logRes = GitRunner::run(wt.path, {
        QStringLiteral("log"),
        QStringLiteral("-1"),
        QStringLiteral("--format=%ct%x1f%s")
    });
    if (logRes.ok) {
        const QString trimmed = logRes.stdoutText.trimmed();
        const int sep = trimmed.indexOf(QLatin1Char('\x1f'));
        if (sep > 0) {
            const qint64 epoch = trimmed.left(sep).toLongLong();
            if (epoch > 0) {
                wt.lastCommitTime = QDateTime::fromSecsSinceEpoch(epoch);
            }
            wt.lastCommitSubject = trimmed.mid(sep + 1).trimmed();
        }
    }

    wt.lastModifiedTime = wt.lastCommitTime;
    if (latestDirtyMtime.isValid() && (!wt.lastModifiedTime.isValid() || latestDirtyMtime > wt.lastModifiedTime)) {
        wt.lastModifiedTime = latestDirtyMtime;
    }
    if (!wt.lastModifiedTime.isValid()) {
        wt.lastModifiedTime = QFileInfo(wt.path).lastModified();
    }
}

} // namespace

RepoScanner::BranchHeadProvenance RepoScanner::inspectBranchHeadProvenance(
    const QString &repoPath,
    const QString &branchName,
    const QString &fullHeadSha
) {
    BranchHeadProvenance out;
    if (branchName.isEmpty() || fullHeadSha.isEmpty()) {
        return out;
    }

    const auto res = GitRunner::run(repoPath, {
        QStringLiteral("reflog"),
        QStringLiteral("show"),
        QStringLiteral("--format=%H%x1f%gs"),
        QStringLiteral("refs/heads/") + branchName
    });
    if (!res.ok) {
        return out;
    }

    const QStringList lines = res.stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.isEmpty()) {
        return out;
    }
    out.hasReflog = true;

    auto parseEntry = [](const QString &raw, QString &shaOut, QString &actionOut) -> bool {
        const QString trimmed = raw.trimmed();
        const int sep = trimmed.indexOf(QLatin1Char('\x1f'));
        if (sep <= 0) {
            return false;
        }
        shaOut = trimmed.left(sep).trimmed();
        actionOut = trimmed.mid(sep + 1).trimmed().toLower();
        return !shaOut.isEmpty();
    };

    QString oldestSha;
    QString oldestAction;
    if (parseEntry(lines.last(), oldestSha, oldestAction)) {
        const bool isSingleInitialCommit = (lines.size() == 1 && oldestAction.startsWith(QStringLiteral("commit (initial)")));
        if (!isSingleInitialCommit && oldestSha == fullHeadSha) {
            out.staysAtCreatedBase = true;
        }
    }

    QString latestSha;
    QString latestAction;
    if (!parseEntry(lines.first(), latestSha, latestAction) || latestSha != fullHeadSha) {
        return out;
    }

    if (latestAction.startsWith(QStringLiteral("reset:"))
        || latestAction.startsWith(QStringLiteral("checkout:"))
        || latestAction.startsWith(QStringLiteral("branch:"))) {
        out.latestIsResetOrCheckout = true;
        return out;
    }

    if (latestAction.startsWith(QStringLiteral("commit"))
        || latestAction.startsWith(QStringLiteral("cherry-pick"))) {
        out.headCreatedByBranchCommit = !out.staysAtCreatedBase;
        return out;
    }

    if (latestAction.startsWith(QStringLiteral("rebase"))) {
        if (latestAction.startsWith(QStringLiteral("rebase (start)"))
            || latestAction.startsWith(QStringLiteral("rebase (abort)"))) {
            out.latestIsResetOrCheckout = true;
            return out;
        }
        static const QRegularExpression ontoRe(QStringLiteral(R"(\bonto\s+([0-9a-f]{7,40})\b)"));
        const QRegularExpressionMatch m = ontoRe.match(latestAction);
        if (m.hasMatch()) {
            const QString ontoSha = m.captured(1);
            if (fullHeadSha.startsWith(ontoSha, Qt::CaseInsensitive)) {
                out.latestIsResetOrCheckout = true;
                return out;
            }
        }
        out.headCreatedByBranchCommit = !out.staysAtCreatedBase;
        return out;
    }

    return out;
}

QStringList RepoScanner::discoverRepoRoots(
    const QStringList &scanRoots,
    int maxDepth,
    const QStringList &excludedDirs
) {
    QStringList excludedCanonical;
    for (const QString &ex : excludedDirs) {
        if (!ex.trimmed().isEmpty()) {
            excludedCanonical.append(GitRunner::canonicalPath(ex.trimmed()));
        }
    }

    QStringList candidateDirs;
    for (const QString &root : scanRoots) {
        const QString trimmed = root.trimmed();
        if (!trimmed.isEmpty() && QDir(trimmed).exists()) {
            collectGitDirsRecursive(trimmed, 0, maxDepth, excludedCanonical, candidateDirs);
        }
    }

    QSet<QString> uniqueMainRepos;
    QStringList result;
    for (const QString &candidate : candidateDirs) {
        const QString mainRepo = resolveMainRepoPath(candidate);
        if (!mainRepo.isEmpty() && !uniqueMainRepos.contains(mainRepo)) {
            uniqueMainRepos.insert(mainRepo);
            result.append(mainRepo);
        }
    }

    std::sort(result.begin(), result.end(), [](const QString &a, const QString &b) {
        return QFileInfo(a).fileName().toLower() < QFileInfo(b).fileName().toLower();
    });
    return result;
}

QList<WorktreeInfo> RepoScanner::parseWorktreeListPorcelain(const QString &output, const QString &repoName) {
    QList<WorktreeInfo> list;
    const QStringList lines = output.split(QLatin1Char('\n'));

    WorktreeInfo current;
    bool inBlock = false;
    QString mainPath;

    auto flushCurrent = [&]() {
        if (!inBlock || current.path.isEmpty()) {
            return;
        }
        current.path = GitRunner::canonicalPath(current.path);
        if (list.isEmpty()) {
            current.isMainWorktree = true;
            mainPath = current.path;
        }
        current.repoPath = mainPath;
        current.repoName = repoName;
        if (current.branch.isEmpty()) {
            if (current.isBare) {
                current.branch = QStringLiteral("(bare)");
            } else if (current.isDetached) {
                current.branch = QStringLiteral("(detached)");
            }
        }
        list.append(current);
        current = WorktreeInfo{};
        inBlock = false;
    };

    for (const QString &rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty()) {
            flushCurrent();
            continue;
        }
        if (line.startsWith(QStringLiteral("worktree "))) {
            flushCurrent();
            inBlock = true;
            current.path = line.mid(9).trimmed();
        } else if (line.startsWith(QStringLiteral("HEAD "))) {
            const QString fullSha = line.mid(5).trimmed();
            current.fullHeadCommit = fullSha;
            current.headCommit = fullSha.left(8);
        } else if (line.startsWith(QStringLiteral("branch "))) {
            QString ref = line.mid(7).trimmed();
            if (ref.startsWith(QStringLiteral("refs/heads/"))) {
                ref = ref.mid(11);
            }
            current.branch = ref;
        } else if (line == QStringLiteral("bare")) {
            current.isBare = true;
        } else if (line == QStringLiteral("detached")) {
            current.isDetached = true;
        } else if (line == QStringLiteral("locked") || line.startsWith(QStringLiteral("locked "))) {
            current.isLocked = true;
        } else if (line == QStringLiteral("prunable") || line.startsWith(QStringLiteral("prunable "))) {
            current.isPrunable = true;
        }
    }
    flushCurrent();

    return list;
}

ProjectInfo RepoScanner::inspectProject(
    const QString &repoRoot,
    const QHash<QString, WorktreeMeta> &metaMap,
    const QHash<QString, ProjectConfig> &projectConfigMap,
    const QList<IdeInfo> &installedIdes
) {
    ProjectInfo project;
    project.mainRepoPath = GitRunner::canonicalPath(repoRoot);
    project.name = QFileInfo(project.mainRepoPath).fileName();
    project.inferredIdeId = IdeLauncher::inferIdeForRepo(project.mainRepoPath, installedIdes);
    project.syncFiles = {QStringLiteral(".env"), QStringLiteral(".env.local")};
    project.syncMode = QStringLiteral("copy");

    if (projectConfigMap.contains(project.mainRepoPath)) {
        const auto &cfg = projectConfigMap.value(project.mainRepoPath);
        project.preferredIdeId = cfg.preferredIdeId;
        project.syncFiles = cfg.syncFiles;
        project.syncMode = cfg.syncMode;
        project.note = cfg.note;
    }

    const auto wtRes = GitRunner::run(project.mainRepoPath, {
        QStringLiteral("worktree"),
        QStringLiteral("list"),
        QStringLiteral("--porcelain")
    });
    if (!wtRes.ok) {
        return project;
    }

    project.worktrees = parseWorktreeListPorcelain(wtRes.stdoutText, project.name);
    const QString fallbackBranch = project.worktrees.isEmpty() ? QString() : project.worktrees.first().branch;
    project.defaultBranch = detectDefaultBranch(project.mainRepoPath, fallbackBranch);

    const QSet<QString> remoteBranches = listRemoteBranches(project.mainRepoPath);
    const QList<IntegrationBranchGroup> integrationGroups = collectIntegrationBranches(
        project.mainRepoPath,
        project.defaultBranch,
        remoteBranches
    );
    QHash<QString, QSet<QString>> firstParentCache;

    for (auto &wt : project.worktrees) {
        wt.baseBranch = project.defaultBranch;
        enrichWorktreeGitStatus(wt);

        // 严格识别远端同名分支（避免把基于 origin/develop 切分支自动继承的 upstream 误判为已推远端）
        if (!wt.isDetached && !wt.isBare && !wt.branch.isEmpty()) {
            const QString suffix = QLatin1Char('/') + wt.branch;
            if (!wt.upstreamBranch.isEmpty() && wt.upstreamBranch.endsWith(suffix)) {
                wt.remoteBranch = wt.upstreamBranch;
            } else {
                const QString sameNameRemote = QStringLiteral("origin/") + wt.branch;
                if (remoteBranches.contains(sameNameRemote)) {
                    wt.remoteBranch = sameNameRemote;
                } else {
                    for (const QString &rem : remoteBranches) {
                        if (rem.endsWith(suffix)) {
                            wt.remoteBranch = rem;
                            break;
                        }
                    }
                }
            }

            if (!wt.remoteBranch.isEmpty() && wt.remoteBranch != wt.upstreamBranch) {
                wt.aheadCount = 0;
                wt.behindCount = 0;
                const auto abRes = GitRunner::run(project.mainRepoPath, {
                    QStringLiteral("rev-list"),
                    QStringLiteral("--left-right"),
                    QStringLiteral("--count"),
                    wt.remoteBranch + QStringLiteral("...") + wt.branch
                });
                if (abRes.ok) {
                    const QStringList parts = abRes.stdoutText.trimmed().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
                    if (parts.size() == 2) {
                        wt.behindCount = parts.at(0).toInt();
                        wt.aheadCount = parts.at(1).toInt();
                    }
                }
            } else if (wt.remoteBranch.isEmpty()) {
                wt.aheadCount = 0;
                wt.behindCount = 0;
            }
        }

        if (!wt.isMainWorktree && !wt.isBare) {
            wt.mergedIntoBranches = findMergedTargetBranches(
                project.mainRepoPath,
                wt,
                integrationGroups,
                firstParentCache
            );
        }

        if (!wt.isDetached && !wt.isBare && !wt.branch.isEmpty()) {
            const auto descRes = GitRunner::run(project.mainRepoPath, {
                QStringLiteral("config"),
                QStringLiteral("--get"),
                QStringLiteral("branch.") + wt.branch + QStringLiteral(".description")
            });
            if (descRes.ok) {
                wt.gitDescription = descRes.stdoutText.trimmed();
            }
        }

        QString metaCreatedFrom;
        if (metaMap.contains(wt.path)) {
            const auto &meta = metaMap.value(wt.path);
            wt.note = meta.note;
            wt.status = meta.status;
            wt.lastOpenedAt = meta.lastOpenedAt;
            metaCreatedFrom = meta.createdFromBranch;
        }

        wt.parentBaseBranch = resolveParentBaseBranch(
            project.mainRepoPath,
            wt,
            metaCreatedFrom,
            integrationGroups,
            project.defaultBranch
        );
    }

    return project;
}

QList<ProjectInfo> RepoScanner::scanAllProjects(
    const QStringList &scanRoots,
    const QHash<QString, WorktreeMeta> &metaMap,
    const QHash<QString, ProjectConfig> &projectConfigMap,
    const QList<IdeInfo> &installedIdes,
    const QStringList &excludedDirs,
    const QStringList &manualProjectPaths
) {
    QStringList excludedCanonical;
    for (const QString &ex : excludedDirs) {
        if (!ex.trimmed().isEmpty()) {
            excludedCanonical.append(GitRunner::canonicalPath(ex.trimmed()));
        }
    }

    // 1. 归一化手动添加的项目目录，区分“组合工作区文件夹”与“单仓库/单工作树”
    QStringList manualWorkspaceDirs;
    QStringList manualGitDirs;
    QSet<QString> seenManual;
    for (const QString &rawPath : manualProjectPaths) {
        const QString canonical = GitRunner::canonicalPath(rawPath.trimmed());
        if (canonical.isEmpty() || !QDir(canonical).exists() || seenManual.contains(canonical)
            || isPathInsideAny(canonical, excludedCanonical)) {
            continue;
        }
        seenManual.insert(canonical);
        if (QFileInfo::exists(QDir(canonical).filePath(QStringLiteral(".git")))) {
            manualGitDirs.append(canonical);
        } else {
            manualWorkspaceDirs.append(canonical);
        }
    }

    // 2. 发现所有需要检查的真实主仓库（涵盖自动扫描目录 + 手动文件夹内部 + 手动单仓库）
    QSet<QString> allRepoRootsSet;
    const QStringList autoRepoRoots = discoverRepoRoots(scanRoots, 3, excludedDirs);
    for (const QString &r : autoRepoRoots) {
        allRepoRootsSet.insert(r);
    }

    QHash<QString, QStringList> workspaceSubGitDirs;
    for (const QString &wsDir : manualWorkspaceDirs) {
        QStringList subDirs;
        collectGitDirsRecursive(wsDir, 0, 3, excludedCanonical, subDirs);
        workspaceSubGitDirs.insert(wsDir, subDirs);
        for (const QString &sub : subDirs) {
            const QString mainRepo = resolveMainRepoPath(sub);
            if (!mainRepo.isEmpty()) {
                allRepoRootsSet.insert(mainRepo);
            }
        }
    }

    QHash<QString, QString> manualGitToMainRepo;
    for (const QString &gDir : manualGitDirs) {
        const QString mainRepo = resolveMainRepoPath(gDir);
        if (!mainRepo.isEmpty()) {
            manualGitToMainRepo.insert(gDir, mainRepo);
            allRepoRootsSet.insert(mainRepo);
        }
    }

    // 3. 并发扫描全部唯一主仓库（只扫描一次，无重复 git 调用）
    const QStringList allRepoRoots = allRepoRootsSet.values();
    QHash<QString, ProjectInfo> inspectedByMainRepo;
    if (!allRepoRoots.isEmpty()) {
        const QList<ProjectInfo> inspectedList = QtConcurrent::blockingMapped<QList<ProjectInfo>>(
            allRepoRoots,
            [&](const QString &repoRoot) {
                return inspectProject(repoRoot, metaMap, projectConfigMap, installedIdes);
            }
        );
        for (const auto &p : inspectedList) {
            if (!p.worktrees.isEmpty()) {
                inspectedByMainRepo.insert(p.mainRepoPath, p);
            }
        }
    }

    QList<ProjectInfo> projects;
    QSet<QString> claimedWorktreePaths;
    QSet<QString> claimedMainRepoPaths;

    // 4. 优先组装手动添加的“组合文件夹”项目，归拢其内部所有子仓库与散落工作树
    for (const QString &wsDir : manualWorkspaceDirs) {
        ProjectInfo ws;
        ws.mainRepoPath = wsDir;
        ws.name = QFileInfo(wsDir).fileName();
        ws.isManualProject = true;
        ws.isWorkspaceFolder = true;
        ws.folderModifiedTime = QFileInfo(wsDir).lastModified();
        ws.syncFiles = {QStringLiteral(".env"), QStringLiteral(".env.local")};
        ws.syncMode = QStringLiteral("copy");
        if (projectConfigMap.contains(wsDir)) {
            const auto &cfg = projectConfigMap.value(wsDir);
            ws.preferredIdeId = cfg.preferredIdeId;
            ws.syncFiles = cfg.syncFiles;
            ws.syncMode = cfg.syncMode;
            ws.note = cfg.note;
        }

        QHash<QString, int> ideVotes;
        for (const QString &subDir : workspaceSubGitDirs.value(wsDir)) {
            const QString subCanonical = GitRunner::canonicalPath(subDir);
            const QString mainRepo = resolveMainRepoPath(subCanonical);
            if (mainRepo.isEmpty() || !inspectedByMainRepo.contains(mainRepo)) {
                continue;
            }
            const ProjectInfo &repoInfo = inspectedByMainRepo.value(mainRepo);
            if (!repoInfo.inferredIdeId.isEmpty()) {
                ideVotes[repoInfo.inferredIdeId] += 1;
            }

            if (subCanonical == mainRepo) {
                // 该子仓库本体就在组合文件夹内：收拢该仓库及其工作树
                claimedMainRepoPaths.insert(mainRepo);
                for (const auto &wtItem : repoInfo.worktrees) {
                    if (!claimedWorktreePaths.contains(wtItem.path)) {
                        ws.worktrees.append(wtItem);
                        claimedWorktreePaths.insert(wtItem.path);
                    }
                }
            } else {
                // 该目录是某个外部仓库的散落关联工作树：仅收拢这个工作树到组合文件夹内
                for (const auto &wtItem : repoInfo.worktrees) {
                    if (wtItem.path == subCanonical && !claimedWorktreePaths.contains(wtItem.path)) {
                        ws.worktrees.append(wtItem);
                        claimedWorktreePaths.insert(wtItem.path);
                        break;
                    }
                }
            }
        }

        // 为组合文件夹推断默认 IDE
        QString bestIde;
        int bestVotes = 0;
        for (auto it = ideVotes.cbegin(); it != ideVotes.cend(); ++it) {
            if (it.value() > bestVotes) {
                bestVotes = it.value();
                bestIde = it.key();
            }
        }
        ws.inferredIdeId = !bestIde.isEmpty() ? bestIde : IdeLauncher::inferIdeForRepo(wsDir, installedIdes);
        projects.append(ws);
    }

    // 5. 处理手动添加的单个 Git 目录（如果本身是一个关联 worktree，单独成项；如果是主仓库，标记为手动项目）
    QSet<QString> manualMainRepoSet;
    for (const QString &gDir : manualGitDirs) {
        const QString mainRepo = manualGitToMainRepo.value(gDir);
        if (mainRepo.isEmpty() || !inspectedByMainRepo.contains(mainRepo)) {
            continue;
        }
        if (gDir == mainRepo) {
            manualMainRepoSet.insert(mainRepo);
        } else if (!claimedWorktreePaths.contains(gDir)) {
            const ProjectInfo &repoInfo = inspectedByMainRepo.value(mainRepo);
            for (const auto &wtItem : repoInfo.worktrees) {
                if (wtItem.path == gDir) {
                    ProjectInfo single;
                    single.mainRepoPath = gDir;
                    single.name = QFileInfo(gDir).fileName();
                    single.isManualProject = true;
                    single.isWorkspaceFolder = true;
                    single.inferredIdeId = repoInfo.inferredIdeId;
                    single.folderModifiedTime = QFileInfo(gDir).lastModified();
                    if (projectConfigMap.contains(gDir)) {
                        const auto &cfg = projectConfigMap.value(gDir);
                        single.preferredIdeId = cfg.preferredIdeId;
                        single.note = cfg.note;
                    }
                    single.worktrees.append(wtItem);
                    claimedWorktreePaths.insert(gDir);
                    projects.append(single);
                    break;
                }
            }
        }
    }

    // 6. 添加剩余未被组合文件夹吞并的常规 Git 项目（去重已被归拢的散落工作树）
    QSet<QString> remainingMainRepos(autoRepoRoots.begin(), autoRepoRoots.end());
    for (const QString &m : manualMainRepoSet) {
        remainingMainRepos.insert(m);
    }

    for (const QString &repoRoot : remainingMainRepos) {
        if (claimedMainRepoPaths.contains(repoRoot) || !inspectedByMainRepo.contains(repoRoot)) {
            continue;
        }
        ProjectInfo p = inspectedByMainRepo.value(repoRoot);
        QList<WorktreeInfo> filteredWts;
        for (const auto &wtItem : p.worktrees) {
            if (!claimedWorktreePaths.contains(wtItem.path)) {
                filteredWts.append(wtItem);
                claimedWorktreePaths.insert(wtItem.path);
            }
        }
        if (filteredWts.isEmpty()) {
            continue;
        }
        p.worktrees = filteredWts;
        p.isManualProject = manualMainRepoSet.contains(repoRoot);
        projects.append(p);
    }

    std::sort(projects.begin(), projects.end(), [](const ProjectInfo &a, const ProjectInfo &b) {
        const QDateTime timeA = a.lastModifiedTime();
        const QDateTime timeB = b.lastModifiedTime();
        if (timeA != timeB) {
            if (!timeA.isValid()) return false;
            if (!timeB.isValid()) return true;
            return timeA > timeB;
        }
        return a.name.toLower() < b.name.toLower();
    });
    return projects;
}

} // namespace wt
