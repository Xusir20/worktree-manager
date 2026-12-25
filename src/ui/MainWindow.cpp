#include "ui/MainWindow.h"

#include "core/GitRunner.h"
#include "core/IdeLauncher.h"
#include "core/MetadataStore.h"
#include "core/RepoScanner.h"
#include "core/WorktreeService.h"
#include "ui/BranchManagerDialog.h"
#include "ui/CleanConfirmDialog.h"
#include "ui/CreateWorktreeDialog.h"
#include "ui/SettingsDialog.h"
#include "ui/WorktreeCard.h"

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QStatusBar>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>
#include <QtConcurrent>

#include <algorithm>

namespace wt {

MainWindow::MainWindow(MetadataStore *store, QWidget *parent)
    : QMainWindow(parent), m_store(store) {
    setWindowTitle(QStringLiteral("Worktree Manager"));
    resize(1140, 740);
    setMinimumSize(880, 560);

    m_settings = m_store->loadSettings();
    m_installedIdes = IdeLauncher::detectInstalledIdes();

    setupUi();
    applyTheme(m_settings.theme);

    connect(&m_scanWatcher, &QFutureWatcher<QList<ProjectInfo>>::finished, this, &MainWindow::onScanFinished);

    // Keyboard shortcuts: Cmd+K focuses search, Cmd+N creates worktree, Cmd+R refreshes
    auto *searchShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+K")), this);
    connect(searchShortcut, &QShortcut::activated, this, [this]() {
        m_searchEdit->setFocus();
        m_searchEdit->selectAll();
    });
    auto *newShortcut = new QShortcut(QKeySequence::New, this);
    connect(newShortcut, &QShortcut::activated, this, &MainWindow::openCreateWorktreeDialog);
    auto *branchShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+B")), this);
    connect(branchShortcut, &QShortcut::activated, this, [this]() { openBranchManagerDialog(); });
    auto *refreshShortcut = new QShortcut(QKeySequence::Refresh, this);
    connect(refreshShortcut, &QShortcut::activated, this, [this]() { refreshAsync(false); });

    refreshAsync(false);
}

void MainWindow::applyTheme(const QString &themeName) {
    const QString path = (themeName == QStringLiteral("dark"))
        ? QStringLiteral(":/styles/theme_dark.qss")
        : QStringLiteral(":/styles/theme_light.qss");
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) {
        qApp->setStyleSheet(QString::fromUtf8(f.readAll()));
    }
}

void MainWindow::setupUi() {
    auto *central = new QWidget(this);
    auto *mainLayout = new QHBoxLayout(central);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    // Left Sidebar
    auto *sidebar = new QWidget(central);
    sidebar->setObjectName(QStringLiteral("Sidebar"));
    sidebar->setFixedWidth(268);
    auto *sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(10, 14, 10, 12);
    sideLayout->setSpacing(4);

    auto *title = new QLabel(QStringLiteral("Worktree Manager"), sidebar);
    title->setObjectName(QStringLiteral("AppTitle"));
    sideLayout->addWidget(title);

    auto *viewHeader = new QLabel(QStringLiteral("全局视图"), sidebar);
    viewHeader->setObjectName(QStringLiteral("SectionHeader"));
    sideLayout->addWidget(viewHeader);

    m_filterList = new QListWidget(sidebar);
    m_filterList->setObjectName(QStringLiteral("NavList"));
    m_filterList->setFixedHeight(108);
    sideLayout->addWidget(m_filterList);

    auto *projHeaderRow = new QHBoxLayout();
    projHeaderRow->setContentsMargins(0, 0, 0, 0);
    auto *projHeader = new QLabel(QStringLiteral("全部项目"), sidebar);
    projHeader->setObjectName(QStringLiteral("SectionHeader"));
    auto *addProjBtn = new QPushButton(QStringLiteral("+ 添加项目"), sidebar);
    addProjBtn->setObjectName(QStringLiteral("GhostButton"));
    addProjBtn->setToolTip(QStringLiteral("手动添加单个项目或包含多个工作树的文件夹"));
    projHeaderRow->addWidget(projHeader);
    projHeaderRow->addStretch(1);
    projHeaderRow->addWidget(addProjBtn);
    sideLayout->addLayout(projHeaderRow);

    m_projectTree = new QTreeWidget(sidebar);
    m_projectTree->setObjectName(QStringLiteral("ProjectTree"));
    m_projectTree->setHeaderHidden(true);
    m_projectTree->setRootIsDecorated(true);
    m_projectTree->setIndentation(16);
    m_projectTree->setUniformRowHeights(true);
    m_projectTree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_projectTree->setTextElideMode(Qt::ElideRight);
    m_projectTree->setContextMenuPolicy(Qt::CustomContextMenu);
    sideLayout->addWidget(m_projectTree, 1);

    m_branchManagerBtn = new QPushButton(QStringLiteral("本地分支管理"), sidebar);
    m_branchManagerBtn->setToolTip(QStringLiteral("独立查看、筛选与批量清理各仓库的本地分支 (Cmd+B)"));
    sideLayout->addWidget(m_branchManagerBtn);

    m_recycleDirBtn = new QPushButton(QStringLiteral("打开回收目录 (0)"), sidebar);
    m_recycleDirBtn->setToolTip(m_settings.recycleDir);
    sideLayout->addWidget(m_recycleDirBtn);

    auto *sideFooter = new QHBoxLayout();
    sideFooter->setSpacing(6);
    auto *settingsBtn = new QPushButton(QStringLiteral("偏好设置"), sidebar);
    m_refreshBtn = new QPushButton(QStringLiteral("刷新"), sidebar);
    sideFooter->addWidget(settingsBtn, 1);
    sideFooter->addWidget(m_refreshBtn);
    sideLayout->addLayout(sideFooter);

    mainLayout->addWidget(sidebar);

    // Right Content Area
    auto *rightPane = new QWidget(central);
    auto *rightLayout = new QVBoxLayout(rightPane);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);

    auto *topBar = new QWidget(rightPane);
    topBar->setObjectName(QStringLiteral("TopBar"));
    auto *topBarLayout = new QHBoxLayout(topBar);
    topBarLayout->setContentsMargins(16, 12, 16, 12);
    topBarLayout->setSpacing(10);

    m_searchEdit = new QLineEdit(topBar);
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索项目名、分支名、中文备注或路径 (Cmd+K)..."));
    m_searchEdit->setClearButtonEnabled(true);
    topBarLayout->addWidget(m_searchEdit, 1);

    m_statusFilterCombo = new QComboBox(topBar);
    m_statusFilterCombo->setFixedWidth(108);
    m_statusFilterCombo->addItem(QStringLiteral("全部状态"), QStringLiteral(""));
    for (const QString &key : allStatusKeys()) {
        m_statusFilterCombo->addItem(statusLabel(key), key);
    }
    topBarLayout->addWidget(m_statusFilterCombo);

    m_projectIdeLabel = new QLabel(QStringLiteral("默认 IDE:"), topBar);
    m_projectIdeCombo = new QComboBox(topBar);
    m_projectIdeCombo->setMinimumWidth(140);
    m_projectIdeLabel->hide();
    m_projectIdeCombo->hide();
    topBarLayout->addWidget(m_projectIdeLabel);
    topBarLayout->addWidget(m_projectIdeCombo);

    m_openFolderBtn = new QPushButton(QStringLiteral("打开该文件夹"), topBar);
    m_openFolderBtn->hide();
    topBarLayout->addWidget(m_openFolderBtn);

    auto *newBtn = new QPushButton(QStringLiteral("+ 新建 Worktree"), topBar);
    newBtn->setObjectName(QStringLiteral("PrimaryButton"));
    topBarLayout->addWidget(newBtn);

    rightLayout->addWidget(topBar);

    auto *scrollArea = new QScrollArea(rightPane);
    scrollArea->setObjectName(QStringLiteral("CardScrollArea"));
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);

    m_cardContainer = new QWidget(scrollArea);
    m_cardContainer->setObjectName(QStringLiteral("CardContainer"));
    m_cardLayout = new QVBoxLayout(m_cardContainer);
    m_cardLayout->setContentsMargins(16, 14, 16, 16);
    m_cardLayout->setSpacing(10);
    m_cardLayout->addStretch(1);

    scrollArea->setWidget(m_cardContainer);
    rightLayout->addWidget(scrollArea, 1);

    mainLayout->addWidget(rightPane, 1);
    setCentralWidget(central);

    statusBar()->showMessage(QStringLiteral("正在扫描项目..."));

    connect(addProjBtn, &QPushButton::clicked, this, &MainWindow::handleAddManualProject);
    connect(m_projectTree, &QTreeWidget::customContextMenuRequested, this, &MainWindow::handleProjectListContextMenu);
    connect(m_openFolderBtn, &QPushButton::clicked, this, &MainWindow::handleOpenSelectedFolderInIde);
    connect(m_branchManagerBtn, &QPushButton::clicked, this, [this]() { openBranchManagerDialog(); });
    connect(m_recycleDirBtn, &QPushButton::clicked, this, &MainWindow::handleOpenRecycleDir);
    connect(settingsBtn, &QPushButton::clicked, this, &MainWindow::openSettingsDialog);
    connect(m_refreshBtn, &QPushButton::clicked, this, [this]() { refreshAsync(false); });
    connect(newBtn, &QPushButton::clicked, this, &MainWindow::openCreateWorktreeDialog);
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this]() { rebuildCards(); });
    connect(m_statusFilterCombo, &QComboBox::currentIndexChanged, this, [this]() { rebuildCards(); });

    connect(m_filterList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!item) return;
        m_projectTree->clearSelection();
        m_selectedRepoPath.clear();
        m_selectedWorktreePath.clear();
        const QString mode = item->data(Qt::UserRole).toString();
        if (mode == QStringLiteral("dirty")) {
            m_navMode = NavMode::Dirty;
        } else if (mode == QStringLiteral("clean")) {
            m_navMode = NavMode::CleanCandidates;
        } else {
            m_navMode = NavMode::All;
        }
        updateTopProjectIdeBar();
        rebuildCards();
    });

    connect(m_projectTree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item, int) {
        if (!item) return;
        m_filterList->clearSelection();
        const QString nodeType = item->data(0, Qt::UserRole).toString();
        m_selectedRepoPath = item->data(0, Qt::UserRole + 1).toString();
        if (nodeType == QStringLiteral("worktree")) {
            m_navMode = NavMode::Worktree;
            m_selectedWorktreePath = item->data(0, Qt::UserRole + 2).toString();
        } else {
            m_navMode = NavMode::Project;
            m_selectedWorktreePath.clear();
        }
        updateTopProjectIdeBar();
        rebuildCards();
    });

    connect(m_projectTree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *item) {
        if (!item) return;
        if (item->data(0, Qt::UserRole).toString() == QStringLiteral("project")) {
            m_expandedFolders.insert(item->data(0, Qt::UserRole + 1).toString());
        }
    });

    connect(m_projectTree, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem *item) {
        if (!item) return;
        if (item->data(0, Qt::UserRole).toString() == QStringLiteral("project")) {
            m_expandedFolders.remove(item->data(0, Qt::UserRole + 1).toString());
        }
    });

    connect(m_projectIdeCombo, &QComboBox::activated, this, [this](int) {
        if ((m_navMode != NavMode::Project && m_navMode != NavMode::Worktree) || m_selectedRepoPath.isEmpty()) {
            return;
        }
        const QString chosenIdeId = m_projectIdeCombo->currentData().toString();
        for (auto &p : m_projects) {
            if (p.mainRepoPath == m_selectedRepoPath) {
                p.preferredIdeId = chosenIdeId;
                ProjectConfig cfg;
                cfg.repoPath = p.mainRepoPath;
                cfg.preferredIdeId = p.preferredIdeId;
                cfg.syncFiles = p.syncFiles;
                cfg.syncMode = p.syncMode;
                m_store->saveProjectConfig(cfg);
                break;
            }
        }
        updateTopProjectIdeBar();
        rebuildCards();
        emit projectsUpdated(m_projects, m_installedIdes, m_settings.defaultIdeId);
    });
}

void MainWindow::refreshAsync(bool silent) {
    if (m_isScanning) {
        return;
    }
    m_isScanning = true;
    m_refreshBtn->setEnabled(false);
    if (!silent) {
        statusBar()->showMessage(QStringLiteral("正在并发扫描所有项目与工作树状态..."));
    }

    const QStringList scanRoots = m_settings.scanRoots;
    const QStringList excludedDirs = {m_settings.recycleDir};
    const QStringList manualProjects = m_store->loadManualProjects();
    const auto metaMap = m_store->loadAllWorktreeMeta();
    const auto projCfgMap = m_store->loadAllProjectConfigs();
    const auto ides = m_installedIdes;

    auto future = QtConcurrent::run([scanRoots, excludedDirs, manualProjects, metaMap, projCfgMap, ides]() {
        return RepoScanner::scanAllProjects(scanRoots, metaMap, projCfgMap, ides, excludedDirs, manualProjects);
    });
    m_scanWatcher.setFuture(future);
}

void MainWindow::onScanFinished() {
    m_projects = m_scanWatcher.result();
    m_isScanning = false;
    m_lastScanTime = QDateTime::currentDateTime();
    m_refreshBtn->setEnabled(true);

    rebuildSidebar();
    updateRecycleButtonText();
    updateTopProjectIdeBar();
    rebuildCards();

    int totalWt = 0;
    int dirtyWt = 0;
    int mergedWt = 0;
    for (const auto &p : m_projects) {
        for (const auto &wtItem : p.worktrees) {
            ++totalWt;
            if (wtItem.isDirty()) ++dirtyWt;
            if (wtItem.isCleanupViewItem()) ++mergedWt;
        }
    }

    statusBar()->showMessage(
        QStringLiteral("已扫描 %1 个项目，共 %2 个工作树（%3 个有改动，%4 个已合入/待清理）· 刷新于 %5")
            .arg(m_projects.size())
            .arg(totalWt)
            .arg(dirtyWt)
            .arg(mergedWt)
            .arg(m_lastScanTime.toString(QStringLiteral("HH:mm:ss")))
    );

    emit projectsUpdated(m_projects, m_installedIdes, m_settings.defaultIdeId);
}

void MainWindow::rebuildSidebar() {
    int totalWt = 0;
    int dirtyWt = 0;
    int cleanCand = 0;
    for (const auto &p : m_projects) {
        for (const auto &wtItem : p.worktrees) {
            ++totalWt;
            if (wtItem.isDirty()) ++dirtyWt;
            if (wtItem.isCleanupViewItem()) ++cleanCand;
        }
    }

    m_filterList->clear();
    auto *allItem = new QListWidgetItem(QStringLiteral("全部工作树  (%1)").arg(totalWt), m_filterList);
    allItem->setData(Qt::UserRole, QStringLiteral("all"));
    auto *dirtyItem = new QListWidgetItem(QStringLiteral("有未提交改动  (%1)").arg(dirtyWt), m_filterList);
    dirtyItem->setData(Qt::UserRole, QStringLiteral("dirty"));
    auto *cleanItem = new QListWidgetItem(QStringLiteral("已合入 / 待清理  (%1)").arg(cleanCand), m_filterList);
    cleanItem->setData(Qt::UserRole, QStringLiteral("clean"));

    if (m_navMode == NavMode::All) m_filterList->setCurrentRow(0);
    else if (m_navMode == NavMode::Dirty) m_filterList->setCurrentRow(1);
    else if (m_navMode == NavMode::CleanCandidates) m_filterList->setCurrentRow(2);

    m_projectTree->blockSignals(true);
    m_projectTree->clear();

    QTreeWidgetItem *itemToSelect = nullptr;
    for (const auto &p : m_projects) {
        const int dirty = p.dirtyWorktreeCount();
        const QString prefix = p.isWorkspaceFolder ? QStringLiteral("[目录] ") : QString();
        QString label = QStringLiteral("%1%2 (%3)").arg(prefix, p.name).arg(p.worktrees.size());
        if (dirty > 0) {
            label += QStringLiteral(" · %1改").arg(dirty);
        }
        if (!p.note.trimmed().isEmpty()) {
            label += QStringLiteral(" — ") + p.note.trimmed();
        }

        auto *topItem = new QTreeWidgetItem(m_projectTree);
        topItem->setText(0, label);
        topItem->setData(0, Qt::UserRole, QStringLiteral("project"));
        topItem->setData(0, Qt::UserRole + 1, p.mainRepoPath);

        const QDateTime modTime = p.lastModifiedTime();
        QString tip;
        if (!p.note.trimmed().isEmpty()) {
            tip += QStringLiteral("备注: ") + p.note.trimmed() + QLatin1Char('\n');
        }
        tip += p.mainRepoPath;
        if (p.isManualProject) {
            tip += QStringLiteral("\n（手动添加，右键可编辑备注或从列表移除）");
        } else {
            tip += QStringLiteral("\n（右键可添加或编辑项目备注）");
        }
        if (modTime.isValid()) {
            tip += QStringLiteral("\n最近修改: ") + modTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        }
        topItem->setToolTip(0, tip);

        if (m_navMode == NavMode::Project && p.mainRepoPath == m_selectedRepoPath) {
            itemToSelect = topItem;
        }

        // 组合文件夹构建可展开的二级工作树子节点
        if (p.isWorkspaceFolder) {
            if (!m_knownWorkspaceFolders.contains(p.mainRepoPath)) {
                m_knownWorkspaceFolders.insert(p.mainRepoPath);
                m_expandedFolders.insert(p.mainRepoPath);
            }

            for (const auto &wtItem : p.worktrees) {
                QString childLabel = QStringLiteral("%1 · %2").arg(wtItem.repoName, wtItem.branch);
                if (wtItem.isDirty()) {
                    childLabel += QStringLiteral(" *");
                }
                if (!wtItem.displayNote().isEmpty()) {
                    childLabel += QStringLiteral(" — ") + wtItem.displayNote();
                }
                auto *child = new QTreeWidgetItem(topItem);
                child->setText(0, childLabel);
                child->setData(0, Qt::UserRole, QStringLiteral("worktree"));
                child->setData(0, Qt::UserRole + 1, p.mainRepoPath);
                child->setData(0, Qt::UserRole + 2, wtItem.path);

                QString childTip;
                if (!wtItem.displayNote().isEmpty()) {
                    childTip += QStringLiteral("备注: ") + wtItem.displayNote() + QLatin1Char('\n');
                }
                childTip += QStringLiteral("%1 / %2\n%3\n（右键可编辑工作树备注）").arg(wtItem.repoName, wtItem.branch, wtItem.path);
                child->setToolTip(0, childTip);

                if (m_navMode == NavMode::Worktree
                    && p.mainRepoPath == m_selectedRepoPath
                    && wtItem.path == m_selectedWorktreePath) {
                    itemToSelect = child;
                }
            }

            topItem->setExpanded(m_expandedFolders.contains(p.mainRepoPath));
        }
    }

    if (m_navMode == NavMode::Project || m_navMode == NavMode::Worktree) {
        if (itemToSelect != nullptr) {
            m_projectTree->setCurrentItem(itemToSelect);
            if (QTreeWidgetItem *parentItem = itemToSelect->parent()) {
                parentItem->setExpanded(true);
                m_expandedFolders.insert(parentItem->data(0, Qt::UserRole + 1).toString());
            }
        } else {
            m_navMode = NavMode::All;
            m_selectedRepoPath.clear();
            m_selectedWorktreePath.clear();
            m_filterList->setCurrentRow(0);
        }
    }
    m_projectTree->blockSignals(false);
}

void MainWindow::updateTopProjectIdeBar() {
    if ((m_navMode != NavMode::Project && m_navMode != NavMode::Worktree) || m_selectedRepoPath.isEmpty()) {
        m_projectIdeLabel->hide();
        m_projectIdeCombo->hide();
        m_openFolderBtn->hide();
        return;
    }

    const ProjectInfo *targetProject = nullptr;
    for (const auto &p : m_projects) {
        if (p.mainRepoPath == m_selectedRepoPath) {
            targetProject = &p;
            break;
        }
    }
    if (!targetProject) {
        m_projectIdeLabel->hide();
        m_projectIdeCombo->hide();
        m_openFolderBtn->hide();
        return;
    }

    m_projectIdeCombo->blockSignals(true);
    m_projectIdeCombo->clear();
    const IdeInfo *inferred = IdeLauncher::findIdeById(m_installedIdes, targetProject->inferredIdeId);
    m_projectIdeCombo->addItem(
        inferred ? QStringLiteral("自动 (%1)").arg(inferred->name) : QStringLiteral("自动推断"),
        QStringLiteral("")
    );
    for (const auto &ide : m_installedIdes) {
        m_projectIdeCombo->addItem(ide.icon, ide.name, ide.id);
    }
    const int idx = m_projectIdeCombo->findData(targetProject->preferredIdeId);
    m_projectIdeCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    m_projectIdeCombo->blockSignals(false);

    m_projectIdeLabel->show();
    m_projectIdeCombo->show();

    if (targetProject->isWorkspaceFolder) {
        const IdeInfo *effIde = resolveEffectiveIde(*targetProject);
        if (effIde != nullptr) {
            m_openFolderBtn->setText(QStringLiteral("在 %1 打开文件夹").arg(effIde->name));
            m_openFolderBtn->setIcon(effIde->icon);
            m_openFolderBtn->setIconSize(QSize(16, 16));
        } else {
            m_openFolderBtn->setText(QStringLiteral("打开该文件夹"));
            m_openFolderBtn->setIcon(QIcon());
        }
        m_openFolderBtn->show();
    } else {
        m_openFolderBtn->hide();
    }
}

void MainWindow::rebuildCards() {
    while (QLayoutItem *item = m_cardLayout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }

    const QString query = m_searchEdit->text().trimmed().toLower();
    const QString statusFilter = m_statusFilterCombo->currentData().toString();

    struct CardEntry {
        WorktreeInfo wt;
        ProjectInfo project;
    };
    QList<CardEntry> entries;

    for (const auto &project : m_projects) {
        if ((m_navMode == NavMode::Project || m_navMode == NavMode::Worktree)
            && project.mainRepoPath != m_selectedRepoPath) {
            continue;
        }
        for (const auto &wtItem : project.worktrees) {
            if (m_navMode == NavMode::Worktree && wtItem.path != m_selectedWorktreePath) {
                continue;
            }
            if (m_navMode == NavMode::Dirty && !wtItem.isDirty()) {
                continue;
            }
            if (m_navMode == NavMode::CleanCandidates && !wtItem.isCleanupViewItem()) {
                continue;
            }
            if (!statusFilter.isEmpty() && wtItem.status != statusFilter) {
                continue;
            }
            if (!query.isEmpty()) {
                const bool matched = wtItem.repoName.toLower().contains(query)
                    || wtItem.branch.toLower().contains(query)
                    || wtItem.displayNote().toLower().contains(query)
                    || project.name.toLower().contains(query)
                    || project.note.toLower().contains(query)
                    || wtItem.path.toLower().contains(query)
                    || wtItem.lastCommitSubject.toLower().contains(query);
                if (!matched) {
                    continue;
                }
            }
            entries.append({wtItem, project});
        }
    }

    // 选中项目或组合文件夹时，若已填写备注，在右侧顶部展示醒目备注横幅
    if ((m_navMode == NavMode::Project || m_navMode == NavMode::Worktree) && !m_selectedRepoPath.isEmpty()) {
        for (const auto &p : m_projects) {
            if (p.mainRepoPath == m_selectedRepoPath && !p.note.trimmed().isEmpty()) {
                const ProjectInfo projCopy = p;
                auto *banner = new QFrame(m_cardContainer);
                banner->setObjectName(QStringLiteral("WorktreeCard"));
                auto *bannerLayout = new QHBoxLayout(banner);
                bannerLayout->setContentsMargins(14, 10, 14, 10);
                bannerLayout->setSpacing(10);

                auto *tag = new QLabel(
                    p.isWorkspaceFolder ? QStringLiteral("文件夹备注") : QStringLiteral("项目备注"),
                    banner
                );
                tag->setProperty("badge", QStringLiteral("ahead"));
                bannerLayout->addWidget(tag);

                auto *noteLabel = new QLabel(p.note.trimmed(), banner);
                noteLabel->setObjectName(QStringLiteral("CardNote"));
                noteLabel->setWordWrap(true);
                noteLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
                bannerLayout->addWidget(noteLabel, 1);

                auto *editBtn = new QPushButton(QStringLiteral("编辑备注"), banner);
                editBtn->setObjectName(QStringLiteral("GhostButton"));
                connect(editBtn, &QPushButton::clicked, this, [this, projCopy]() {
                    handleEditProjectNote(projCopy);
                });
                bannerLayout->addWidget(editBtn);

                m_cardLayout->addWidget(banner);
                break;
            }
        }
    }

    std::sort(entries.begin(), entries.end(), [](const CardEntry &a, const CardEntry &b) {
        if (a.wt.repoName == b.wt.repoName && a.wt.isMainWorktree != b.wt.isMainWorktree) {
            return !a.wt.isMainWorktree; // Show feature worktrees before main when in same repo
        }
        if (a.wt.isDirty() != b.wt.isDirty()) {
            return a.wt.isDirty();
        }
        if (a.wt.lastOpenedAt != b.wt.lastOpenedAt) {
            return a.wt.lastOpenedAt > b.wt.lastOpenedAt;
        }
        return a.wt.lastCommitTime > b.wt.lastCommitTime;
    });

    if (entries.isEmpty()) {
        auto *emptyLabel = new QLabel(
            m_projects.isEmpty()
                ? QStringLiteral("未发现 Git 仓库，请点击左下角“偏好设置”添加你的代码扫描根目录。")
                : QStringLiteral("当前筛选条件下没有匹配的工作树。"),
            m_cardContainer
        );
        emptyLabel->setAlignment(Qt::AlignCenter);
        emptyLabel->setObjectName(QStringLiteral("CardPath"));
        emptyLabel->setMinimumHeight(140);
        m_cardLayout->addWidget(emptyLabel);
    } else {
        for (const auto &entry : entries) {
            auto *card = new WorktreeCard(
                entry.wt,
                entry.project,
                m_installedIdes,
                m_settings.defaultIdeId,
                m_cardContainer
            );
            connect(card, &WorktreeCard::openInIdeRequested, this, &MainWindow::handleOpenInIde);
            connect(card, &WorktreeCard::openInTerminalRequested, this, &MainWindow::handleOpenTerminal);
            connect(card, &WorktreeCard::revealInFinderRequested, this, &MainWindow::handleRevealFinder);
            connect(card, &WorktreeCard::noteUpdated, this, &MainWindow::handleNoteUpdated);
            connect(card, &WorktreeCard::cleanRequested, this, &MainWindow::handleCleanWorktree);
            m_cardLayout->addWidget(card);
        }
    }

    m_cardLayout->addStretch(1);
}

void MainWindow::handleOpenInIde(const WorktreeInfo &worktree, const IdeInfo &ide) {
    IdeOpenOptions options;
    options.repoPath = worktree.repoPath;
    options.isWorkspaceFolder = false;

    if (IdeLauncher::requiresAsyncOpen(ide)) {
        statusBar()->showMessage(
            QStringLiteral("正在通过 %1 打开 %2 / %3...").arg(ide.name, worktree.repoName, worktree.branch)
        );
    }

    IdeLauncher::openInIdeAsync(
        this,
        ide,
        worktree.path,
        options,
        [this, worktree, ide](const IdeOpenResult &res) {
            if (!res.ok) {
                statusBar()->clearMessage();
                QMessageBox::warning(this, QStringLiteral("打开 IDE 失败"), res.errorMessage);
                return;
            }
            m_store->touchWorktreeOpened(worktree.path);
            const QString msg = !res.message.isEmpty()
                ? QStringLiteral("%1：%2 / %3").arg(res.message, worktree.repoName, worktree.branch)
                : QStringLiteral("已通过 %1 打开 %2 / %3").arg(ide.name, worktree.repoName, worktree.branch);
            statusBar()->showMessage(msg, 5000);
        }
    );
}

void MainWindow::handleOpenTerminal(const WorktreeInfo &info) {
    QString err;
    if (!IdeLauncher::openInTerminal(info.path, &err)) {
        QMessageBox::warning(this, QStringLiteral("打开终端失败"), err);
    }
}

void MainWindow::handleRevealFinder(const WorktreeInfo &info) {
    QString err;
    if (!IdeLauncher::revealInFinder(info.path, &err)) {
        QMessageBox::warning(this, QStringLiteral("打开 Finder 失败"), err);
    }
}

void MainWindow::updateRecycleButtonText() {
    const int count = WorktreeService::countRecycledItems(m_settings.recycleDir);
    m_recycleDirBtn->setText(QStringLiteral("打开回收目录 (%1)").arg(count));
    m_recycleDirBtn->setToolTip(m_settings.recycleDir);
}

void MainWindow::handleOpenRecycleDir() {
    const QString dir = m_settings.recycleDir.trimmed();
    if (dir.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("未配置 Worktree 回收目录"));
        return;
    }
    QDir().mkpath(dir);
    QString err;
    if (!IdeLauncher::revealInFinder(dir, &err)) {
        QMessageBox::warning(this, QStringLiteral("打开回收目录失败"), err);
    }
}

const IdeInfo *MainWindow::resolveEffectiveIde(const ProjectInfo &project) const {
    QString ideId = project.effectiveIdeId();
    if (ideId.isEmpty()) {
        ideId = m_settings.defaultIdeId;
    }
    const IdeInfo *ide = IdeLauncher::findIdeById(m_installedIdes, ideId);
    if (ide == nullptr && !m_installedIdes.isEmpty()) {
        ide = &m_installedIdes.first();
    }
    return ide;
}

void MainWindow::handleAddManualProject() {
    const QString startDir = m_settings.scanRoots.isEmpty() ? QDir::homePath() : m_settings.scanRoots.first();
    const QString dir = QFileDialog::getExistingDirectory(
        this,
        QStringLiteral("选择项目或包含多个工作树的文件夹"),
        startDir
    );
    if (dir.isEmpty()) {
        return;
    }

    const QString canonical = GitRunner::canonicalPath(dir);
    if (!m_store->addManualProject(canonical)) {
        QMessageBox::warning(this, QStringLiteral("添加失败"), QStringLiteral("无法保存手动项目路径"));
        return;
    }

    m_navMode = NavMode::Project;
    m_selectedRepoPath = canonical;
    m_selectedWorktreePath.clear();
    m_expandedFolders.insert(canonical);
    statusBar()->showMessage(QStringLiteral("已添加项目文件夹: ") + canonical, 4000);
    refreshAsync(false);
}

void MainWindow::openProjectInIde(const ProjectInfo &project, const IdeInfo &ide) {
    IdeOpenOptions options;
    options.repoPath = project.isWorkspaceFolder ? QString() : project.mainRepoPath;
    options.isWorkspaceFolder = project.isWorkspaceFolder;

    if (IdeLauncher::requiresAsyncOpen(ide)) {
        statusBar()->showMessage(
            QStringLiteral("正在通过 %1 打开文件夹 %2...").arg(ide.name, project.name)
        );
    }

    IdeLauncher::openInIdeAsync(
        this,
        ide,
        project.mainRepoPath,
        options,
        [this, project, ide](const IdeOpenResult &res) {
            if (!res.ok) {
                statusBar()->clearMessage();
                QMessageBox::warning(this, QStringLiteral("打开 IDE 失败"), res.errorMessage);
                return;
            }
            const QString msg = !res.message.isEmpty()
                ? res.message
                : QStringLiteral("已通过 %1 打开文件夹 %2").arg(ide.name, project.name);
            statusBar()->showMessage(msg, 6000);
        }
    );
}

void MainWindow::handleOpenSelectedFolderInIde() {
    if ((m_navMode != NavMode::Project && m_navMode != NavMode::Worktree) || m_selectedRepoPath.isEmpty()) {
        return;
    }
    for (const auto &p : m_projects) {
        if (p.mainRepoPath == m_selectedRepoPath) {
            const IdeInfo *ide = resolveEffectiveIde(p);
            if (!ide) {
                QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("未检测到可用的 IDE"));
                return;
            }
            openProjectInIde(p, *ide);
            return;
        }
    }
}

void MainWindow::handleProjectListContextMenu(const QPoint &pos) {
    QTreeWidgetItem *item = m_projectTree->itemAt(pos);
    if (!item) {
        return;
    }
    const QString nodeType = item->data(0, Qt::UserRole).toString();
    const QString projectPath = item->data(0, Qt::UserRole + 1).toString();

    const ProjectInfo *target = nullptr;
    for (const auto &p : m_projects) {
        if (p.mainRepoPath == projectPath) {
            target = &p;
            break;
        }
    }
    if (!target) {
        return;
    }

    const ProjectInfo projCopy = *target;
    QMenu menu(this);

    if (nodeType == QStringLiteral("worktree")) {
        const QString wtPath = item->data(0, Qt::UserRole + 2).toString();
        const WorktreeInfo *targetWt = nullptr;
        for (const auto &w : projCopy.worktrees) {
            if (w.path == wtPath) {
                targetWt = &w;
                break;
            }
        }
        if (!targetWt) {
            return;
        }
        const WorktreeInfo wtCopy = *targetWt;
        QAction *editWtNoteAct = menu.addAction(QStringLiteral("编辑工作树备注..."));
        connect(editWtNoteAct, &QAction::triggered, this, [this, wtCopy]() {
            handleEditWorktreeNoteDialog(wtCopy);
        });
        if (!wtCopy.repoPath.isEmpty()) {
            QAction *branchMgrAct = menu.addAction(QStringLiteral("管理所属仓库本地分支..."));
            connect(branchMgrAct, &QAction::triggered, this, [this, wtCopy]() {
                openBranchManagerDialog(wtCopy.repoPath);
            });
        }
        menu.addSeparator();
        if (const IdeInfo *effIde = resolveEffectiveIde(projCopy)) {
            const IdeInfo ideCopy = *effIde;
            QAction *openWtAct = menu.addAction(
                ideCopy.icon,
                QStringLiteral("在 %1 打开该工作树").arg(ideCopy.name)
            );
            connect(openWtAct, &QAction::triggered, this, [this, wtCopy, ideCopy]() {
                handleOpenInIde(wtCopy, ideCopy);
            });
        }
        if (m_installedIdes.size() > 1) {
            QMenu *otherIdeMenu = menu.addMenu(QStringLiteral("其他 IDE 打开该工作树"));
            for (const auto &ideItem : m_installedIdes) {
                const IdeInfo ideCopy = ideItem;
                QAction *act = otherIdeMenu->addAction(ideCopy.icon, ideCopy.name);
                connect(act, &QAction::triggered, this, [this, wtCopy, ideCopy]() {
                    handleOpenInIde(wtCopy, ideCopy);
                });
            }
        }
        QAction *termAct = menu.addAction(QStringLiteral("在终端中打开"));
        connect(termAct, &QAction::triggered, this, [this, wtCopy]() {
            handleOpenTerminal(wtCopy);
        });
        QAction *finderAct = menu.addAction(QStringLiteral("在 Finder 中打开"));
        connect(finderAct, &QAction::triggered, this, [this, wtCopy]() {
            handleRevealFinder(wtCopy);
        });
        menu.exec(m_projectTree->viewport()->mapToGlobal(pos));
        return;
    }

    QAction *editProjNoteAct = menu.addAction(
        projCopy.isWorkspaceFolder ? QStringLiteral("编辑文件夹备注...") : QStringLiteral("编辑项目备注...")
    );
    connect(editProjNoteAct, &QAction::triggered, this, [this, projCopy]() {
        handleEditProjectNote(projCopy);
    });
    if (!projCopy.isWorkspaceFolder) {
        QAction *branchMgrAct = menu.addAction(QStringLiteral("管理本地分支..."));
        connect(branchMgrAct, &QAction::triggered, this, [this, projCopy]() {
            openBranchManagerDialog(projCopy.mainRepoPath);
        });
    }
    menu.addSeparator();

    if (const IdeInfo *effIde = resolveEffectiveIde(projCopy)) {
        const IdeInfo ideCopy = *effIde;
        QAction *openIdeAct = menu.addAction(
            ideCopy.icon,
            QStringLiteral("在 %1 打开文件夹").arg(ideCopy.name)
        );
        connect(openIdeAct, &QAction::triggered, this, [this, projCopy, ideCopy]() {
            openProjectInIde(projCopy, ideCopy);
        });
    }
    if (m_installedIdes.size() > 1) {
        QMenu *otherIdeMenu = menu.addMenu(QStringLiteral("其他 IDE 打开文件夹"));
        for (const auto &ideItem : m_installedIdes) {
            const IdeInfo ideCopy = ideItem;
            QAction *act = otherIdeMenu->addAction(ideCopy.icon, ideCopy.name);
            connect(act, &QAction::triggered, this, [this, projCopy, ideCopy]() {
                openProjectInIde(projCopy, ideCopy);
            });
        }
    }

    QAction *finderAct = menu.addAction(QStringLiteral("在 Finder 中打开"));
    connect(finderAct, &QAction::triggered, this, [this, projCopy]() {
        QString err;
        if (!IdeLauncher::revealInFinder(projCopy.mainRepoPath, &err)) {
            QMessageBox::warning(this, QStringLiteral("打开 Finder 失败"), err);
        }
    });

    if (projCopy.isManualProject) {
        menu.addSeparator();
        QAction *removeAct = menu.addAction(QStringLiteral("从左侧列表移除（不删除文件）"));
        connect(removeAct, &QAction::triggered, this, [this, projCopy]() {
            m_store->removeManualProject(projCopy.mainRepoPath);
            m_expandedFolders.remove(projCopy.mainRepoPath);
            m_knownWorkspaceFolders.remove(projCopy.mainRepoPath);
            if (m_selectedRepoPath == projCopy.mainRepoPath) {
                m_navMode = NavMode::All;
                m_selectedRepoPath.clear();
                m_selectedWorktreePath.clear();
            }
            statusBar()->showMessage(QStringLiteral("已从列表移除: ") + projCopy.name, 4000);
            refreshAsync(false);
        });
    }

    menu.exec(m_projectTree->viewport()->mapToGlobal(pos));
}

void MainWindow::handleEditProjectNote(const ProjectInfo &project) {
    bool ok = false;
    const QString title = project.isWorkspaceFolder
        ? QStringLiteral("编辑文件夹备注 - %1").arg(project.name)
        : QStringLiteral("编辑项目备注 - %1").arg(project.name);
    const QString newNote = QInputDialog::getText(
        this,
        title,
        QStringLiteral("填写该%1当前在做什么（留空则清除备注）:")
            .arg(project.isWorkspaceFolder ? QStringLiteral("文件夹") : QStringLiteral("项目")),
        QLineEdit::Normal,
        project.note,
        &ok
    );
    if (!ok) {
        return;
    }

    const QString trimmed = newNote.trimmed();
    m_store->saveProjectNote(project.mainRepoPath, trimmed);
    for (auto &p : m_projects) {
        if (p.mainRepoPath == project.mainRepoPath) {
            p.note = trimmed;
            break;
        }
    }
    rebuildSidebar();
    rebuildCards();
    statusBar()->showMessage(QStringLiteral("已更新备注: ") + project.name, 3000);
}

void MainWindow::handleEditWorktreeNoteDialog(const WorktreeInfo &worktree) {
    bool ok = false;
    const QString newNote = QInputDialog::getText(
        this,
        QStringLiteral("编辑工作树备注 - %1 / %2").arg(worktree.repoName, worktree.branch),
        QStringLiteral("填写该工作树正在开发的功能说明（留空则清除备注）:"),
        QLineEdit::Normal,
        worktree.displayNote(),
        &ok
    );
    if (!ok) {
        return;
    }
    handleNoteUpdated(worktree, newNote.trimmed(), worktree.status);
    rebuildSidebar();
    rebuildCards();
}

void MainWindow::handleNoteUpdated(const WorktreeInfo &info, const QString &newNote, const QString &newStatus) {
    m_store->saveWorktreeNote(info.path, newNote, newStatus);
    if (m_settings.syncNoteToGitDescription && !info.isDetached && !info.branch.isEmpty()) {
        WorktreeService::updateBranchDescription(info.repoPath, info.branch, newNote);
    }

    for (auto &p : m_projects) {
        for (auto &wtItem : p.worktrees) {
            if (wtItem.path == info.path) {
                wtItem.note = newNote;
                wtItem.status = newStatus;
                if (m_settings.syncNoteToGitDescription) {
                    wtItem.gitDescription = newNote;
                }
                break;
            }
        }
    }

    rebuildSidebar();
    emit projectsUpdated(m_projects, m_installedIdes, m_settings.defaultIdeId);
    statusBar()->showMessage(QStringLiteral("工作树备注与状态已保存"), 3000);
}

void MainWindow::handleCleanWorktree(const WorktreeInfo &info) {
    const RemovalCheckResult check = WorktreeService::inspectRemovalSafety(info);
    if (check.isMainWorktree) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("主仓库工作树不可移入回收目录。"));
        return;
    }

    const QString previewTarget = WorktreeService::computeRecycleTargetPreview(
        m_settings.recycleDir,
        info.repoName,
        info.branch
    );
    CleanConfirmDialog dialog(info, check, previewTarget, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const OperationResult res = WorktreeService::recycleWorktree(
        info,
        m_settings.recycleDir,
        dialog.forceRemove(),
        dialog.deleteLocalBranch(),
        m_store
    );
    if (!res.ok) {
        QMessageBox::warning(this, QStringLiteral("移入回收目录失败"), res.message);
        return;
    }

    if (!res.warnings.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("已移入回收目录（含提示）"), res.warnings.join(QLatin1Char('\n')));
    } else {
        const QString msg = res.recycledPath.isEmpty()
            ? QStringLiteral("已解除工作树关联: ") + info.branch
            : QStringLiteral("已移入回收目录: ") + res.recycledPath;
        statusBar()->showMessage(msg, 6000);
    }
    updateRecycleButtonText();
    refreshAsync(false);
}

QList<ProjectInfo> MainWindow::collectGitRepos(QString *preselectRepoOut) const {
    // 提取真实 Git 仓库列表（组合文件夹拆解为其内部引用的真实 Git 仓库）
    QList<ProjectInfo> gitRepos;
    QSet<QString> seenRepos;
    QString preselectRepo = m_selectedRepoPath;

    for (const auto &p : m_projects) {
        if (!p.isWorkspaceFolder) {
            if (!seenRepos.contains(p.mainRepoPath)) {
                seenRepos.insert(p.mainRepoPath);
                gitRepos.append(p);
            }
        } else {
            for (const auto &wtItem : p.worktrees) {
                if (wtItem.repoPath.isEmpty() || seenRepos.contains(wtItem.repoPath)) {
                    continue;
                }
                seenRepos.insert(wtItem.repoPath);
                ProjectInfo realRepo;
                realRepo.name = wtItem.repoName;
                realRepo.mainRepoPath = wtItem.repoPath;
                realRepo.defaultBranch = wtItem.baseBranch;
                realRepo.preferredIdeId = p.preferredIdeId;
                realRepo.inferredIdeId = p.inferredIdeId;
                realRepo.syncFiles = p.syncFiles;
                realRepo.syncMode = p.syncMode;
                realRepo.worktrees = p.worktrees;
                gitRepos.append(realRepo);
                if (p.mainRepoPath == m_selectedRepoPath && preselectRepo == m_selectedRepoPath) {
                    preselectRepo = realRepo.mainRepoPath;
                }
            }
        }
    }

    if (preselectRepoOut != nullptr) {
        *preselectRepoOut = preselectRepo;
    }
    return gitRepos;
}

void MainWindow::openBranchManagerDialog(const QString &preselectedRepoPath) {
    QString defaultPreselect;
    const QList<ProjectInfo> gitRepos = collectGitRepos(&defaultPreselect);
    if (gitRepos.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("暂无项目"), QStringLiteral("请先添加项目或在“偏好设置”中配置扫描目录。"));
        return;
    }

    const QString targetRepo = preselectedRepoPath.trimmed().isEmpty()
        ? defaultPreselect
        : preselectedRepoPath.trimmed();

    bringToFront();
    BranchManagerDialog dialog(gitRepos, m_settings, m_installedIdes, m_store, targetRepo, this);
    dialog.exec();
    m_settings = m_store->loadSettings();
    if (dialog.hasChanges()) {
        refreshAsync(false);
    }
}

void MainWindow::openCreateWorktreeDialog() {
    QString preselectRepo;
    const QList<ProjectInfo> gitRepos = collectGitRepos(&preselectRepo);

    if (gitRepos.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("暂无项目"), QStringLiteral("请先添加项目或在“偏好设置”中配置扫描目录。"));
        return;
    }

    bringToFront();
    CreateWorktreeDialog dialog(gitRepos, m_settings, preselectRepo, this, QString(), m_store);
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

    if (!res.warnings.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("创建成功（含提示）"), res.warnings.join(QLatin1Char('\n')));
    }

    if (dialog.openIdeAfterCreate()) {
        QString ideId;
        for (const auto &p : m_projects) {
            if (p.mainRepoPath == req.repoPath) {
                ideId = p.effectiveIdeId();
                break;
            }
        }
        if (ideId.isEmpty()) ideId = m_settings.defaultIdeId;
        const IdeInfo *ide = IdeLauncher::findIdeById(m_installedIdes, ideId);
        if (ide == nullptr && !m_installedIdes.isEmpty()) {
            ide = &m_installedIdes.first();
        }
        if (ide != nullptr) {
            IdeOpenOptions options;
            options.repoPath = req.repoPath;
            options.isWorkspaceFolder = false;
            const IdeInfo ideCopy = *ide;
            if (IdeLauncher::requiresAsyncOpen(ideCopy)) {
                statusBar()->showMessage(
                    QStringLiteral("正在通过 %1 打开新建工作树 %2...").arg(ideCopy.name, req.branchName)
                );
            }
            IdeLauncher::openInIdeAsync(
                this,
                ideCopy,
                res.createdPath,
                options,
                [this, ideCopy, req](const IdeOpenResult &openRes) {
                    if (!openRes.ok) {
                        statusBar()->clearMessage();
                        QMessageBox::warning(this, QStringLiteral("打开 IDE 失败"), openRes.errorMessage);
                        return;
                    }
                    const QString msg = !openRes.message.isEmpty()
                        ? QStringLiteral("%1：%2 / %3").arg(openRes.message, req.repoName, req.branchName)
                        : QStringLiteral("已通过 %1 打开 %2 / %3").arg(ideCopy.name, req.repoName, req.branchName);
                    statusBar()->showMessage(msg, 5000);
                }
            );
        }
    }

    refreshAsync(false);
}

void MainWindow::openSettingsDialog() {
    SettingsDialog dialog(m_settings, m_projects, m_installedIdes, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    m_settings = dialog.resultSettings();
    m_store->saveSettings(m_settings);
    for (const auto &cfg : dialog.modifiedProjectConfigs()) {
        m_store->saveProjectConfig(cfg);
    }

    applyTheme(m_settings.theme);
    refreshAsync(false);
}

void MainWindow::bringToFront() {
    show();
    if (isMinimized()) {
        showNormal();
    }
    raise();
    activateWindow();
}

void MainWindow::prepareToQuit() {
    m_quitting = true;
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (!m_quitting && m_settings.minimizeToTrayOnClose) {
        hide();
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowActivate) {
        if (!m_isScanning && (!m_lastScanTime.isValid() || m_lastScanTime.secsTo(QDateTime::currentDateTime()) >= 3)) {
            refreshAsync(true);
        }
    }
}

} // namespace wt
