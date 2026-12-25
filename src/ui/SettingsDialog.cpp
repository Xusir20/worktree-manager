#include "ui/SettingsDialog.h"

#include "core/IdeLauncher.h"
#include "ui/AiConfigWidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

namespace wt {

SettingsDialog::SettingsDialog(
    const AppSettings &settings,
    const QList<ProjectInfo> &projects,
    const QList<IdeInfo> &installedIdes,
    QWidget *parent
)
    : QDialog(parent),
      m_settings(settings),
      m_projects(projects),
      m_installedIdes(installedIdes) {
    setWindowTitle(QStringLiteral("偏好设置"));
    setMinimumSize(600, 480);

    for (const auto &p : m_projects) {
        ProjectConfig cfg;
        cfg.repoPath = p.mainRepoPath;
        cfg.preferredIdeId = p.preferredIdeId;
        cfg.syncFiles = p.syncFiles;
        cfg.syncMode = p.syncMode;
        m_projectDrafts.insert(cfg.repoPath, cfg);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 16, 16, 16);
    root->setSpacing(12);

    auto *tabs = new QTabWidget(this);

    // Tab 1: General & Directories
    auto *generalTab = new QWidget(tabs);
    auto *generalLayout = new QVBoxLayout(generalTab);
    generalLayout->setSpacing(12);

    auto *scanGroup = new QGroupBox(QStringLiteral("代码扫描根目录（自动发现所有 Git 仓库与 Worktree）"), generalTab);
    auto *scanLayout = new QVBoxLayout(scanGroup);
    m_scanRootsList = new QListWidget(scanGroup);
    m_scanRootsList->setMaximumHeight(110);
    for (const QString &r : m_settings.scanRoots) {
        m_scanRootsList->addItem(r);
    }
    scanLayout->addWidget(m_scanRootsList);

    auto *scanBtnRow = new QHBoxLayout();
    auto *addRootBtn = new QPushButton(QStringLiteral("添加目录..."), scanGroup);
    auto *rmRootBtn = new QPushButton(QStringLiteral("移除选中"), scanGroup);
    scanBtnRow->addWidget(addRootBtn);
    scanBtnRow->addWidget(rmRootBtn);
    scanBtnRow->addStretch(1);
    scanLayout->addLayout(scanBtnRow);
    generalLayout->addWidget(scanGroup);

    auto *generalForm = new QFormLayout();
    generalForm->setSpacing(10);

    auto *baseRow = new QHBoxLayout();
    m_worktreeBaseEdit = new QLineEdit(m_settings.worktreeBaseDir, generalTab);
    auto *browseBaseBtn = new QPushButton(QStringLiteral("浏览..."), generalTab);
    baseRow->addWidget(m_worktreeBaseEdit, 1);
    baseRow->addWidget(browseBaseBtn);
    generalForm->addRow(QStringLiteral("新建 Worktree 根目录:"), baseRow);

    auto *recycleRow = new QHBoxLayout();
    m_recycleDirEdit = new QLineEdit(m_settings.recycleDir, generalTab);
    auto *browseRecycleBtn = new QPushButton(QStringLiteral("浏览..."), generalTab);
    recycleRow->addWidget(m_recycleDirEdit, 1);
    recycleRow->addWidget(browseRecycleBtn);
    generalForm->addRow(QStringLiteral("Worktree 回收目录:"), recycleRow);

    m_defaultIdeCombo = new QComboBox(generalTab);
    m_defaultIdeCombo->addItem(QStringLiteral("自动按项目类型推断"), QStringLiteral(""));
    for (const auto &ide : m_installedIdes) {
        m_defaultIdeCombo->addItem(ide.icon, ide.name, ide.id);
    }
    const int ideIdx = m_defaultIdeCombo->findData(m_settings.defaultIdeId);
    m_defaultIdeCombo->setCurrentIndex(ideIdx >= 0 ? ideIdx : 0);
    generalForm->addRow(QStringLiteral("全局兜底 IDE:"), m_defaultIdeCombo);

    m_themeCombo = new QComboBox(generalTab);
    m_themeCombo->addItem(QStringLiteral("浅色主题"), QStringLiteral("light"));
    m_themeCombo->addItem(QStringLiteral("深色主题"), QStringLiteral("dark"));
    const int themeIdx = m_themeCombo->findData(m_settings.theme);
    m_themeCombo->setCurrentIndex(themeIdx >= 0 ? themeIdx : 0);
    generalForm->addRow(QStringLiteral("界面主题:"), m_themeCombo);

    generalLayout->addLayout(generalForm);

    m_syncGitDescCheck = new QCheckBox(QStringLiteral("将中文备注同步写入 git config branch.<分支>.description"), generalTab);
    m_syncGitDescCheck->setChecked(m_settings.syncNoteToGitDescription);
    m_minimizeTrayCheck = new QCheckBox(QStringLiteral("关闭主窗口时最小化到顶部菜单栏，不退出程序"), generalTab);
    m_minimizeTrayCheck->setChecked(m_settings.minimizeToTrayOnClose);
    m_autoOpenIdeCheck = new QCheckBox(QStringLiteral("新建 Worktree 后默认自动在 IDE 中打开"), generalTab);
    m_autoOpenIdeCheck->setChecked(m_settings.autoOpenIdeAfterCreate);

    generalLayout->addWidget(m_syncGitDescCheck);
    generalLayout->addWidget(m_minimizeTrayCheck);
    generalLayout->addWidget(m_autoOpenIdeCheck);
    generalLayout->addStretch(1);

    tabs->addTab(generalTab, QStringLiteral("常规与路径"));

    // Tab 2: Per-Project IDE & Ignored File Sync
    auto *projectTab = new QWidget(tabs);
    auto *projLayout = new QVBoxLayout(projectTab);
    projLayout->setSpacing(12);

    auto *projForm = new QFormLayout();
    projForm->setSpacing(10);

    m_projectSelectCombo = new QComboBox(projectTab);
    for (const auto &p : m_projects) {
        m_projectSelectCombo->addItem(p.name, p.mainRepoPath);
    }
    projForm->addRow(QStringLiteral("选择项目:"), m_projectSelectCombo);

    m_projectIdeCombo = new QComboBox(projectTab);
    projForm->addRow(QStringLiteral("项目默认 IDE:"), m_projectIdeCombo);

    m_projectSyncFilesEdit = new QLineEdit(projectTab);
    m_projectSyncFilesEdit->setPlaceholderText(QStringLiteral("逗号分隔，如: .env, .env.local, config/local.yaml"));
    projForm->addRow(QStringLiteral("新建时同步忽略文件:"), m_projectSyncFilesEdit);

    m_projectSyncModeCombo = new QComboBox(projectTab);
    m_projectSyncModeCombo->addItem(QStringLiteral("复制文件 (copy)"), QStringLiteral("copy"));
    m_projectSyncModeCombo->addItem(QStringLiteral("创建软链 (symlink)"), QStringLiteral("symlink"));
    projForm->addRow(QStringLiteral("同步方式:"), m_projectSyncModeCombo);

    projLayout->addLayout(projForm);

    auto *hintLabel = new QLabel(
        QStringLiteral("提示: 此处配置仅保存在本工具 SQLite 数据库中，不会修改业务仓库内的任何文件。"),
        projectTab
    );
    hintLabel->setObjectName(QStringLiteral("CardPath"));
    hintLabel->setWordWrap(true);
    projLayout->addWidget(hintLabel);
    projLayout->addStretch(1);

    tabs->addTab(projectTab, QStringLiteral("项目 IDE 与文件同步"));

    // Tab 3: AI Branch Naming
    auto *aiTab = new QWidget(tabs);
    auto *aiLayout = new QVBoxLayout(aiTab);
    aiLayout->setContentsMargins(12, 12, 12, 12);
    aiLayout->setSpacing(12);
    m_aiConfigWidget = new AiConfigWidget(m_settings, aiTab);
    aiLayout->addWidget(m_aiConfigWidget);
    aiLayout->addStretch(1);
    tabs->addTab(aiTab, QStringLiteral("AI 分支命名"));

    root->addWidget(tabs, 1);

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), this);
    auto *saveBtn = new QPushButton(QStringLiteral("保存设置"), this);
    saveBtn->setObjectName(QStringLiteral("PrimaryButton"));
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(saveBtn);
    root->addLayout(btnRow);

    connect(addRootBtn, &QPushButton::clicked, this, &SettingsDialog::onAddScanRoot);
    connect(rmRootBtn, &QPushButton::clicked, this, &SettingsDialog::onRemoveScanRoot);
    connect(browseBaseBtn, &QPushButton::clicked, this, &SettingsDialog::onBrowseWorktreeBase);
    connect(browseRecycleBtn, &QPushButton::clicked, this, &SettingsDialog::onBrowseRecycleDir);
    connect(m_projectSelectCombo, &QComboBox::currentIndexChanged, this, &SettingsDialog::onProjectSelectionChanged);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(saveBtn, &QPushButton::clicked, this, [this]() {
        saveCurrentProjectDraft();
        accept();
    });

    if (!m_projects.isEmpty()) {
        onProjectSelectionChanged(0);
    } else {
        m_projectIdeCombo->setEnabled(false);
        m_projectSyncFilesEdit->setEnabled(false);
        m_projectSyncModeCombo->setEnabled(false);
    }
}

void SettingsDialog::onAddScanRoot() {
    const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("选择代码扫描根目录"));
    if (dir.isEmpty()) {
        return;
    }
    for (int i = 0; i < m_scanRootsList->count(); ++i) {
        if (m_scanRootsList->item(i)->text() == dir) {
            return;
        }
    }
    m_scanRootsList->addItem(dir);
}

void SettingsDialog::onRemoveScanRoot() {
    const int row = m_scanRootsList->currentRow();
    if (row >= 0) {
        delete m_scanRootsList->takeItem(row);
    }
}

void SettingsDialog::onBrowseWorktreeBase() {
    const QString dir = QFileDialog::getExistingDirectory(
        this,
        QStringLiteral("选择新建 Worktree 根目录"),
        m_worktreeBaseEdit->text()
    );
    if (!dir.isEmpty()) {
        m_worktreeBaseEdit->setText(dir);
    }
}

void SettingsDialog::onBrowseRecycleDir() {
    const QString dir = QFileDialog::getExistingDirectory(
        this,
        QStringLiteral("选择 Worktree 回收目录"),
        m_recycleDirEdit->text()
    );
    if (!dir.isEmpty()) {
        m_recycleDirEdit->setText(dir);
    }
}

void SettingsDialog::saveCurrentProjectDraft() {
    if (m_lastProjectIndex < 0 || m_lastProjectIndex >= m_projects.size()) {
        return;
    }
    const QString repoPath = m_projects.at(m_lastProjectIndex).mainRepoPath;
    ProjectConfig cfg;
    cfg.repoPath = repoPath;
    cfg.preferredIdeId = m_projectIdeCombo->currentData().toString();
    cfg.syncMode = m_projectSyncModeCombo->currentData().toString();
    for (const QString &item : m_projectSyncFilesEdit->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString trimmed = item.trimmed();
        if (!trimmed.isEmpty()) {
            cfg.syncFiles.append(trimmed);
        }
    }
    m_projectDrafts.insert(repoPath, cfg);
}

void SettingsDialog::onProjectSelectionChanged(int index) {
    saveCurrentProjectDraft();
    m_lastProjectIndex = index;
    if (index < 0 || index >= m_projects.size()) {
        return;
    }

    const auto &project = m_projects.at(index);
    const ProjectConfig cfg = m_projectDrafts.value(project.mainRepoPath);

    m_projectIdeCombo->clear();
    const IdeInfo *inferred = IdeLauncher::findIdeById(m_installedIdes, project.inferredIdeId);
    const QString autoLabel = inferred != nullptr
        ? QStringLiteral("自动推断 (%1)").arg(inferred->name)
        : QStringLiteral("自动推断");
    m_projectIdeCombo->addItem(autoLabel, QStringLiteral(""));
    for (const auto &ide : m_installedIdes) {
        m_projectIdeCombo->addItem(ide.icon, ide.name, ide.id);
    }
    const int ideIdx = m_projectIdeCombo->findData(cfg.preferredIdeId);
    m_projectIdeCombo->setCurrentIndex(ideIdx >= 0 ? ideIdx : 0);

    m_projectSyncFilesEdit->setText(cfg.syncFiles.join(QStringLiteral(", ")));
    const int modeIdx = m_projectSyncModeCombo->findData(cfg.syncMode);
    m_projectSyncModeCombo->setCurrentIndex(modeIdx >= 0 ? modeIdx : 0);
}

AppSettings SettingsDialog::resultSettings() const {
    AppSettings out = m_settings;
    out.scanRoots.clear();
    for (int i = 0; i < m_scanRootsList->count(); ++i) {
        const QString text = m_scanRootsList->item(i)->text().trimmed();
        if (!text.isEmpty()) {
            out.scanRoots.append(text);
        }
    }
    out.worktreeBaseDir = m_worktreeBaseEdit->text().trimmed();
    out.recycleDir = m_recycleDirEdit->text().trimmed();
    out.defaultIdeId = m_defaultIdeCombo->currentData().toString();
    out.theme = m_themeCombo->currentData().toString();
    out.syncNoteToGitDescription = m_syncGitDescCheck->isChecked();
    out.minimizeToTrayOnClose = m_minimizeTrayCheck->isChecked();
    out.autoOpenIdeAfterCreate = m_autoOpenIdeCheck->isChecked();
    if (m_aiConfigWidget != nullptr) {
        m_aiConfigWidget->applyToSettings(out);
    }
    return out;
}

QList<ProjectConfig> SettingsDialog::modifiedProjectConfigs() const {
    return m_projectDrafts.values();
}

} // namespace wt
