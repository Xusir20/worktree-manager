#include "ui/BranchManagerDialog.h"

#include "core/IdeLauncher.h"
#include "core/MetadataStore.h"
#include "core/WorktreeService.h"
#include "ui/CreateWorktreeDialog.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace wt {

namespace {

enum ColumnIndex {
    ColCheck = 0,
    ColName = 1,
    ColStatus = 2,
    ColUpstream = 3,
    ColCommit = 4,
    ColDescription = 5,
    ColCount = 6
};

QWidget *createStatusBadgesWidget(const LocalBranchInfo &branch, QWidget *parent) {
    auto *wrap = new QWidget(parent);
    wrap->setAttribute(Qt::WA_TranslucentBackground);
    auto *layout = new QHBoxLayout(wrap);
    layout->setContentsMargins(4, 2, 4, 2);
    layout->setSpacing(4);

    auto addBadge = [&](const QString &text, const QString &badgeKind, const QString &tip = {}) {
        auto *lbl = new QLabel(text, wrap);
        lbl->setProperty("badge", badgeKind);
        if (!tip.isEmpty()) {
            lbl->setToolTip(tip);
        }
        layout->addWidget(lbl);
    };

    if (branch.isDefaultBranch) {
        addBadge(QStringLiteral("默认分支"), QStringLiteral("main"));
    }
    if (branch.isBoundToWorktree()) {
        addBadge(
            branch.boundToMainWorktree ? QStringLiteral("主仓库检出") : QStringLiteral("已绑定 Worktree"),
            QStringLiteral("ahead"),
            branch.boundWorktreePath
        );
    }
    if (branch.isMergedToDefault) {
        addBadge(QStringLiteral("已合入"), QStringLiteral("merged"));
    }
    if (branch.upstreamGone) {
        addBadge(QStringLiteral("远端已删"), QStringLiteral("warning"));
    }
    if (!branch.isDefaultBranch && !branch.isBoundToWorktree() && !branch.isMergedToDefault && !branch.upstreamGone) {
        addBadge(QStringLiteral("未合入"), QStringLiteral("dirty"));
    }

    layout->addStretch(1);
    return wrap;
}

QString formatUpstreamText(const LocalBranchInfo &branch) {
    if (branch.upstreamBranch.isEmpty()) {
        return QStringLiteral("无上游");
    }
    if (branch.upstreamGone) {
        return branch.upstreamBranch + QStringLiteral(" (已删除)");
    }
    if (branch.aheadCount > 0 || branch.behindCount > 0) {
        QStringList delta;
        if (branch.aheadCount > 0) {
            delta.append(QStringLiteral("领先%1").arg(branch.aheadCount));
        }
        if (branch.behindCount > 0) {
            delta.append(QStringLiteral("落后%1").arg(branch.behindCount));
        }
        return QStringLiteral("%1 (%2)").arg(branch.upstreamBranch, delta.join(QStringLiteral(" / ")));
    }
    return branch.upstreamBranch + QStringLiteral(" (已同步)");
}

} // namespace

BranchManagerDialog::BranchManagerDialog(
    const QList<ProjectInfo> &repos,
    const AppSettings &settings,
    const QList<IdeInfo> &installedIdes,
    MetadataStore *store,
    const QString &preselectedRepoPath,
    QWidget *parent
)
    : QDialog(parent),
      m_repos(repos),
      m_settings(settings),
      m_installedIdes(installedIdes),
      m_store(store) {
    setWindowTitle(QStringLiteral("本地分支管理"));
    resize(1040, 640);
    setMinimumSize(820, 500);

    setupUi(preselectedRepoPath);

    connect(&m_loadWatcher, &QFutureWatcher<QList<LocalBranchInfo>>::finished,
            this, &BranchManagerDialog::onBranchesLoaded);
    connect(&m_fetchWatcher, &QFutureWatcher<OperationResult>::finished,
            this, &BranchManagerDialog::onFetchAndPruneFinished);

    if (!m_repos.isEmpty()) {
        reloadBranchesAsync();
    } else {
        updateSummaryLabel();
        updateActionStates();
    }
}

BranchManagerDialog::~BranchManagerDialog() {
    m_loadWatcher.disconnect(this);
    m_fetchWatcher.disconnect(this);
    if (m_loadWatcher.isRunning()) {
        m_loadWatcher.waitForFinished();
    }
    if (m_fetchWatcher.isRunning()) {
        m_fetchWatcher.waitForFinished();
    }
}

void BranchManagerDialog::setupUi(const QString &preselectedRepoPath) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(10);

    // 顶部工具栏
    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(8);

    auto *repoLabel = new QLabel(QStringLiteral("仓库:"), this);
    m_repoCombo = new QComboBox(this);
    m_repoCombo->setMinimumWidth(200);
    int preIndex = 0;
    for (int i = 0; i < m_repos.size(); ++i) {
        const auto &r = m_repos.at(i);
        m_repoCombo->addItem(r.name, r.mainRepoPath);
        m_repoCombo->setItemData(i, r.mainRepoPath, Qt::ToolTipRole);
        if (!preselectedRepoPath.isEmpty() && r.mainRepoPath == preselectedRepoPath) {
            preIndex = i;
        }
    }
    if (!m_repos.isEmpty()) {
        m_repoCombo->setCurrentIndex(preIndex);
    }

    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索分支名、提交说明或备注..."));
    m_searchEdit->setClearButtonEnabled(true);

    m_filterCombo = new QComboBox(this);
    m_filterCombo->setFixedWidth(156);
    m_filterCombo->addItem(QStringLiteral("全部分支"), QStringLiteral("all"));
    m_filterCombo->addItem(QStringLiteral("未绑定 Worktree"), QStringLiteral("unbound"));
    m_filterCombo->addItem(QStringLiteral("已合入默认分支"), QStringLiteral("merged"));
    m_filterCombo->addItem(QStringLiteral("远端已删除 (gone)"), QStringLiteral("gone"));
    m_filterCombo->addItem(QStringLiteral("可安全清理"), QStringLiteral("safe_clean"));

    m_fetchPruneBtn = new QPushButton(QStringLiteral("Fetch && Prune"), this);
    m_fetchPruneBtn->setToolTip(QStringLiteral("执行 git fetch --all --prune，同步远端并刷新已删除上游标记"));
    m_refreshBtn = new QPushButton(QStringLiteral("刷新"), this);

    topRow->addWidget(repoLabel);
    topRow->addWidget(m_repoCombo);
    topRow->addWidget(m_searchEdit, 1);
    topRow->addWidget(m_filterCombo);
    topRow->addWidget(m_fetchPruneBtn);
    topRow->addWidget(m_refreshBtn);
    root->addLayout(topRow);

    // 主表格区域
    m_table = new QTableWidget(0, ColCount, this);
    m_table->setObjectName(QStringLiteral("BranchTable"));
    m_table->setHorizontalHeaderLabels({
        QStringLiteral("选"),
        QStringLiteral("分支名"),
        QStringLiteral("状态"),
        QStringLiteral("上游追踪"),
        QStringLiteral("最后提交"),
        QStringLiteral("分支备注")
    });
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(false);
    m_table->setShowGrid(false);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(36);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);

    auto *header = m_table->horizontalHeader();
    header->setStretchLastSection(false);
    header->setSectionResizeMode(ColCheck, QHeaderView::Fixed);
    m_table->setColumnWidth(ColCheck, 40);
    header->setSectionResizeMode(ColName, QHeaderView::Interactive);
    m_table->setColumnWidth(ColName, 210);
    header->setSectionResizeMode(ColStatus, QHeaderView::Interactive);
    m_table->setColumnWidth(ColStatus, 195);
    header->setSectionResizeMode(ColUpstream, QHeaderView::Interactive);
    m_table->setColumnWidth(ColUpstream, 185);
    header->setSectionResizeMode(ColCommit, QHeaderView::Stretch);
    header->setSectionResizeMode(ColDescription, QHeaderView::Interactive);
    m_table->setColumnWidth(ColDescription, 170);

    root->addWidget(m_table, 1);

    // 操作按钮栏
    auto *actionRow = new QHBoxLayout();
    actionRow->setSpacing(8);

    m_selectSafeBtn = new QPushButton(QStringLiteral("选中可安全清理"), this);
    m_selectSafeBtn->setToolTip(QStringLiteral("自动勾选当前列表中未绑定 Worktree 且已合入或远端已删的分支"));
    m_clearSelectBtn = new QPushButton(QStringLiteral("取消勾选"), this);
    m_createWtBtn = new QPushButton(QStringLiteral("新建 Worktree"), this);
    m_renameBtn = new QPushButton(QStringLiteral("重命名"), this);
    m_editDescBtn = new QPushButton(QStringLiteral("编辑备注"), this);

    m_deleteSafeBtn = new QPushButton(QStringLiteral("安全删除选中 (-d)"), this);
    m_deleteForceBtn = new QPushButton(QStringLiteral("强制删除选中 (-D)"), this);
    m_deleteForceBtn->setObjectName(QStringLiteral("DangerButton"));

    actionRow->addWidget(m_selectSafeBtn);
    actionRow->addWidget(m_clearSelectBtn);
    actionRow->addSpacing(8);
    actionRow->addWidget(m_createWtBtn);
    actionRow->addWidget(m_renameBtn);
    actionRow->addWidget(m_editDescBtn);
    actionRow->addStretch(1);
    actionRow->addWidget(m_deleteSafeBtn);
    actionRow->addWidget(m_deleteForceBtn);
    root->addLayout(actionRow);

    // 底部汇总与关闭
    auto *footerRow = new QHBoxLayout();
    footerRow->setSpacing(10);
    m_summaryLabel = new QLabel(QStringLiteral("正在加载本地分支..."), this);
    m_summaryLabel->setObjectName(QStringLiteral("CardPath"));
    auto *closeBtn = new QPushButton(QStringLiteral("关闭"), this);
    footerRow->addWidget(m_summaryLabel, 1);
    footerRow->addWidget(closeBtn);
    root->addLayout(footerRow);

    connect(m_repoCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        reloadBranchesAsync();
    });
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this]() {
        rebuildTable();
    });
    connect(m_filterCombo, &QComboBox::currentIndexChanged, this, [this]() {
        rebuildTable();
    });
    connect(m_fetchPruneBtn, &QPushButton::clicked, this, &BranchManagerDialog::handleFetchAndPrune);
    connect(m_refreshBtn, &QPushButton::clicked, this, &BranchManagerDialog::reloadBranchesAsync);
    connect(m_selectSafeBtn, &QPushButton::clicked, this, &BranchManagerDialog::handleSelectSafeCandidates);
    connect(m_clearSelectBtn, &QPushButton::clicked, this, &BranchManagerDialog::handleClearChecks);

    connect(m_createWtBtn, &QPushButton::clicked, this, [this]() {
        if (const LocalBranchInfo *br = selectedRowBranch()) {
            handleCreateWorktreeFromBranch(*br);
        }
    });
    connect(m_renameBtn, &QPushButton::clicked, this, [this]() {
        if (const LocalBranchInfo *br = selectedRowBranch()) {
            handleRenameBranch(*br);
        }
    });
    connect(m_editDescBtn, &QPushButton::clicked, this, [this]() {
        if (const LocalBranchInfo *br = selectedRowBranch()) {
            handleEditDescription(*br);
        }
    });
    connect(m_deleteSafeBtn, &QPushButton::clicked, this, [this]() {
        handleDeleteBranches(checkedBranchNames(), false);
    });
    connect(m_deleteForceBtn, &QPushButton::clicked, this, [this]() {
        handleDeleteBranches(checkedBranchNames(), true);
    });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    connect(m_table, &QTableWidget::itemSelectionChanged, this, &BranchManagerDialog::updateActionStates);
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (item && item->column() == ColCheck) {
            updateActionStates();
            updateSummaryLabel();
        }
    });
    connect(m_table, &QTableWidget::customContextMenuRequested,
            this, &BranchManagerDialog::handleTableContextMenu);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int col) {
        if (col != ColDescription || row < 0 || row >= m_visibleBranches.size()) {
            return;
        }
        handleEditDescription(m_visibleBranches.at(row));
    });
}

const ProjectInfo *BranchManagerDialog::currentRepo() const {
    const int idx = m_repoCombo->currentIndex();
    if (idx < 0 || idx >= m_repos.size()) {
        return nullptr;
    }
    return &m_repos.at(idx);
}

const LocalBranchInfo *BranchManagerDialog::findBranchByName(const QString &branchName) const {
    for (const auto &b : m_branches) {
        if (b.name == branchName) {
            return &b;
        }
    }
    return nullptr;
}

const LocalBranchInfo *BranchManagerDialog::selectedRowBranch() const {
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_visibleBranches.size()) {
        return nullptr;
    }
    return &m_visibleBranches.at(row);
}

QStringList BranchManagerDialog::checkedBranchNames() const {
    QStringList names;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        QTableWidgetItem *checkItem = m_table->item(row, ColCheck);
        if (checkItem != nullptr
            && (checkItem->flags() & Qt::ItemIsEnabled)
            && checkItem->checkState() == Qt::Checked) {
            if (row < m_visibleBranches.size()) {
                names.append(m_visibleBranches.at(row).name);
            }
        }
    }
    return names;
}

void BranchManagerDialog::setBusy(bool busy, const QString &hint) {
    m_isBusy = busy;
    m_repoCombo->setEnabled(!busy);
    m_fetchPruneBtn->setEnabled(!busy && currentRepo() != nullptr);
    m_refreshBtn->setEnabled(!busy && currentRepo() != nullptr);
    if (!hint.isEmpty()) {
        m_summaryLabel->setText(hint);
    }
    updateActionStates();
}

void BranchManagerDialog::reloadBranchesAsync() {
    const ProjectInfo *repo = currentRepo();
    if (repo == nullptr) {
        m_branches.clear();
        rebuildTable();
        return;
    }
    if (m_loadWatcher.isRunning()) {
        m_pendingReload = true;
        return;
    }

    m_pendingReload = false;
    const QString repoPath = repo->mainRepoPath;
    const QString defaultBranch = repo->defaultBranch;
    setBusy(true, QStringLiteral("正在扫描 %1 的本地分支...").arg(repo->name));

    auto future = QtConcurrent::run([repoPath, defaultBranch]() {
        return WorktreeService::listLocalBranchDetails(repoPath, defaultBranch);
    });
    m_loadWatcher.setFuture(future);
}

void BranchManagerDialog::onBranchesLoaded() {
    m_branches = m_loadWatcher.result();
    setBusy(false);

    if (m_pendingReload) {
        reloadBranchesAsync();
        return;
    }

    rebuildTable();
}

void BranchManagerDialog::rebuildTable() {
    const QString query = m_searchEdit->text().trimmed().toLower();
    const QString filterMode = m_filterCombo->currentData().toString();

    m_visibleBranches.clear();
    for (const auto &b : m_branches) {
        if (filterMode == QStringLiteral("unbound") && b.isBoundToWorktree()) {
            continue;
        }
        if (filterMode == QStringLiteral("merged") && !b.isMergedToDefault) {
            continue;
        }
        if (filterMode == QStringLiteral("gone") && !b.upstreamGone) {
            continue;
        }
        if (filterMode == QStringLiteral("safe_clean") && !b.isSafeCleanupCandidate()) {
            continue;
        }
        if (!query.isEmpty()) {
            const bool matched = b.name.toLower().contains(query)
                || b.lastCommitSubject.toLower().contains(query)
                || b.description.toLower().contains(query)
                || b.upstreamBranch.toLower().contains(query);
            if (!matched) {
                continue;
            }
        }
        m_visibleBranches.append(b);
    }

    m_table->blockSignals(true);
    m_table->setRowCount(0);
    m_table->setRowCount(m_visibleBranches.size());

    for (int row = 0; row < m_visibleBranches.size(); ++row) {
        const auto &b = m_visibleBranches.at(row);

        // Col 0: CheckBox
        auto *checkItem = new QTableWidgetItem();
        checkItem->setCheckState(Qt::Unchecked);
        if (b.isProtected()) {
            checkItem->setFlags(Qt::ItemIsSelectable);
            checkItem->setToolTip(QStringLiteral("受保护分支不可删除: ") + b.protectionReason());
        } else {
            checkItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        }
        m_table->setItem(row, ColCheck, checkItem);

        // Col 1: Branch Name
        QString displayName = b.name;
        if (b.isCurrentHead) {
            displayName = QStringLiteral("* ") + displayName;
        }
        auto *nameItem = new QTableWidgetItem(displayName);
        nameItem->setData(Qt::UserRole, b.name);
        if (b.isDefaultBranch || b.isCurrentHead) {
            QFont boldFont = nameItem->font();
            boldFont.setBold(true);
            nameItem->setFont(boldFont);
        }
        QString nameTip = b.name;
        if (b.isProtected()) {
            nameTip += QStringLiteral("\n保护原因: ") + b.protectionReason();
        }
        nameItem->setToolTip(nameTip);
        m_table->setItem(row, ColName, nameItem);

        // Col 2: Status Badges
        m_table->setCellWidget(row, ColStatus, createStatusBadgesWidget(b, m_table));

        // Col 3: Upstream
        const QString upstreamText = formatUpstreamText(b);
        auto *upItem = new QTableWidgetItem(upstreamText);
        upItem->setToolTip(upstreamText);
        m_table->setItem(row, ColUpstream, upItem);

        // Col 4: Last Commit
        const QString timeStr = b.lastCommitTime.isValid()
            ? b.lastCommitTime.toString(QStringLiteral("MM-dd HH:mm"))
            : QStringLiteral("--");
        const QString commitText = QStringLiteral("%1 · %2 %3")
            .arg(timeStr, b.shortCommit, b.lastCommitSubject);
        auto *commitItem = new QTableWidgetItem(commitText);
        commitItem->setToolTip(QStringLiteral("%1\n%2\n%3")
            .arg(b.fullCommit,
                 b.lastCommitTime.isValid() ? b.lastCommitTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QString(),
                 b.lastCommitSubject));
        m_table->setItem(row, ColCommit, commitItem);

        // Col 5: Description
        auto *descItem = new QTableWidgetItem(b.description);
        descItem->setToolTip(b.description.isEmpty()
            ? QStringLiteral("双击可填写分支备注（同步写入 git config）")
            : b.description);
        m_table->setItem(row, ColDescription, descItem);
    }

    m_table->blockSignals(false);
    updateActionStates();
    updateSummaryLabel();
}

void BranchManagerDialog::updateActionStates() {
    const bool hasRepo = (currentRepo() != nullptr);
    const LocalBranchInfo *cur = selectedRowBranch();
    const int checkedCount = checkedBranchNames().size();

    bool hasSafeVisible = false;
    for (const auto &b : m_visibleBranches) {
        if (b.isSafeCleanupCandidate()) {
            hasSafeVisible = true;
            break;
        }
    }

    m_selectSafeBtn->setEnabled(!m_isBusy && hasRepo && hasSafeVisible);
    m_clearSelectBtn->setEnabled(!m_isBusy && checkedCount > 0);
    m_createWtBtn->setEnabled(!m_isBusy && cur != nullptr && !cur->isBoundToWorktree());
    m_renameBtn->setEnabled(!m_isBusy && cur != nullptr);
    m_editDescBtn->setEnabled(!m_isBusy && cur != nullptr);

    m_deleteSafeBtn->setEnabled(!m_isBusy && checkedCount > 0);
    m_deleteForceBtn->setEnabled(!m_isBusy && checkedCount > 0);
    if (checkedCount > 0) {
        m_deleteSafeBtn->setText(QStringLiteral("安全删除选中 (%1)").arg(checkedCount));
        m_deleteForceBtn->setText(QStringLiteral("强制删除选中 (%1)").arg(checkedCount));
    } else {
        m_deleteSafeBtn->setText(QStringLiteral("安全删除选中 (-d)"));
        m_deleteForceBtn->setText(QStringLiteral("强制删除选中 (-D)"));
    }
}

void BranchManagerDialog::updateSummaryLabel() {
    if (m_isBusy) {
        return;
    }
    const ProjectInfo *repo = currentRepo();
    if (repo == nullptr) {
        m_summaryLabel->setText(QStringLiteral("暂无可管理的 Git 仓库"));
        return;
    }

    int unboundCount = 0;
    int safeCount = 0;
    for (const auto &b : m_branches) {
        if (!b.isBoundToWorktree()) {
            ++unboundCount;
        }
        if (b.isSafeCleanupCandidate()) {
            ++safeCount;
        }
    }
    const int checkedCount = checkedBranchNames().size();
    m_summaryLabel->setText(
        QStringLiteral("共 %1 个本地分支（当前显示 %2 个）· 未绑定 Worktree %3 个 · 可安全清理 %4 个 · 已勾选 %5 个")
            .arg(m_branches.size())
            .arg(m_visibleBranches.size())
            .arg(unboundCount)
            .arg(safeCount)
            .arg(checkedCount)
    );
}

void BranchManagerDialog::handleFetchAndPrune() {
    const ProjectInfo *repo = currentRepo();
    if (repo == nullptr || m_isBusy || m_fetchWatcher.isRunning()) {
        return;
    }
    const QString repoPath = repo->mainRepoPath;
    setBusy(true, QStringLiteral("正在对 %1 执行 git fetch --all --prune...").arg(repo->name));

    auto future = QtConcurrent::run([repoPath]() {
        return WorktreeService::fetchAndPrune(repoPath);
    });
    m_fetchWatcher.setFuture(future);
}

void BranchManagerDialog::onFetchAndPruneFinished() {
    const OperationResult res = m_fetchWatcher.result();
    setBusy(false);
    if (!res.ok) {
        QMessageBox::warning(this, QStringLiteral("Fetch && Prune 失败"), res.message);
        updateSummaryLabel();
        return;
    }
    m_hasChanges = true;
    reloadBranchesAsync();
}

void BranchManagerDialog::handleSelectSafeCandidates() {
    m_table->blockSignals(true);
    for (int row = 0; row < m_visibleBranches.size(); ++row) {
        QTableWidgetItem *checkItem = m_table->item(row, ColCheck);
        if (checkItem != nullptr && (checkItem->flags() & Qt::ItemIsEnabled)) {
            checkItem->setCheckState(
                m_visibleBranches.at(row).isSafeCleanupCandidate() ? Qt::Checked : Qt::Unchecked
            );
        }
    }
    m_table->blockSignals(false);
    updateActionStates();
    updateSummaryLabel();
}

void BranchManagerDialog::handleClearChecks() {
    m_table->blockSignals(true);
    for (int row = 0; row < m_table->rowCount(); ++row) {
        QTableWidgetItem *checkItem = m_table->item(row, ColCheck);
        if (checkItem != nullptr && (checkItem->flags() & Qt::ItemIsEnabled)) {
            checkItem->setCheckState(Qt::Unchecked);
        }
    }
    m_table->blockSignals(false);
    updateActionStates();
    updateSummaryLabel();
}

void BranchManagerDialog::handleDeleteBranches(const QStringList &branchNames, bool force) {
    const ProjectInfo *repo = currentRepo();
    if (repo == nullptr || branchNames.isEmpty()) {
        return;
    }

    QString previewList;
    const int maxShow = 12;
    for (int i = 0; i < branchNames.size() && i < maxShow; ++i) {
        previewList += QStringLiteral("  - ") + branchNames.at(i) + QLatin1Char('\n');
    }
    if (branchNames.size() > maxShow) {
        previewList += QStringLiteral("  ... 共 %1 个分支\n").arg(branchNames.size());
    }

    const QString title = force
        ? QStringLiteral("确认强制删除本地分支 (-D)")
        : QStringLiteral("确认安全删除本地分支 (-d)");
    const QString body = force
        ? QStringLiteral("即将强制删除以下 %1 个本地分支（未合入的本地提交将失去分支引用，请谨慎操作）：\n\n%2\n确定继续吗？")
              .arg(branchNames.size())
              .arg(previewList)
        : QStringLiteral("即将安全删除以下 %1 个本地分支（若存在未合入提交，Git 将自动拒绝删除）：\n\n%2\n确定继续吗？")
              .arg(branchNames.size())
              .arg(previewList);

    const auto reply = QMessageBox::question(
        this,
        title,
        body,
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No
    );
    if (reply != QMessageBox::Yes) {
        return;
    }

    const OperationResult res = WorktreeService::deleteLocalBranches(
        repo->mainRepoPath,
        branchNames,
        force,
        repo->defaultBranch
    );

    if (!res.ok) {
        QMessageBox::warning(this, QStringLiteral("删除分支失败"), res.message);
        return;
    }

    m_hasChanges = true;
    if (!res.warnings.isEmpty()) {
        QMessageBox::information(
            this,
            res.message,
            QStringLiteral("以下分支未能删除：\n\n") + res.warnings.join(QLatin1Char('\n'))
        );
    }
    reloadBranchesAsync();
}

void BranchManagerDialog::handleRenameBranch(const LocalBranchInfo &branch) {
    const ProjectInfo *repo = currentRepo();
    if (repo == nullptr) {
        return;
    }

    bool ok = false;
    const QString newName = QInputDialog::getText(
        this,
        QStringLiteral("重命名本地分支"),
        QStringLiteral("将分支 %1 重命名为:").arg(branch.name),
        QLineEdit::Normal,
        branch.name,
        &ok
    );
    if (!ok) {
        return;
    }

    const OperationResult res = WorktreeService::renameLocalBranch(
        repo->mainRepoPath,
        branch.name,
        newName
    );
    if (!res.ok) {
        QMessageBox::warning(this, QStringLiteral("重命名失败"), res.message);
        return;
    }

    m_hasChanges = true;
    reloadBranchesAsync();
}

void BranchManagerDialog::handleEditDescription(const LocalBranchInfo &branch) {
    const ProjectInfo *repo = currentRepo();
    if (repo == nullptr) {
        return;
    }

    bool ok = false;
    const QString newDesc = QInputDialog::getText(
        this,
        QStringLiteral("编辑分支备注 - %1").arg(branch.name),
        QStringLiteral("填写分支说明（同步写入 git config branch.%1.description，留空清除）:").arg(branch.name),
        QLineEdit::Normal,
        branch.description,
        &ok
    );
    if (!ok) {
        return;
    }

    if (!WorktreeService::updateBranchDescription(repo->mainRepoPath, branch.name, newDesc)) {
        QMessageBox::warning(this, QStringLiteral("保存失败"), QStringLiteral("写入 git config 分支描述失败"));
        return;
    }

    m_hasChanges = true;
    reloadBranchesAsync();
}

void BranchManagerDialog::handleCreateWorktreeFromBranch(const LocalBranchInfo &branch) {
    const ProjectInfo *repo = currentRepo();
    if (repo == nullptr || branch.isBoundToWorktree()) {
        return;
    }

    CreateWorktreeDialog dialog(m_repos, m_settings, repo->mainRepoPath, this, branch.name, m_store);
    connect(&dialog, &CreateWorktreeDialog::settingsUpdated, this, [this](const AppSettings &updated) {
        m_settings = updated;
    });
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const CreateWorktreeRequest req = dialog.buildRequest();
    const OperationResult res = WorktreeService::createWorktree(req, m_store);
    if (!res.ok) {
        QMessageBox::warning(this, QStringLiteral("创建失败"), res.message);
        return;
    }

    m_hasChanges = true;
    const int curIdx = m_repoCombo->currentIndex();
    if (curIdx >= 0 && curIdx < m_repos.size()) {
        WorktreeInfo addedWt;
        addedWt.path = res.createdPath;
        addedWt.repoPath = req.repoPath;
        addedWt.repoName = req.repoName;
        addedWt.branch = req.branchName;
        m_repos[curIdx].worktrees.append(addedWt);
    }
    if (!res.warnings.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("创建成功（含提示）"), res.warnings.join(QLatin1Char('\n')));
    }

    if (dialog.openIdeAfterCreate()) {
        QString ideId = repo->effectiveIdeId();
        if (ideId.isEmpty()) {
            ideId = m_settings.defaultIdeId;
        }
        const IdeInfo *ide = IdeLauncher::findIdeById(m_installedIdes, ideId);
        if (ide == nullptr && !m_installedIdes.isEmpty()) {
            ide = &m_installedIdes.first();
        }
        if (ide != nullptr) {
            IdeOpenOptions options;
            options.repoPath = req.repoPath;
            options.isWorkspaceFolder = false;
            const IdeInfo ideCopy = *ide;
            IdeLauncher::openInIdeAsync(
                this,
                ideCopy,
                res.createdPath,
                options,
                [this](const IdeOpenResult &openRes) {
                    if (!openRes.ok) {
                        QMessageBox::warning(this, QStringLiteral("打开 IDE 失败"), openRes.errorMessage);
                    }
                }
            );
        }
    }

    reloadBranchesAsync();
}

void BranchManagerDialog::handleTableContextMenu(const QPoint &pos) {
    QTableWidgetItem *item = m_table->itemAt(pos);
    if (item == nullptr) {
        return;
    }
    const int row = item->row();
    if (row < 0 || row >= m_visibleBranches.size()) {
        return;
    }
    m_table->selectRow(row);
    const LocalBranchInfo branch = m_visibleBranches.at(row);

    QMenu menu(this);
    QAction *createWtAct = menu.addAction(QStringLiteral("基于此分支新建 Worktree..."));
    createWtAct->setEnabled(!branch.isBoundToWorktree());
    connect(createWtAct, &QAction::triggered, this, [this, branch]() {
        handleCreateWorktreeFromBranch(branch);
    });

    QAction *renameAct = menu.addAction(QStringLiteral("重命名分支..."));
    connect(renameAct, &QAction::triggered, this, [this, branch]() {
        handleRenameBranch(branch);
    });

    QAction *descAct = menu.addAction(QStringLiteral("编辑分支备注..."));
    connect(descAct, &QAction::triggered, this, [this, branch]() {
        handleEditDescription(branch);
    });

    menu.addSeparator();

    QAction *delSafeAct = menu.addAction(QStringLiteral("安全删除分支 (-d)..."));
    delSafeAct->setEnabled(!branch.isProtected());
    connect(delSafeAct, &QAction::triggered, this, [this, branch]() {
        handleDeleteBranches({branch.name}, false);
    });

    QAction *delForceAct = menu.addAction(QStringLiteral("强制删除分支 (-D)..."));
    delForceAct->setEnabled(!branch.isProtected());
    connect(delForceAct, &QAction::triggered, this, [this, branch]() {
        handleDeleteBranches({branch.name}, true);
    });

    menu.exec(m_table->viewport()->mapToGlobal(pos));
}

} // namespace wt
