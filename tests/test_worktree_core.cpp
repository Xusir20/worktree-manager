#include "core/AiBranchGenerator.h"
#include "core/GitRunner.h"
#include "core/IdeLauncher.h"
#include "core/MetadataStore.h"
#include "core/RepoScanner.h"
#include "core/WorktreeService.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace wt;

namespace {

bool writeTextFile(const QString &path, const QString &content) {
    QFileInfo info(path);
    QDir().mkpath(info.absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    f.write(content.toUtf8());
    return true;
}

bool initSampleGitRepo(const QString &repoDir) {
    QDir().mkpath(repoDir);
    if (!GitRunner::run(repoDir, {QStringLiteral("init"), QStringLiteral("-b"), QStringLiteral("main")}, 10000, false).ok) {
        return false;
    }
    GitRunner::run(repoDir, {QStringLiteral("config"), QStringLiteral("user.name"), QStringLiteral("TestUser")}, 10000, false);
    GitRunner::run(repoDir, {QStringLiteral("config"), QStringLiteral("user.email"), QStringLiteral("test@example.com")}, 10000, false);

    writeTextFile(repoDir + QStringLiteral("/.gitignore"), QStringLiteral(".env\n.env.local\n"));
    writeTextFile(repoDir + QStringLiteral("/pyproject.toml"), QStringLiteral("[project]\nname = \"demo\"\n"));
    writeTextFile(repoDir + QStringLiteral("/README.md"), QStringLiteral("# Demo\n"));
    writeTextFile(repoDir + QStringLiteral("/.env"), QStringLiteral("DEMO_ENV=example_value\n"));

    if (!GitRunner::run(repoDir, {QStringLiteral("add"), QStringLiteral(".")}, 10000, false).ok) {
        return false;
    }
    if (!GitRunner::run(repoDir, {QStringLiteral("commit"), QStringLiteral("-m"), QStringLiteral("初始化示例仓库")}, 10000, false).ok) {
        return false;
    }
    return true;
}

} // namespace

class TestWorktreeCore : public QObject {
    Q_OBJECT

private slots:
    void testSlugifyAndTargetPath() {
        QCOMPARE(WorktreeService::slugifyBranch(QStringLiteral("feat/sso-v2")), QStringLiteral("feat-sso-v2"));
        QCOMPARE(WorktreeService::slugifyBranch(QStringLiteral(" fix/outbox retry ")), QStringLiteral("fix-outbox-retry"));
        const QString target = WorktreeService::computeTargetPath(
            QStringLiteral("/tmp/worktrees"),
            QStringLiteral("DemoApp"),
            QStringLiteral("feat/api-v2")
        );
        QCOMPARE(target, QStringLiteral("/tmp/worktrees/DemoApp/feat-api-v2"));
        qInfo("分支路径转换校验通过");
    }

    void testMetadataStoreRoundTrip() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        MetadataStore store(tmp.filePath(QStringLiteral("test.db")));
        QVERIFY(store.init());

        AppSettings s = store.loadSettings();
        s.scanRoots = {tmp.filePath(QStringLiteral("projects"))};
        s.worktreeBaseDir = tmp.filePath(QStringLiteral("worktrees"));
        s.recycleDir = tmp.filePath(QStringLiteral("worktrees/_recycle"));
        s.theme = QStringLiteral("dark");
        s.aiApiBaseUrl = QStringLiteral("https://api.deepseek.com/v1");
        s.aiApiKey = QStringLiteral("sk-test-token");
        s.aiModel = QStringLiteral("deepseek-chat");
        s.aiBranchPrompt = QStringLiteral("统一使用 feat/ 或 fix/ 前缀");
        QVERIFY(store.saveSettings(s));

        const AppSettings loaded = store.loadSettings();
        QCOMPARE(loaded.scanRoots, s.scanRoots);
        QCOMPARE(loaded.worktreeBaseDir, s.worktreeBaseDir);
        QCOMPARE(loaded.recycleDir, s.recycleDir);
        QCOMPARE(loaded.theme, QStringLiteral("dark"));
        QCOMPARE(loaded.aiApiBaseUrl, QStringLiteral("https://api.deepseek.com/v1"));
        QCOMPARE(loaded.aiApiKey, QStringLiteral("sk-test-token"));
        QCOMPARE(loaded.aiModel, QStringLiteral("deepseek-chat"));
        QCOMPARE(loaded.aiBranchPrompt, QStringLiteral("统一使用 feat/ 或 fix/ 前缀"));

        const QString wtPath = tmp.filePath(QStringLiteral("worktrees/demo/feat-login"));
        QVERIFY(store.saveWorktreeNote(wtPath, QStringLiteral("SSO登录重构，待补单测"), QStringLiteral("testing")));
        const WorktreeMeta meta = store.loadWorktreeMeta(wtPath);
        QCOMPARE(meta.note, QStringLiteral("SSO登录重构，待补单测"));
        QCOMPARE(meta.status, QStringLiteral("testing"));

        QVERIFY(store.deleteWorktreeMeta(wtPath));
        const WorktreeMeta afterDel = store.loadWorktreeMeta(wtPath);
        QVERIFY(afterDel.note.isEmpty());

        // 项目/文件夹备注读写且不覆盖既有 IDE 与同步文件配置
        const QString folderPath = tmp.filePath(QStringLiteral("workspace-demo"));
        ProjectConfig cfg;
        cfg.repoPath = folderPath;
        cfg.preferredIdeId = QStringLiteral("pycharm");
        cfg.syncFiles = {QStringLiteral(".env")};
        cfg.syncMode = QStringLiteral("copy");
        QVERIFY(store.saveProjectConfig(cfg));
        QVERIFY(store.saveProjectNote(folderPath, QStringLiteral("多仓库联调组合工作区")));

        ProjectConfig loadedCfg = store.loadProjectConfig(folderPath);
        QCOMPARE(loadedCfg.preferredIdeId, QStringLiteral("pycharm"));
        QCOMPARE(loadedCfg.note, QStringLiteral("多仓库联调组合工作区"));

        // 再次保存 IDE 配置不应覆盖项目备注
        cfg.preferredIdeId = QStringLiteral("zed");
        QVERIFY(store.saveProjectConfig(cfg));
        loadedCfg = store.loadProjectConfig(folderPath);
        QCOMPARE(loadedCfg.preferredIdeId, QStringLiteral("zed"));
        QCOMPARE(loadedCfg.note, QStringLiteral("多仓库联调组合工作区"));
        qInfo("SQLite 元数据读写校验通过");
    }

    void testFullWorktreeLifecycleAndSafetyGuard() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString projectsRoot = tmp.filePath(QStringLiteral("projects"));
        const QString repoDir = projectsRoot + QStringLiteral("/demo-python");
        const QString wtBaseDir = tmp.filePath(QStringLiteral("worktrees"));
        const QString recycleDir = tmp.filePath(QStringLiteral("worktrees/_recycle"));
        QVERIFY(initSampleGitRepo(repoDir));

        MetadataStore store(tmp.filePath(QStringLiteral("meta.db")));
        QVERIFY(store.init());

        // 1. 创建新工作树并验证 .env 复制与备注写入
        CreateWorktreeRequest req;
        req.repoPath = repoDir;
        req.repoName = QStringLiteral("demo-python");
        req.worktreeBaseDir = wtBaseDir;
        req.branchName = QStringLiteral("feat/sso-login");
        req.baseRef = QStringLiteral("main");
        req.createNewBranch = true;
        req.note = QStringLiteral("实现SSO单点登录回调接口");
        req.status = QStringLiteral("active");
        req.syncFiles = {QStringLiteral(".env"), QStringLiteral(".env.local")};
        req.syncMode = QStringLiteral("copy");
        req.syncNoteToGitDescription = true;

        const OperationResult createRes = WorktreeService::createWorktree(req, &store);
        QVERIFY2(createRes.ok, qPrintable(createRes.message));
        QVERIFY(QDir(createRes.createdPath).exists());
        QVERIFY(QFileInfo::exists(createRes.createdPath + QStringLiteral("/.env")));

        // 2. 扫描发现项目与工作树（验证不重复统计，且备注与 IDE 推断正确）
        const QList<IdeInfo> ides = IdeLauncher::detectInstalledIdes();
        const QList<ProjectInfo> projects = RepoScanner::scanAllProjects(
            {projectsRoot},
            store.loadAllWorktreeMeta(),
            store.loadAllProjectConfigs(),
            ides
        );
        QCOMPARE(projects.size(), 1);
        QCOMPARE(projects.first().name, QStringLiteral("demo-python"));
        QCOMPARE(projects.first().worktrees.size(), 2);

        const WorktreeInfo *createdWt = nullptr;
        const WorktreeInfo *mainWt = nullptr;
        for (const auto &wtItem : projects.first().worktrees) {
            if (wtItem.isMainWorktree) {
                mainWt = &wtItem;
            } else {
                createdWt = &wtItem;
            }
        }
        QVERIFY(mainWt != nullptr);
        QVERIFY(createdWt != nullptr);
        QCOMPARE(createdWt->branch, QStringLiteral("feat/sso-login"));
        QCOMPARE(createdWt->displayNote(), QStringLiteral("实现SSO单点登录回调接口"));
        QCOMPARE(createdWt->gitDescription, QStringLiteral("实现SSO单点登录回调接口"));
        QVERIFY(!createdWt->isDirty());

        // 3. 禁止回收主工作树
        const OperationResult rmMainRes = WorktreeService::recycleWorktree(*mainWt, recycleDir, true, false, &store);
        QVERIFY(!rmMainRes.ok);

        // 4. 在新工作树制造未提交改动，验证安全拦截
        QVERIFY(writeTextFile(createdWt->path + QStringLiteral("/README.md"), QStringLiteral("# Modified\n")));
        const RemovalCheckResult dirtyCheck = WorktreeService::inspectRemovalSafety(*createdWt);
        QVERIFY(!dirtyCheck.canSafelyRemove());
        QVERIFY(!dirtyCheck.dirtyFiles.isEmpty());

        const OperationResult blockedRes = WorktreeService::recycleWorktree(*createdWt, recycleDir, false, true, &store);
        QVERIFY(!blockedRes.ok);
        QVERIFY(QDir(createdWt->path).exists());

        // 5. 恢复干净后验证移入回收目录：原目录已移走、回收目录保留完整文件与 .env、主仓库已 prune
        QVERIFY(GitRunner::run(createdWt->path, {QStringLiteral("checkout"), QStringLiteral("--"), QStringLiteral("README.md")}, 10000, false).ok);
        const RemovalCheckResult cleanCheck = WorktreeService::inspectRemovalSafety(*createdWt);
        QVERIFY(cleanCheck.canSafelyRemove());

        const OperationResult recycleOkRes = WorktreeService::recycleWorktree(*createdWt, recycleDir, false, true, &store);
        QVERIFY2(recycleOkRes.ok, qPrintable(recycleOkRes.message));
        QVERIFY(!QDir(createdWt->path).exists());
        QVERIFY(!recycleOkRes.recycledPath.isEmpty());
        QVERIFY(QDir(recycleOkRes.recycledPath).exists());
        QVERIFY(QFileInfo::exists(recycleOkRes.recycledPath + QStringLiteral("/.env")));
        QCOMPARE(WorktreeService::countRecycledItems(recycleDir), 1);
        QVERIFY(!WorktreeService::listLocalBranches(repoDir).contains(QStringLiteral("feat/sso-login")));
        QVERIFY(store.loadWorktreeMeta(createdWt->path).note.isEmpty());

        // 6. 验证扫描时排除了回收目录，不会把已回收目录重新扫出来
        const QList<ProjectInfo> afterRecycle = RepoScanner::scanAllProjects(
            {projectsRoot, wtBaseDir},
            store.loadAllWorktreeMeta(),
            store.loadAllProjectConfigs(),
            ides,
            {recycleDir}
        );
        QCOMPARE(afterRecycle.size(), 1);
        QCOMPARE(afterRecycle.first().worktrees.size(), 1);
        qInfo("工作树全生命周期与移入回收目录校验通过");
    }

    void testMergedBranchDetectionAndSubmoduleRecycle() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString projectsRoot = tmp.filePath(QStringLiteral("projects"));
        const QString subRepoDir = tmp.filePath(QStringLiteral("sub-core"));
        const QString mainRepoDir = projectsRoot + QStringLiteral("/parent-app");
        const QString wtBaseDir = tmp.filePath(QStringLiteral("worktrees"));
        const QString recycleDir = tmp.filePath(QStringLiteral("worktrees/_recycle"));

        QVERIFY(initSampleGitRepo(subRepoDir));
        QVERIFY(initSampleGitRepo(mainRepoDir));

        // 添加本地子模块（开启 file.protocol 仅用于本地临时测试仓库）
        QVERIFY(GitRunner::run(mainRepoDir, {
            QStringLiteral("-c"), QStringLiteral("protocol.file.allow=always"),
            QStringLiteral("submodule"), QStringLiteral("add"), subRepoDir, QStringLiteral("core")
        }, 15000, false).ok);
        QVERIFY(GitRunner::run(mainRepoDir, {QStringLiteral("commit"), QStringLiteral("-m"), QStringLiteral("引入子模块")}, 10000, false).ok);

        // 创建 develop 分支并在新 worktree 上提交再合入 develop
        QVERIFY(GitRunner::run(mainRepoDir, {QStringLiteral("branch"), QStringLiteral("develop")}, 10000, false).ok);

        CreateWorktreeRequest req;
        req.repoPath = mainRepoDir;
        req.repoName = QStringLiteral("parent-app");
        req.worktreeBaseDir = wtBaseDir;
        req.branchName = QStringLiteral("feat/sub-task");
        req.baseRef = QStringLiteral("develop");
        req.createNewBranch = true;
        const OperationResult cr = WorktreeService::createWorktree(req, nullptr);
        QVERIFY2(cr.ok, qPrintable(cr.message));

        // 在 worktree 中初始化子模块
        QVERIFY(GitRunner::run(cr.createdPath, {
            QStringLiteral("-c"), QStringLiteral("protocol.file.allow=always"),
            QStringLiteral("submodule"), QStringLiteral("update"), QStringLiteral("--init")
        }, 15000, false).ok);

        // 在 worktree 提交并合入 develop
        QVERIFY(writeTextFile(cr.createdPath + QStringLiteral("/feature.txt"), QStringLiteral("hello\n")));
        QVERIFY(GitRunner::run(cr.createdPath, {QStringLiteral("add"), QStringLiteral("feature.txt")}, 10000, false).ok);
        QVERIFY(GitRunner::run(cr.createdPath, {QStringLiteral("commit"), QStringLiteral("-m"), QStringLiteral("完成特性开发")}, 10000, false).ok);
        QVERIFY(GitRunner::run(mainRepoDir, {QStringLiteral("checkout"), QStringLiteral("develop")}, 10000, false).ok);
        QVERIFY(GitRunner::run(mainRepoDir, {QStringLiteral("merge"), QStringLiteral("--no-ff"), QStringLiteral("feat/sub-task"), QStringLiteral("-m"), QStringLiteral("合入develop")}, 10000, false).ok);

        // 扫描验证合入目标分支标注包含 develop
        const QList<ProjectInfo> projects = RepoScanner::scanAllProjects({projectsRoot}, {}, {}, {}, {recycleDir});
        QCOMPARE(projects.size(), 1);
        const WorktreeInfo *subWt = nullptr;
        for (const auto &wtItem : projects.first().worktrees) {
            if (!wtItem.isMainWorktree) {
                subWt = &wtItem;
            }
        }
        QVERIFY(subWt != nullptr);
        QVERIFY(subWt->mergedSummary().contains(QStringLiteral("develop")));

        // 验证子模块检测及移入回收目录（不触发 git worktree remove 子模块报错）
        const RemovalCheckResult check = WorktreeService::inspectRemovalSafety(*subWt);
        QVERIFY(check.submodules.contains(QStringLiteral("core")));
        QVERIFY(check.canSafelyRemove());

        const OperationResult recRes = WorktreeService::recycleWorktree(*subWt, recycleDir, false, false, nullptr);
        QVERIFY2(recRes.ok, qPrintable(recRes.message));
        QVERIFY(!QDir(subWt->path).exists());
        QVERIFY(QDir(recRes.recycledPath + QStringLiteral("/core")).exists());
        qInfo("已合入分支标注与含子模块工作树回收校验通过");
    }

    void testProjectSortByLastModifiedTime() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString projectsRoot = tmp.filePath(QStringLiteral("projects"));
        const QString repoAlpha = projectsRoot + QStringLiteral("/alpha-repo");
        const QString repoZeta = projectsRoot + QStringLiteral("/zeta-repo");
        QVERIFY(initSampleGitRepo(repoAlpha));
        QTest::qSleep(1100);
        QVERIFY(initSampleGitRepo(repoZeta));

        // 未修改前，zeta-repo 提交更新，应排在 alpha-repo 前面
        QList<ProjectInfo> projects = RepoScanner::scanAllProjects({projectsRoot}, {}, {}, {});
        QCOMPARE(projects.size(), 2);
        QCOMPARE(projects.at(0).name, QStringLiteral("zeta-repo"));
        QCOMPARE(projects.at(1).name, QStringLiteral("alpha-repo"));

        // 在 alpha-repo 产生未提交修改后，alpha-repo 应立刻排到首位
        QTest::qSleep(1100);
        QVERIFY(writeTextFile(repoAlpha + QStringLiteral("/README.md"), QStringLiteral("# Just edited\n")));
        projects = RepoScanner::scanAllProjects({projectsRoot}, {}, {}, {});
        QCOMPARE(projects.size(), 2);
        QCOMPARE(projects.at(0).name, QStringLiteral("alpha-repo"));
        QCOMPARE(projects.at(1).name, QStringLiteral("zeta-repo"));
        qInfo("项目按最近修改时间排序校验通过");
    }

    void testManualWorkspaceFolderGroupingAndDeduplication() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString projectsRoot = tmp.filePath(QStringLiteral("projects"));
        const QString repoA = projectsRoot + QStringLiteral("/backend-repo");
        const QString repoB = projectsRoot + QStringLiteral("/firmware-repo");
        const QString wsDir = tmp.filePath(QStringLiteral("workspace-demo"));
        QVERIFY(initSampleGitRepo(repoA));
        QVERIFY(initSampleGitRepo(repoB));
        QDir().mkpath(wsDir);

        // 在 workspace-demo 文件夹内直接创建两个分属不同仓库的散落工作树
        const QString wtA = wsDir + QStringLiteral("/backend-wt");
        const QString wtB = wsDir + QStringLiteral("/firmware-wt");
        QVERIFY(GitRunner::run(repoA, {QStringLiteral("worktree"), QStringLiteral("add"), QStringLiteral("-b"), QStringLiteral("feat/api-v2"), wtA, QStringLiteral("main")}, 15000, false).ok);
        QVERIFY(GitRunner::run(repoB, {QStringLiteral("worktree"), QStringLiteral("add"), QStringLiteral("-b"), QStringLiteral("feat/sdk-v2"), wtB, QStringLiteral("main")}, 15000, false).ok);

        // 持久化手动项目目录
        MetadataStore store(tmp.filePath(QStringLiteral("manual.db")));
        QVERIFY(store.init());
        QVERIFY(store.addManualProject(wsDir));
        const QStringList manualList = store.loadManualProjects();
        QCOMPARE(manualList.size(), 1);
        QCOMPARE(manualList.first(), GitRunner::canonicalPath(wsDir));

        // 扫描验证：workspace-demo 归拢了两个散落工作树，且原仓库中不再重复出现这两个工作树
        const QList<ProjectInfo> projects = RepoScanner::scanAllProjects(
            {projectsRoot},
            {},
            {},
            {},
            {},
            manualList
        );
        QCOMPARE(projects.size(), 3);

        const ProjectInfo *demoWs = nullptr;
        int totalWorktrees = 0;
        for (const auto &p : projects) {
            totalWorktrees += p.worktrees.size();
            if (p.name == QStringLiteral("workspace-demo")) {
                demoWs = &p;
            }
        }
        QVERIFY(demoWs != nullptr);
        QVERIFY(demoWs->isWorkspaceFolder);
        QVERIFY(demoWs->isManualProject);
        QCOMPARE(demoWs->worktrees.size(), 2);
        // 2 个主仓库工作树 + 2 个被归拢到 workspace-demo 的工作树 = 4（严格无重复）
        QCOMPARE(totalWorktrees, 4);

        // 验证移除手动项目配置
        QVERIFY(store.removeManualProject(wsDir));
        QVERIFY(store.loadManualProjects().isEmpty());
        qInfo("手动添加组合文件夹归拢散落工作树及去重校验通过");
    }

    void testAccurateMergedAndRemoteBranchBadges() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString projectsRoot = tmp.filePath(QStringLiteral("projects"));
        const QString bareRemote = tmp.filePath(QStringLiteral("origin.git"));
        const QString repoDir = projectsRoot + QStringLiteral("/demo-repo");
        const QString wtBaseDir = tmp.filePath(QStringLiteral("worktrees"));

        QDir().mkpath(bareRemote);
        QVERIFY(GitRunner::run(bareRemote, {QStringLiteral("init"), QStringLiteral("--bare")}, 10000, false).ok);
        QVERIFY(initSampleGitRepo(repoDir));
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("remote"), QStringLiteral("add"), QStringLiteral("origin"), bareRemote}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("-b"), QStringLiteral("develop")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("push"), QStringLiteral("-u"), QStringLiteral("origin"), QStringLiteral("develop")}, 15000, false).ok);

        // 1. 两个从同一 origin/develop 切出、均未提交过的兄弟 feat 分支
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("-b"), QStringLiteral("feat/sibling")}, 10000, false).ok);

        CreateWorktreeRequest reqNew;
        reqNew.repoPath = repoDir;
        reqNew.repoName = QStringLiteral("demo-repo");
        reqNew.worktreeBaseDir = wtBaseDir;
        reqNew.branchName = QStringLiteral("feat/uncommitted-task");
        reqNew.baseRef = QStringLiteral("origin/develop");
        reqNew.createNewBranch = true;
        reqNew.fetchBeforeCreate = true;
        const OperationResult newRes = WorktreeService::createWorktree(reqNew, nullptr);
        QVERIFY2(newRes.ok, qPrintable(newRes.message));
        QVERIFY(writeTextFile(newRes.createdPath + QStringLiteral("/README.md"), QStringLiteral("# dirty edit\n")));

        // 2. 真实提交并 --no-ff 合入 develop + 推送 origin/develop，同时也把 feat 分支推到远端
        CreateWorktreeRequest reqMerged;
        reqMerged.repoPath = repoDir;
        reqMerged.repoName = QStringLiteral("demo-repo");
        reqMerged.worktreeBaseDir = wtBaseDir;
        reqMerged.branchName = QStringLiteral("feat/merged-task");
        reqMerged.baseRef = QStringLiteral("origin/develop");
        reqMerged.createNewBranch = true;
        const OperationResult mergedRes = WorktreeService::createWorktree(reqMerged, nullptr);
        QVERIFY2(mergedRes.ok, qPrintable(mergedRes.message));
        QVERIFY(writeTextFile(mergedRes.createdPath + QStringLiteral("/done.txt"), QStringLiteral("ok\n")));
        QVERIFY(GitRunner::run(mergedRes.createdPath, {QStringLiteral("add"), QStringLiteral("done.txt")}, 10000, false).ok);
        QVERIFY(GitRunner::run(mergedRes.createdPath, {QStringLiteral("commit"), QStringLiteral("-m"), QStringLiteral("完成任务提交")}, 10000, false).ok);
        QVERIFY(GitRunner::run(mergedRes.createdPath, {QStringLiteral("push"), QStringLiteral("origin"), QStringLiteral("feat/merged-task")}, 15000, false).ok);

        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("develop")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("merge"), QStringLiteral("--no-ff"), QStringLiteral("feat/merged-task"), QStringLiteral("-m"), QStringLiteral("合并特性")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("push"), QStringLiteral("origin"), QStringLiteral("develop")}, 15000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("feat/sibling")}, 10000, false).ok);

        // 扫描验证
        const QList<ProjectInfo> projects = RepoScanner::scanAllProjects({projectsRoot}, {}, {}, {});
        QCOMPARE(projects.size(), 1);

        const WorktreeInfo *newWt = nullptr;
        const WorktreeInfo *doneWt = nullptr;
        for (const auto &wtItem : projects.first().worktrees) {
            if (wtItem.branch == QStringLiteral("feat/uncommitted-task")) newWt = &wtItem;
            if (wtItem.branch == QStringLiteral("feat/merged-task")) doneWt = &wtItem;
        }
        QVERIFY(newWt != nullptr);
        QVERIFY(doneWt != nullptr);

        // 未提交的兄弟分支绝不误报已合入，且标记为仅本地、不误绑 origin/develop 上游，且识别出基底分支为 origin/develop
        QVERIFY(newWt->mergedIntoBranches.isEmpty());
        QVERIFY(!newWt->hasRemoteBranch());
        QVERIFY(newWt->upstreamBranch.isEmpty());
        QCOMPARE(newWt->parentBaseBranch, QStringLiteral("origin/develop"));

        // 真实合入的分支标注 develop (本地+远端)，且识别出同名远端分支 origin/feat/merged-task，基底分支为 origin/develop
        QVERIFY(doneWt->mergedIntoBranches.contains(QStringLiteral("develop (本地+远端)")));
        QVERIFY(doneWt->hasRemoteBranch());
        QCOMPARE(doneWt->remoteBranch, QStringLiteral("origin/feat/merged-task"));
        QCOMPARE(doneWt->parentBaseBranch, QStringLiteral("origin/develop"));
        qInfo("精确合入检测、基底分支与本地远端分支标注校验通过");
    }

    void testLocalBranchManagement() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString remoteDir = tmp.filePath(QStringLiteral("origin.git"));
        QDir().mkpath(remoteDir);
        QVERIFY(GitRunner::run(remoteDir, {QStringLiteral("init"), QStringLiteral("--bare")}, 10000, false).ok);

        const QString repoDir = tmp.filePath(QStringLiteral("branch-demo"));
        const QString wtBaseDir = tmp.filePath(QStringLiteral("worktrees"));
        QVERIFY(initSampleGitRepo(repoDir));
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("remote"), QStringLiteral("add"), QStringLiteral("origin"), remoteDir}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("push"), QStringLiteral("-u"), QStringLiteral("origin"), QStringLiteral("main")}, 15000, false).ok);

        // 1. 已合入主分支且未绑定工作树的分支
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("-b"), QStringLiteral("feat/merged-local")}, 10000, false).ok);
        QVERIFY(writeTextFile(repoDir + QStringLiteral("/merged.txt"), QStringLiteral("merged\n")));
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("add"), QStringLiteral("merged.txt")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("commit"), QStringLiteral("-m"), QStringLiteral("合入主分支提交")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("main")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("merge"), QStringLiteral("--no-ff"), QStringLiteral("feat/merged-local"), QStringLiteral("-m"), QStringLiteral("合并本地分支")}, 10000, false).ok);

        // 2. 未合入且带备注的本地分支
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("-b"), QStringLiteral("feat/unmerged-local")}, 10000, false).ok);
        QVERIFY(writeTextFile(repoDir + QStringLiteral("/wip.txt"), QStringLiteral("wip\n")));
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("add"), QStringLiteral("wip.txt")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("commit"), QStringLiteral("-m"), QStringLiteral("未合入提交")}, 10000, false).ok);
        QVERIFY(WorktreeService::updateBranchDescription(repoDir, QStringLiteral("feat/unmerged-local"), QStringLiteral("未合入功能备注")));

        // 3. 远端已删除（gone）的本地分支
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("-b"), QStringLiteral("feat/gone-local"), QStringLiteral("main")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("push"), QStringLiteral("-u"), QStringLiteral("origin"), QStringLiteral("feat/gone-local")}, 15000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("main")}, 10000, false).ok);
        QVERIFY(GitRunner::run(remoteDir, {QStringLiteral("branch"), QStringLiteral("-D"), QStringLiteral("feat/gone-local")}, 10000, false).ok);
        const OperationResult pruneRes = WorktreeService::fetchAndPrune(repoDir);
        QVERIFY2(pruneRes.ok, qPrintable(pruneRes.message));

        // 4. 已绑定工作树的本地分支
        CreateWorktreeRequest req;
        req.repoPath = repoDir;
        req.repoName = QStringLiteral("branch-demo");
        req.worktreeBaseDir = wtBaseDir;
        req.branchName = QStringLiteral("feat/bound-wt");
        req.baseRef = QStringLiteral("main");
        req.createNewBranch = true;
        const OperationResult wtRes = WorktreeService::createWorktree(req, nullptr);
        QVERIFY2(wtRes.ok, qPrintable(wtRes.message));

        // 校验列表详情
        const QList<LocalBranchInfo> details = WorktreeService::listLocalBranchDetails(repoDir, QStringLiteral("main"));
        QHash<QString, LocalBranchInfo> byName;
        for (const auto &b : details) {
            byName.insert(b.name, b);
        }

        QVERIFY(byName.contains(QStringLiteral("main")));
        QVERIFY(byName[QStringLiteral("main")].isDefaultBranch);
        QVERIFY(byName[QStringLiteral("main")].isCurrentHead);
        QVERIFY(byName[QStringLiteral("main")].isProtected());

        QVERIFY(byName.contains(QStringLiteral("feat/bound-wt")));
        QVERIFY(byName[QStringLiteral("feat/bound-wt")].isBoundToWorktree());
        QVERIFY(byName[QStringLiteral("feat/bound-wt")].isProtected());

        QVERIFY(byName.contains(QStringLiteral("feat/merged-local")));
        QVERIFY(byName[QStringLiteral("feat/merged-local")].isMergedToDefault);
        QVERIFY(!byName[QStringLiteral("feat/merged-local")].isProtected());
        QVERIFY(byName[QStringLiteral("feat/merged-local")].isSafeCleanupCandidate());

        QVERIFY(byName.contains(QStringLiteral("feat/unmerged-local")));
        QVERIFY(!byName[QStringLiteral("feat/unmerged-local")].isMergedToDefault);
        QCOMPARE(byName[QStringLiteral("feat/unmerged-local")].description, QStringLiteral("未合入功能备注"));

        QVERIFY(byName.contains(QStringLiteral("feat/gone-local")));
        QVERIFY(byName[QStringLiteral("feat/gone-local")].upstreamGone);
        QVERIFY(byName[QStringLiteral("feat/gone-local")].isSafeCleanupCandidate());

        // 受保护分支禁止删除（即便 force=true）
        const OperationResult protDel = WorktreeService::deleteLocalBranches(
            repoDir,
            {QStringLiteral("main"), QStringLiteral("feat/bound-wt")},
            true,
            QStringLiteral("main")
        );
        QVERIFY(!protDel.ok);

        // 未合入分支在安全删除 (-d) 下应被拒绝
        const OperationResult unmergedSafeDel = WorktreeService::deleteLocalBranches(
            repoDir,
            {QStringLiteral("feat/unmerged-local")},
            false,
            QStringLiteral("main")
        );
        QVERIFY(!unmergedSafeDel.ok);

        // 已合入分支在安全删除 (-d) 下应成功删除
        const OperationResult mergedSafeDel = WorktreeService::deleteLocalBranches(
            repoDir,
            {QStringLiteral("feat/merged-local")},
            false,
            QStringLiteral("main")
        );
        QVERIFY2(mergedSafeDel.ok, qPrintable(mergedSafeDel.message));
        QVERIFY(!WorktreeService::listLocalBranches(repoDir).contains(QStringLiteral("feat/merged-local")));

        // 重命名校验：非法名与重名拒绝，合法名成功
        QVERIFY(!WorktreeService::renameLocalBranch(repoDir, QStringLiteral("feat/unmerged-local"), QStringLiteral("bad name..")).ok);
        QVERIFY(!WorktreeService::renameLocalBranch(repoDir, QStringLiteral("feat/unmerged-local"), QStringLiteral("main")).ok);
        const OperationResult renameRes = WorktreeService::renameLocalBranch(
            repoDir,
            QStringLiteral("feat/unmerged-local"),
            QStringLiteral("feat/renamed-local")
        );
        QVERIFY2(renameRes.ok, qPrintable(renameRes.message));
        QVERIFY(WorktreeService::listLocalBranches(repoDir).contains(QStringLiteral("feat/renamed-local")));

        // 强制批量删除 (-D) 未合入分支与远端已删分支
        const OperationResult forceDel = WorktreeService::deleteLocalBranches(
            repoDir,
            {QStringLiteral("feat/renamed-local"), QStringLiteral("feat/gone-local")},
            true,
            QStringLiteral("main")
        );
        QVERIFY2(forceDel.ok, qPrintable(forceDel.message));
        const QStringList remain = WorktreeService::listLocalBranches(repoDir);
        QVERIFY(!remain.contains(QStringLiteral("feat/renamed-local")));
        QVERIFY(!remain.contains(QStringLiteral("feat/gone-local")));
        QVERIFY(remain.contains(QStringLiteral("main")));
        QVERIFY(remain.contains(QStringLiteral("feat/bound-wt")));
        qInfo("本地分支管理查询、保护、重命名与批量删除校验通过");
    }

    void testIdeDetection() {
        const QList<IdeInfo> ides = IdeLauncher::detectInstalledIdes();
        QVERIFY(!ides.isEmpty());
        if (QFileInfo::exists(QStringLiteral("/Applications/Orca.app"))) {
            const IdeInfo *orcaIde = IdeLauncher::findIdeById(ides, QStringLiteral("orca"));
            QVERIFY(orcaIde != nullptr);
            QVERIFY(IdeLauncher::requiresAsyncOpen(*orcaIde));
            QVERIFY(!IdeLauncher::findOrcaCliPath(orcaIde->appPath).isEmpty());

            const IdeInfo *orcaAgentIde = IdeLauncher::findIdeById(ides, QStringLiteral("orca-agent"));
            QVERIFY(orcaAgentIde != nullptr);
            QVERIFY(IdeLauncher::requiresAsyncOpen(*orcaAgentIde));
            QCOMPARE(orcaAgentIde->appPath, orcaIde->appPath);
        }
        if (QFileInfo::exists(QStringLiteral("/Applications/OpenIDEA.app"))) {
            const IdeInfo *openIdeaIde = IdeLauncher::findIdeById(ides, QStringLiteral("openidea"));
            QVERIFY(openIdeaIde != nullptr);
            QCOMPARE(openIdeaIde->name, QStringLiteral("OpenIDEA"));
            QVERIFY(!IdeLauncher::requiresAsyncOpen(*openIdeaIde));
        }
        qInfo("本机 IDE 自动识别完成，数量: %d", static_cast<int>(ides.size()));
    }

    void testOrcaLauncherHelpers() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString repoDir = tmp.filePath(QStringLiteral("demo-repo"));
        QVERIFY(initSampleGitRepo(repoDir));

        const QString wtDir = tmp.filePath(QStringLiteral("wt-feat-orca"));
        const GitCommandResult addWt = GitRunner::run(
            repoDir,
            {QStringLiteral("worktree"), QStringLiteral("add"), QStringLiteral("-b"), QStringLiteral("feat/orca"), wtDir},
            15000,
            false
        );
        QVERIFY2(addWt.ok, qPrintable(addWt.errorSummary()));

        const QString workspaceDir = tmp.filePath(QStringLiteral("multi-workspace"));
        QDir().mkpath(workspaceDir);

        // 异步标记与语言推断校验
        IdeInfo orcaIde;
        orcaIde.id = QStringLiteral("orca");
        orcaIde.name = QStringLiteral("Orca");
        IdeInfo orcaAgentIde;
        orcaAgentIde.id = QStringLiteral("orca-agent");
        orcaAgentIde.name = QStringLiteral("Orca Agent");
        IdeInfo pycharmIde;
        pycharmIde.id = QStringLiteral("pycharm");
        pycharmIde.name = QStringLiteral("PyCharm");
        QVERIFY(IdeLauncher::requiresAsyncOpen(orcaIde));
        QVERIFY(IdeLauncher::requiresAsyncOpen(orcaAgentIde));
        QVERIFY(!IdeLauncher::requiresAsyncOpen(pycharmIde));
        QCOMPARE(IdeLauncher::inferIdeForRepo(repoDir, {orcaIde, orcaAgentIde, pycharmIde}), QStringLiteral("pycharm"));

        // 目标类型判定校验
        QCOMPARE(IdeLauncher::resolveOrcaTargetKind(repoDir), OrcaTargetKind::GitWorktree);
        QCOMPARE(IdeLauncher::resolveOrcaTargetKind(wtDir), OrcaTargetKind::GitWorktree);
        QCOMPARE(IdeLauncher::resolveOrcaTargetKind(workspaceDir), OrcaTargetKind::FolderWorkspace);

        IdeOpenOptions forceFolderOpts;
        forceFolderOpts.isWorkspaceFolder = true;
        QCOMPARE(IdeLauncher::resolveOrcaTargetKind(repoDir, forceFolderOpts), OrcaTargetKind::FolderWorkspace);

        // Git Worktree 推导主仓库根目录校验
        QCOMPARE(IdeLauncher::resolveGitMainRepoRoot(wtDir), GitRunner::canonicalPath(repoDir));
        QCOMPARE(IdeLauncher::resolveGitMainRepoRoot(wtDir, repoDir), GitRunner::canonicalPath(repoDir));

        // Orca JSON 解析校验
        const QString canonicalRepo = GitRunner::canonicalPath(repoDir);
        const QString canonicalWt = GitRunner::canonicalPath(wtDir);
        const QString canonicalWorkspace = GitRunner::canonicalPath(workspaceDir);
        const QByteArray repoListJson = QStringLiteral(
            R"({"ok":true,"result":{"repos":[{"id":"r1","path":"%1","kind":"git"},{"id":"r2","path":"%2","kind":"folder"}]}})"
        ).arg(canonicalRepo, canonicalWorkspace).toUtf8();

        QString matchedKind;
        QVERIFY(IdeLauncher::isPathRegisteredInOrcaRepoListJson(repoListJson, repoDir, &matchedKind));
        QCOMPARE(matchedKind, QStringLiteral("git"));
        QVERIFY(IdeLauncher::isPathRegisteredInOrcaRepoListJson(repoListJson, workspaceDir, &matchedKind));
        QCOMPARE(matchedKind, QStringLiteral("folder"));
        QVERIFY(!IdeLauncher::isPathRegisteredInOrcaRepoListJson(repoListJson, tmp.filePath(QStringLiteral("not-added"))));

        const QByteArray wtListJson = QStringLiteral(
            R"({"ok":true,"result":{"worktrees":[{"id":"r1::%1","path":"%1","branch":"feat/orca"}]}})"
        ).arg(canonicalWt).toUtf8();
        QCOMPARE(IdeLauncher::findOrcaWorktreeIdInListJson(wtListJson, wtDir), QStringLiteral("r1::") + canonicalWt);
        QVERIFY(IdeLauncher::findOrcaWorktreeIdInListJson(wtListJson, workspaceDir).isEmpty());

        QCOMPARE(
            IdeLauncher::extractOrcaErrorMessage(
                R"({"ok":false,"error":{"message":"工作树不存在"}})",
                QString()
            ),
            QStringLiteral("工作树不存在")
        );
        QCOMPARE(
            IdeLauncher::extractOrcaErrorMessage(QByteArray(), QStringLiteral("命令行执行失败")),
            QStringLiteral("命令行执行失败")
        );

        // Orca Agent 默认选取与已有 Chat 对话检测校验
        const QByteArray installedAgentsJson = QByteArrayLiteral(
            R"({"ok":true,"result":{"agents":[{"id":"claude","name":"Claude","default":false},{"id":"codex","name":"Codex","default":true}]}})"
        );
        QString pickedName;
        QCOMPARE(IdeLauncher::pickDefaultOrcaAgentId(installedAgentsJson, &pickedName), QStringLiteral("codex"));
        QCOMPARE(pickedName, QStringLiteral("Codex"));

        const QByteArray noDefaultAgentsJson = QByteArrayLiteral(
            R"({"ok":true,"result":{"agents":[{"id":"grok","name":"Grok","default":false},{"id":"claude","name":"Claude","default":false}]}})"
        );
        QCOMPARE(IdeLauncher::pickDefaultOrcaAgentId(noDefaultAgentsJson, &pickedName), QStringLiteral("claude"));
        QCOMPARE(pickedName, QStringLiteral("Claude"));
        QVERIFY(IdeLauncher::pickDefaultOrcaAgentId(QByteArrayLiteral(R"({"ok":true,"result":{"agents":[]}})")).isEmpty());

        QVERIFY(!IdeLauncher::hasOpenOrcaAgentChatInListJson(QByteArrayLiteral(R"({"ok":true,"result":{"agents":[]}})")));
        QVERIFY(!IdeLauncher::hasOpenOrcaAgentChatInListJson(QByteArrayLiteral(
            R"({"ok":true,"result":{"agents":[{"id":"orca_session_id:1","surface":"terminal"}]}})"
        )));
        QVERIFY(IdeLauncher::hasOpenOrcaAgentChatInListJson(QByteArrayLiteral(
            R"({"ok":true,"result":{"agents":[{"id":"orca_session_id:1","surface":"terminal"},{"id":"orca_session_id:2","surface":"chat"}]}})"
        )));
        qInfo("Orca 启动器辅助解析与目标判定校验通过");
    }

    void testMergedDetectionNoFalsePositives() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString remoteDir = tmp.filePath(QStringLiteral("origin.git"));
        QDir().mkpath(remoteDir);
        QVERIFY(GitRunner::run(remoteDir, {QStringLiteral("init"), QStringLiteral("--bare")}, 10000, false).ok);

        const QString projectsRoot = tmp.filePath(QStringLiteral("projects"));
        const QString repoDir = projectsRoot + QStringLiteral("/mb-demo");
        const QString wtBaseDir = tmp.filePath(QStringLiteral("worktrees"));
        QVERIFY(initSampleGitRepo(repoDir));
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("remote"), QStringLiteral("add"), QStringLiteral("origin"), remoteDir}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("push"), QStringLiteral("-u"), QStringLiteral("origin"), QStringLiteral("main")}, 15000, false).ok);

        // 构造 release/v0.5.9 与 develop，并将 release/v0.5.9 通过 --no-ff 合入 develop（复现跨集成分支侧链场景）
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("-b"), QStringLiteral("develop")}, 10000, false).ok);
        QVERIFY(writeTextFile(repoDir + QStringLiteral("/dev1.txt"), QStringLiteral("dev1\n")));
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("add"), QStringLiteral("dev1.txt")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("commit"), QStringLiteral("-m"), QStringLiteral("develop 提交 1")}, 10000, false).ok);

        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("-b"), QStringLiteral("release/v0.5.9"), QStringLiteral("main")}, 10000, false).ok);
        QVERIFY(writeTextFile(repoDir + QStringLiteral("/rel.txt"), QStringLiteral("v0.5.9\n")));
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("add"), QStringLiteral("rel.txt")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("commit"), QStringLiteral("-m"), QStringLiteral("发布分支提交")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("push"), QStringLiteral("-u"), QStringLiteral("origin"), QStringLiteral("release/v0.5.9")}, 15000, false).ok);

        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("develop")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("merge"), QStringLiteral("--no-ff"), QStringLiteral("release/v0.5.9"), QStringLiteral("-m"), QStringLiteral("合入 release/v0.5.9 到 develop")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("push"), QStringLiteral("-u"), QStringLiteral("origin"), QStringLiteral("develop")}, 15000, false).ok);

        // 场景 1：从 origin/release/v0.5.9 切出但 0 提交的 worktree，绝不能误判为已合入 develop
        CreateWorktreeRequest reqZero;
        reqZero.repoPath = repoDir;
        reqZero.repoName = QStringLiteral("mb-demo");
        reqZero.worktreeBaseDir = wtBaseDir;
        reqZero.branchName = QStringLiteral("fix/from-release-no-commit");
        reqZero.baseRef = QStringLiteral("origin/release/v0.5.9");
        reqZero.createNewBranch = true;
        const OperationResult resZero = WorktreeService::createWorktree(reqZero, nullptr);
        QVERIFY2(resZero.ok, qPrintable(resZero.message));

        // 场景 2：从 origin/develop 切出、0 提交后 rebase 到更新后的 origin/develop（空 rebase 落回基线），绝不能误判为已合入
        CreateWorktreeRequest reqRebase;
        reqRebase.repoPath = repoDir;
        reqRebase.repoName = QStringLiteral("mb-demo");
        reqRebase.worktreeBaseDir = wtBaseDir;
        reqRebase.branchName = QStringLiteral("feat/empty-rebase");
        reqRebase.baseRef = QStringLiteral("origin/develop");
        reqRebase.createNewBranch = true;
        const OperationResult resRebase = WorktreeService::createWorktree(reqRebase, nullptr);
        QVERIFY2(resRebase.ok, qPrintable(resRebase.message));

        // 推进 develop 一个新提交，然后在 feat/empty-rebase 上执行 rebase
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("develop")}, 10000, false).ok);
        QVERIFY(writeTextFile(repoDir + QStringLiteral("/dev2.txt"), QStringLiteral("dev2\n")));
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("add"), QStringLiteral("dev2.txt")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("commit"), QStringLiteral("-m"), QStringLiteral("develop 提交 2")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("push"), QStringLiteral("origin"), QStringLiteral("develop")}, 15000, false).ok);
        QVERIFY(GitRunner::run(resRebase.createdPath, {QStringLiteral("rebase"), QStringLiteral("origin/develop")}, 10000, false).ok);

        // 场景 3：从 origin/release/v0.5.9 切出并有独立提交，但 PR 关闭未合入
        CreateWorktreeRequest reqClosed;
        reqClosed.repoPath = repoDir;
        reqClosed.repoName = QStringLiteral("mb-demo");
        reqClosed.worktreeBaseDir = wtBaseDir;
        reqClosed.branchName = QStringLiteral("fix/closed-unmerged-pr");
        reqClosed.baseRef = QStringLiteral("origin/release/v0.5.9");
        reqClosed.createNewBranch = true;
        const OperationResult resClosed = WorktreeService::createWorktree(reqClosed, nullptr);
        QVERIFY2(resClosed.ok, qPrintable(resClosed.message));
        QVERIFY(writeTextFile(resClosed.createdPath + QStringLiteral("/closed.txt"), QStringLiteral("closed\n")));
        QVERIFY(GitRunner::run(resClosed.createdPath, {QStringLiteral("add"), QStringLiteral("closed.txt")}, 10000, false).ok);
        QVERIFY(GitRunner::run(resClosed.createdPath, {QStringLiteral("commit"), QStringLiteral("-m"), QStringLiteral("未合入的 PR 提交")}, 10000, false).ok);
        QVERIFY(GitRunner::run(resClosed.createdPath, {QStringLiteral("push"), QStringLiteral("-u"), QStringLiteral("origin"), QStringLiteral("fix/closed-unmerged-pr")}, 15000, false).ok);

        // 场景 4：从 origin/release/v0.5.9 切出并提交，真实 --no-ff 合入 release/v0.5.9
        CreateWorktreeRequest reqRealMerged;
        reqRealMerged.repoPath = repoDir;
        reqRealMerged.repoName = QStringLiteral("mb-demo");
        reqRealMerged.worktreeBaseDir = wtBaseDir;
        reqRealMerged.branchName = QStringLiteral("fix/real-merged-pr");
        reqRealMerged.baseRef = QStringLiteral("origin/release/v0.5.9");
        reqRealMerged.createNewBranch = true;
        const OperationResult resRealMerged = WorktreeService::createWorktree(reqRealMerged, nullptr);
        QVERIFY2(resRealMerged.ok, qPrintable(resRealMerged.message));
        QVERIFY(writeTextFile(resRealMerged.createdPath + QStringLiteral("/merged_fix.txt"), QStringLiteral("ok\n")));
        QVERIFY(GitRunner::run(resRealMerged.createdPath, {QStringLiteral("add"), QStringLiteral("merged_fix.txt")}, 10000, false).ok);
        QVERIFY(GitRunner::run(resRealMerged.createdPath, {QStringLiteral("commit"), QStringLiteral("-m"), QStringLiteral("真实合入提交")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("release/v0.5.9")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("merge"), QStringLiteral("--no-ff"), QStringLiteral("fix/real-merged-pr"), QStringLiteral("-m"), QStringLiteral("合入真实修复")}, 10000, false).ok);
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("checkout"), QStringLiteral("develop")}, 10000, false).ok);

        // 场景 5：本地无提交分支直接从 main 切出，分支管理列表不应标为已合入
        QVERIFY(GitRunner::run(repoDir, {QStringLiteral("branch"), QStringLiteral("feat/fresh-from-main"), QStringLiteral("main")}, 10000, false).ok);

        const QList<ProjectInfo> projects = RepoScanner::scanAllProjects({projectsRoot}, {}, {}, {});
        QCOMPARE(projects.size(), 1);

        QHash<QString, WorktreeInfo> wtByBranch;
        for (const auto &wtItem : projects.first().worktrees) {
            wtByBranch.insert(wtItem.branch, wtItem);
        }

        QVERIFY(wtByBranch.contains(QStringLiteral("fix/from-release-no-commit")));
        QVERIFY2(wtByBranch[QStringLiteral("fix/from-release-no-commit")].mergedIntoBranches.isEmpty(), "从 release 切出未提交的分支不应误报已合入");

        QVERIFY(wtByBranch.contains(QStringLiteral("feat/empty-rebase")));
        QVERIFY2(wtByBranch[QStringLiteral("feat/empty-rebase")].mergedIntoBranches.isEmpty(), "空 rebase 落回基线的分支不应误报已合入");

        QVERIFY(wtByBranch.contains(QStringLiteral("fix/closed-unmerged-pr")));
        QVERIFY2(wtByBranch[QStringLiteral("fix/closed-unmerged-pr")].mergedIntoBranches.isEmpty(), "关闭未合入的分支不应误报已合入");

        QVERIFY(wtByBranch.contains(QStringLiteral("fix/real-merged-pr")));
        QVERIFY2(!wtByBranch[QStringLiteral("fix/real-merged-pr")].mergedIntoBranches.isEmpty(), "真实合入 release/v0.5.9 的分支应准确识别为已合入");

        const QList<LocalBranchInfo> localBranches = WorktreeService::listLocalBranchDetails(repoDir, QStringLiteral("main"));
        QHash<QString, LocalBranchInfo> branchByName;
        for (const auto &b : localBranches) {
            branchByName.insert(b.name, b);
        }
        QVERIFY(branchByName.contains(QStringLiteral("feat/fresh-from-main")));
        QVERIFY(!branchByName[QStringLiteral("feat/fresh-from-main")].isMergedToDefault);
        qInfo("跨集成分支与空 rebase 防误判合入回归校验通过");
    }

    void testAiBranchGeneratorHelpers() {
        // 1. 端点 URL 规范化
        QCOMPARE(
            AiBranchGenerator::buildChatCompletionsUrl(QStringLiteral("https://api.deepseek.com/v1")),
            QStringLiteral("https://api.deepseek.com/v1/chat/completions")
        );
        QCOMPARE(
            AiBranchGenerator::buildChatCompletionsUrl(QStringLiteral("https://api.deepseek.com/v1/")),
            QStringLiteral("https://api.deepseek.com/v1/chat/completions")
        );
        QCOMPARE(
            AiBranchGenerator::buildChatCompletionsUrl(QStringLiteral("https://api.openai.com")),
            QStringLiteral("https://api.openai.com/v1/chat/completions")
        );
        QCOMPARE(
            AiBranchGenerator::buildChatCompletionsUrl(QStringLiteral("https://api.openai.com/v1/chat/completions")),
            QStringLiteral("https://api.openai.com/v1/chat/completions")
        );
        QCOMPARE(
            AiBranchGenerator::buildModelsUrl(QStringLiteral("https://api.deepseek.com/v1/chat/completions")),
            QStringLiteral("https://api.deepseek.com/v1/models")
        );
        QCOMPARE(
            AiBranchGenerator::buildModelsUrl(QStringLiteral("http://localhost:11434")),
            QStringLiteral("http://localhost:11434/v1/models")
        );

        // 2. 配置校验：云端需要 API Key，本地 Ollama 可免 Key
        AppSettings cloudCfg;
        cloudCfg.aiApiBaseUrl = QStringLiteral("https://api.openai.com/v1");
        cloudCfg.aiModel = QStringLiteral("gpt-4o-mini");
        QVERIFY(!AiBranchGenerator::validateSettings(cloudCfg));
        cloudCfg.aiApiKey = QStringLiteral("sk-demo");
        QVERIFY(AiBranchGenerator::validateSettings(cloudCfg));

        AppSettings localCfg;
        localCfg.aiApiBaseUrl = QStringLiteral("http://localhost:11434/v1");
        localCfg.aiModel = QStringLiteral("qwen2.5-coder:7b");
        QVERIFY(AiBranchGenerator::validateSettings(localCfg));

        // 3. 分支名清洗与合法性校验
        QCOMPARE(AiBranchGenerator::sanitizeBranchName(QStringLiteral("1. `Feat/SSO Token Refresh`")), QStringLiteral("feat/sso-token-refresh"));
        QCOMPARE(AiBranchGenerator::sanitizeBranchName(QStringLiteral("- fix/outbox..retry.lock (推荐)")), QStringLiteral("fix/outbox-retry"));
        QVERIFY(AiBranchGenerator::sanitizeBranchName(QStringLiteral("纯中文无英文")).isEmpty());
        QVERIFY(AiBranchGenerator::containsChinese(QStringLiteral("修复登录超时")));
        QVERIFY(!AiBranchGenerator::containsChinese(QStringLiteral("fix/login-timeout")));

        // 4. 多格式响应解析（标准 JSON 数组 / 代码块 + think 标签 / 编号纯文本回退）
        auto makeChatResp = [](const QString &content) -> QByteArray {
            QJsonObject msg;
            msg.insert(QStringLiteral("content"), content);
            QJsonObject choice;
            choice.insert(QStringLiteral("message"), msg);
            QJsonObject root;
            root.insert(QStringLiteral("choices"), QJsonArray{choice});
            return QJsonDocument(root).toJson(QJsonDocument::Compact);
        };

        const QByteArray jsonArrResp = makeChatResp(
            QStringLiteral("[\"feat/sso-login\", \"feat/refactor-sso-auth\", \"feat/sso-token-refresh\"]")
        );
        QCOMPARE(
            AiBranchGenerator::parseBranchCandidates(jsonArrResp),
            QStringList({QStringLiteral("feat/sso-login"), QStringLiteral("feat/refactor-sso-auth"), QStringLiteral("feat/sso-token-refresh")})
        );

        const QByteArray thinkFenceResp = makeChatResp(
            QStringLiteral("<think>先分析需求</think>\n```json\n[\"fix/retry-loop\", \"fix/token-refresh-loop\", \"fix/retry-loop\", \"hotfix/auth-loop\"]\n```")
        );
        QCOMPARE(
            AiBranchGenerator::parseBranchCandidates(thinkFenceResp),
            QStringList({QStringLiteral("fix/retry-loop"), QStringLiteral("fix/token-refresh-loop"), QStringLiteral("hotfix/auth-loop")})
        );

        const QByteArray numberedFallbackResp = makeChatResp(
            QStringLiteral("1. feat/branch-ai-gen\n2. feat/ai-branch-naming\n3. feat/smart-branch-name")
        );
        QCOMPARE(
            AiBranchGenerator::parseBranchCandidates(numberedFallbackResp),
            QStringList({QStringLiteral("feat/branch-ai-gen"), QStringLiteral("feat/ai-branch-naming"), QStringLiteral("feat/smart-branch-name")})
        );

        // 5. 模型列表解析与错误信息提取
        const QByteArray modelsResp = QJsonDocument(QJsonObject{
            {QStringLiteral("data"), QJsonArray{
                QJsonObject{{QStringLiteral("id"), QStringLiteral("gpt-4o-mini")}},
                QJsonObject{{QStringLiteral("id"), QStringLiteral("deepseek-chat")}},
                QJsonObject{{QStringLiteral("id"), QStringLiteral("gpt-4o-mini")}}
            }}
        }).toJson(QJsonDocument::Compact);
        QCOMPARE(
            AiBranchGenerator::parseModelsResponse(modelsResp),
            QStringList({QStringLiteral("deepseek-chat"), QStringLiteral("gpt-4o-mini")})
        );

        const QByteArray errResp = QJsonDocument(QJsonObject{
            {QStringLiteral("error"), QJsonObject{
                {QStringLiteral("message"), QStringLiteral("Incorrect API key provided")}
            }}
        }).toJson(QJsonDocument::Compact);
        QCOMPARE(
            AiBranchGenerator::extractApiErrorMessage(errResp, QStringLiteral("网络失败"), 401),
            QStringLiteral("HTTP 401: Incorrect API key provided")
        );

        qInfo("AI 分支名生成核心解析与校验通过");
    }
};

QTEST_MAIN(TestWorktreeCore)
#include "test_worktree_core.moc"
