#include "ui/CreateWorktreeDialog.h"

#include "core/WorktreeService.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace wt {

CreateWorktreeDialog::CreateWorktreeDialog(
    const QList<ProjectInfo> &projects,
    const AppSettings &settings,
    const QString &preselectedRepoPath,
    QWidget *parent,
    const QString &preselectedExistingBranch
)
    : QDialog(parent), m_projects(projects), m_settings(settings) {
    setWindowTitle(QStringLiteral("新建 Worktree"));
    setMinimumWidth(540);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 18, 18, 18);
    root->setSpacing(12);

    auto *form = new QFormLayout();
    form->setSpacing(10);
    form->setLabelAlignment(Qt::AlignRight);

    m_projectCombo = new QComboBox(this);
    int preIndex = 0;
    for (int i = 0; i < m_projects.size(); ++i) {
        const auto &p = m_projects.at(i);
        m_projectCombo->addItem(p.name, p.mainRepoPath);
        if (p.mainRepoPath == preselectedRepoPath) {
            preIndex = i;
        }
    }
    form->addRow(QStringLiteral("所属项目:"), m_projectCombo);

    auto *modeRow = new QHBoxLayout();
    m_newBranchRadio = new QRadioButton(QStringLiteral("基于基准分支新建分支"), this);
    m_existingBranchRadio = new QRadioButton(QStringLiteral("检出已有本地分支"), this);
    m_newBranchRadio->setChecked(true);
    modeRow->addWidget(m_newBranchRadio);
    modeRow->addWidget(m_existingBranchRadio);
    modeRow->addStretch(1);
    form->addRow(QStringLiteral("创建方式:"), modeRow);

    m_baseBranchLabel = new QLabel(QStringLiteral("基准分支:"), this);
    m_baseBranchCombo = new QComboBox(this);
    m_baseBranchCombo->setEditable(true);
    form->addRow(m_baseBranchLabel, m_baseBranchCombo);

    m_fetchBeforeCreateCheck = new QCheckBox(
        QStringLiteral("创建前先执行 git fetch 拉取远端最新代码（基于远端分支时自动启用 --no-track）"),
        this
    );
    form->addRow(QString(), m_fetchBeforeCreateCheck);

    m_newBranchLabel = new QLabel(QStringLiteral("新分支名:"), this);
    m_newBranchEdit = new QLineEdit(this);
    m_newBranchEdit->setPlaceholderText(QStringLiteral("例如: feat/sso-v2 或 fix/outbox-retry"));
    form->addRow(m_newBranchLabel, m_newBranchEdit);

    m_existingBranchLabel = new QLabel(QStringLiteral("本地分支:"), this);
    m_existingBranchCombo = new QComboBox(this);
    form->addRow(m_existingBranchLabel, m_existingBranchCombo);

    m_targetPathLabel = new QLabel(this);
    m_targetPathLabel->setObjectName(QStringLiteral("CardPath"));
    m_targetPathLabel->setWordWrap(true);
    form->addRow(QStringLiteral("落盘路径:"), m_targetPathLabel);

    m_noteEdit = new QLineEdit(this);
    m_noteEdit->setPlaceholderText(QStringLiteral("写一句中文说明，例如: SSO登录改版，重构token刷新"));
    form->addRow(QStringLiteral("功能备注:"), m_noteEdit);

    m_statusCombo = new QComboBox(this);
    for (const QString &key : allStatusKeys()) {
        m_statusCombo->addItem(statusLabel(key), key);
    }
    form->addRow(QStringLiteral("初始状态:"), m_statusCombo);

    auto *syncRow = new QHBoxLayout();
    m_syncFilesEdit = new QLineEdit(this);
    m_syncFilesEdit->setPlaceholderText(QStringLiteral("逗号分隔，如: .env, .env.local"));
    m_syncModeCombo = new QComboBox(this);
    m_syncModeCombo->addItem(QStringLiteral("复制文件"), QStringLiteral("copy"));
    m_syncModeCombo->addItem(QStringLiteral("创建软链"), QStringLiteral("symlink"));
    m_syncModeCombo->setFixedWidth(110);
    syncRow->addWidget(m_syncFilesEdit, 1);
    syncRow->addWidget(m_syncModeCombo);
    form->addRow(QStringLiteral("同步忽略文件:"), syncRow);

    root->addLayout(form);

    m_openIdeCheck = new QCheckBox(QStringLiteral("创建完成后立即在默认 IDE 中打开"), this);
    m_openIdeCheck->setChecked(m_settings.autoOpenIdeAfterCreate);
    root->addWidget(m_openIdeCheck);

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), this);
    auto *createBtn = new QPushButton(QStringLiteral("创建 Worktree"), this);
    createBtn->setObjectName(QStringLiteral("PrimaryButton"));
    createBtn->setDefault(true);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(createBtn);
    root->addLayout(btnRow);

    connect(m_projectCombo, &QComboBox::currentIndexChanged, this, &CreateWorktreeDialog::onProjectChanged);
    connect(m_newBranchRadio, &QRadioButton::toggled, this, &CreateWorktreeDialog::onBranchModeChanged);
    connect(m_baseBranchCombo, &QComboBox::currentIndexChanged, this, &CreateWorktreeDialog::onBaseBranchChanged);
    connect(m_baseBranchCombo, &QComboBox::editTextChanged, this, &CreateWorktreeDialog::onBaseBranchChanged);
    connect(m_newBranchEdit, &QLineEdit::textChanged, this, &CreateWorktreeDialog::updateTargetPathPreview);
    connect(m_existingBranchCombo, &QComboBox::currentTextChanged, this, &CreateWorktreeDialog::updateTargetPathPreview);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(createBtn, &QPushButton::clicked, this, &CreateWorktreeDialog::validateAndAccept);

    if (!m_projects.isEmpty()) {
        m_projectCombo->setCurrentIndex(preIndex);
        onProjectChanged(preIndex);
    }

    const QString preBranch = preselectedExistingBranch.trimmed();
    if (!preBranch.isEmpty()) {
        m_existingBranchRadio->setChecked(true);
        int branchIdx = m_existingBranchCombo->findText(preBranch);
        if (branchIdx < 0) {
            m_existingBranchCombo->addItem(preBranch);
            branchIdx = m_existingBranchCombo->findText(preBranch);
        }
        if (branchIdx >= 0) {
            m_existingBranchCombo->setCurrentIndex(branchIdx);
        }
    }
    onBranchModeChanged();
}

void CreateWorktreeDialog::onProjectChanged(int index) {
    if (index < 0 || index >= m_projects.size()) {
        return;
    }
    const auto &project = m_projects.at(index);

    m_baseBranchCombo->blockSignals(true);
    m_baseBranchCombo->clear();

    const QStringList remoteBranches = WorktreeService::listRemoteBranches(project.mainRepoPath);
    const QStringList localBranches = WorktreeService::listLocalBranches(project.mainRepoPath);

    // 优先展示常用远端集成分支，再展示本地分支与其他远端分支，清晰区分 [远端] / [本地]
    QStringList priorityRemotes;
    for (const QString &cand : {QStringLiteral("origin/develop"),
                                QStringLiteral("origin/") + project.defaultBranch,
                                QStringLiteral("origin/main"),
                                QStringLiteral("origin/master")}) {
        if (remoteBranches.contains(cand) && !priorityRemotes.contains(cand)) {
            priorityRemotes.append(cand);
        }
    }

    QSet<QString> addedRemotes;
    for (const QString &b : priorityRemotes) {
        m_baseBranchCombo->addItem(QStringLiteral("[远端] ") + b, b);
        addedRemotes.insert(b);
    }
    for (const QString &b : localBranches) {
        m_baseBranchCombo->addItem(QStringLiteral("[本地] ") + b, b);
    }
    for (const QString &b : remoteBranches) {
        if (!addedRemotes.contains(b)) {
            m_baseBranchCombo->addItem(QStringLiteral("[远端] ") + b, b);
        }
    }

    // 默认优先选中 origin/develop 或 origin/<defaultBranch>，其次本地默认分支
    int defIdx = m_baseBranchCombo->findData(QStringLiteral("origin/develop"));
    if (defIdx < 0) defIdx = m_baseBranchCombo->findData(QStringLiteral("origin/") + project.defaultBranch);
    if (defIdx < 0) defIdx = m_baseBranchCombo->findData(project.defaultBranch);
    if (defIdx >= 0) {
        m_baseBranchCombo->setCurrentIndex(defIdx);
    }
    m_baseBranchCombo->blockSignals(false);
    onBaseBranchChanged();

    m_existingBranchCombo->clear();
    QSet<QString> checkedOutBranches;
    for (const auto &wtItem : project.worktrees) {
        checkedOutBranches.insert(wtItem.branch);
    }
    for (const QString &b : WorktreeService::listLocalBranches(project.mainRepoPath)) {
        if (!checkedOutBranches.contains(b)) {
            m_existingBranchCombo->addItem(b);
        }
    }

    m_syncFilesEdit->setText(project.syncFiles.join(QStringLiteral(", ")));
    const int modeIdx = m_syncModeCombo->findData(project.syncMode);
    m_syncModeCombo->setCurrentIndex(modeIdx >= 0 ? modeIdx : 0);

    updateTargetPathPreview();
}

void CreateWorktreeDialog::onBranchModeChanged() {
    const bool isNew = m_newBranchRadio->isChecked();
    m_baseBranchLabel->setVisible(isNew);
    m_baseBranchCombo->setVisible(isNew);
    m_fetchBeforeCreateCheck->setVisible(isNew);
    m_newBranchLabel->setVisible(isNew);
    m_newBranchEdit->setVisible(isNew);

    m_existingBranchLabel->setVisible(!isNew);
    m_existingBranchCombo->setVisible(!isNew);
    updateTargetPathPreview();
}

QString CreateWorktreeDialog::currentBaseRef() const {
    const QString text = m_baseBranchCombo->currentText().trimmed();
    const int idx = m_baseBranchCombo->currentIndex();
    if (idx >= 0 && m_baseBranchCombo->itemText(idx) == text) {
        return m_baseBranchCombo->itemData(idx).toString().trimmed();
    }
    QString cleaned = text;
    if (cleaned.startsWith(QStringLiteral("[远端] "))) {
        cleaned = cleaned.mid(5).trimmed();
    } else if (cleaned.startsWith(QStringLiteral("[本地] "))) {
        cleaned = cleaned.mid(5).trimmed();
    }
    return cleaned;
}

void CreateWorktreeDialog::onBaseBranchChanged() {
    const QString text = m_baseBranchCombo->currentText().trimmed();
    const QString ref = currentBaseRef();
    const bool isRemote = text.startsWith(QStringLiteral("[远端] ")) || ref.startsWith(QStringLiteral("origin/"));
    m_fetchBeforeCreateCheck->setChecked(isRemote);
}

void CreateWorktreeDialog::updateTargetPathPreview() {
    const int idx = m_projectCombo->currentIndex();
    if (idx < 0 || idx >= m_projects.size()) {
        m_targetPathLabel->setText(QStringLiteral("-"));
        return;
    }
    const QString repoName = m_projects.at(idx).name;
    const QString branch = m_newBranchRadio->isChecked()
        ? m_newBranchEdit->text().trimmed()
        : m_existingBranchCombo->currentText().trimmed();
    if (branch.isEmpty()) {
        m_targetPathLabel->setText(
            m_settings.worktreeBaseDir + QLatin1Char('/') + WorktreeService::slugifyBranch(repoName) + QStringLiteral("/<分支名>")
        );
        return;
    }
    m_targetPathLabel->setText(WorktreeService::computeTargetPath(m_settings.worktreeBaseDir, repoName, branch));
}

void CreateWorktreeDialog::validateAndAccept() {
    if (m_projects.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("无法创建"), QStringLiteral("当前没有可用的 Git 项目"));
        return;
    }
    const QString branch = m_newBranchRadio->isChecked()
        ? m_newBranchEdit->text().trimmed()
        : m_existingBranchCombo->currentText().trimmed();
    if (branch.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("校验提示"), QStringLiteral("请填写或选择分支名称"));
        return;
    }
    accept();
}

CreateWorktreeRequest CreateWorktreeDialog::buildRequest() const {
    CreateWorktreeRequest req;
    const int idx = m_projectCombo->currentIndex();
    if (idx >= 0 && idx < m_projects.size()) {
        req.repoPath = m_projects.at(idx).mainRepoPath;
        req.repoName = m_projects.at(idx).name;
    }
    req.worktreeBaseDir = m_settings.worktreeBaseDir;
    req.createNewBranch = m_newBranchRadio->isChecked();
    req.branchName = req.createNewBranch
        ? m_newBranchEdit->text().trimmed()
        : m_existingBranchCombo->currentText().trimmed();
    req.baseRef = currentBaseRef();
    req.fetchBeforeCreate = m_fetchBeforeCreateCheck->isChecked();
    req.note = m_noteEdit->text().trimmed();
    req.status = m_statusCombo->currentData().toString();
    req.syncMode = m_syncModeCombo->currentData().toString();
    req.syncNoteToGitDescription = m_settings.syncNoteToGitDescription;

    for (const QString &item : m_syncFilesEdit->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString trimmed = item.trimmed();
        if (!trimmed.isEmpty()) {
            req.syncFiles.append(trimmed);
        }
    }
    return req;
}

bool CreateWorktreeDialog::openIdeAfterCreate() const {
    return m_openIdeCheck->isChecked();
}

QString CreateWorktreeDialog::selectedRepoPath() const {
    return m_projectCombo->currentData().toString();
}

} // namespace wt
