#include "ui/CreateWorktreeDialog.h"

#include "core/AiBranchGenerator.h"
#include "core/MetadataStore.h"
#include "core/WorktreeService.h"
#include "ui/AiConfigWidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QSet>
#include <QStyle>
#include <QVBoxLayout>
#include <QWidget>

namespace wt {

CreateWorktreeDialog::CreateWorktreeDialog(
    const QList<ProjectInfo> &projects,
    const AppSettings &settings,
    const QString &preselectedRepoPath,
    QWidget *parent,
    const QString &preselectedExistingBranch,
    MetadataStore *store
)
    : QDialog(parent),
      m_projects(projects),
      m_settings(settings),
      m_store(store),
      m_aiGenerator(new AiBranchGenerator(this)) {
    setWindowTitle(QStringLiteral("新建 Worktree"));
    setMinimumWidth(590);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 18, 18, 18);
    root->setSpacing(12);

    m_formLayout = new QFormLayout();
    m_formLayout->setSpacing(10);
    m_formLayout->setLabelAlignment(Qt::AlignRight);

    m_projectCombo = new QComboBox(this);
    int preIndex = 0;
    for (int i = 0; i < m_projects.size(); ++i) {
        const auto &p = m_projects.at(i);
        m_projectCombo->addItem(p.name, p.mainRepoPath);
        if (p.mainRepoPath == preselectedRepoPath) {
            preIndex = i;
        }
    }
    m_formLayout->addRow(QStringLiteral("所属项目:"), m_projectCombo);

    auto *modeRow = new QHBoxLayout();
    m_newBranchRadio = new QRadioButton(QStringLiteral("基于基准分支新建分支"), this);
    m_existingBranchRadio = new QRadioButton(QStringLiteral("检出已有本地分支"), this);
    m_newBranchRadio->setChecked(true);
    modeRow->addWidget(m_newBranchRadio);
    modeRow->addWidget(m_existingBranchRadio);
    modeRow->addStretch(1);
    m_formLayout->addRow(QStringLiteral("创建方式:"), modeRow);

    m_baseBranchLabel = new QLabel(QStringLiteral("基准分支:"), this);
    m_baseBranchCombo = new QComboBox(this);
    m_baseBranchCombo->setEditable(true);
    m_formLayout->addRow(m_baseBranchLabel, m_baseBranchCombo);

    m_fetchBeforeCreateCheck = new QCheckBox(
        QStringLiteral("创建前先执行 git fetch 拉取远端最新代码（基于远端分支时自动启用 --no-track）"),
        this
    );
    m_formLayout->addRow(QString(), m_fetchBeforeCreateCheck);

    m_newBranchLabel = new QLabel(QStringLiteral("新分支名:"), this);
    m_newBranchRowWidget = new QWidget(this);
    auto *newBranchRow = new QHBoxLayout(m_newBranchRowWidget);
    newBranchRow->setContentsMargins(0, 0, 0, 0);
    newBranchRow->setSpacing(6);

    m_newBranchEdit = new QLineEdit(m_newBranchRowWidget);
    m_newBranchEdit->setPlaceholderText(QStringLiteral("输入英文分支名，或输入中文后点右侧“AI 生成”"));
    m_aiGenerateBtn = new QPushButton(QStringLiteral("AI 生成"), m_newBranchRowWidget);
    m_aiGenerateBtn->setObjectName(QStringLiteral("AiGenerateButton"));
    m_aiConfigBtn = new QPushButton(QStringLiteral("配置"), m_newBranchRowWidget);
    m_aiConfigBtn->setToolTip(QStringLiteral("配置 AI 模型与 OpenAI 兼容接口"));
    newBranchRow->addWidget(m_newBranchEdit, 1);
    newBranchRow->addWidget(m_aiGenerateBtn);
    newBranchRow->addWidget(m_aiConfigBtn);
    m_formLayout->addRow(m_newBranchLabel, m_newBranchRowWidget);

    // AI 候选分支名展示区（未触发生成时隐藏，不占空间）
    m_aiPanelWidget = new QWidget(this);
    m_aiPanelWidget->setObjectName(QStringLiteral("AiCandidatesPanel"));
    auto *aiPanelLayout = new QVBoxLayout(m_aiPanelWidget);
    aiPanelLayout->setContentsMargins(10, 8, 10, 8);
    aiPanelLayout->setSpacing(6);

    m_aiStatusLabel = new QLabel(m_aiPanelWidget);
    m_aiStatusLabel->setObjectName(QStringLiteral("AiStatusLabel"));
    m_aiStatusLabel->setWordWrap(true);
    aiPanelLayout->addWidget(m_aiStatusLabel);

    m_aiCandidatesContainer = new QWidget(m_aiPanelWidget);
    m_aiCandidatesLayout = new QVBoxLayout(m_aiCandidatesContainer);
    m_aiCandidatesLayout->setContentsMargins(0, 0, 0, 0);
    m_aiCandidatesLayout->setSpacing(4);
    aiPanelLayout->addWidget(m_aiCandidatesContainer);
    m_aiCandidatesContainer->hide();

    m_formLayout->addRow(QString(), m_aiPanelWidget);
    m_aiPanelWidget->hide();

    m_existingBranchLabel = new QLabel(QStringLiteral("本地分支:"), this);
    m_existingBranchCombo = new QComboBox(this);
    m_formLayout->addRow(m_existingBranchLabel, m_existingBranchCombo);

    m_targetPathLabel = new QLabel(this);
    m_targetPathLabel->setObjectName(QStringLiteral("CardPath"));
    m_targetPathLabel->setWordWrap(true);
    m_formLayout->addRow(QStringLiteral("落盘路径:"), m_targetPathLabel);

    m_noteEdit = new QLineEdit(this);
    m_noteEdit->setPlaceholderText(QStringLiteral("写一句中文说明，例如: SSO登录改版，重构token刷新"));
    m_formLayout->addRow(QStringLiteral("功能备注:"), m_noteEdit);

    m_statusCombo = new QComboBox(this);
    for (const QString &key : allStatusKeys()) {
        m_statusCombo->addItem(statusLabel(key), key);
    }
    m_formLayout->addRow(QStringLiteral("初始状态:"), m_statusCombo);

    auto *syncRow = new QHBoxLayout();
    m_syncFilesEdit = new QLineEdit(this);
    m_syncFilesEdit->setPlaceholderText(QStringLiteral("逗号分隔，如: .env, .env.local"));
    m_syncModeCombo = new QComboBox(this);
    m_syncModeCombo->addItem(QStringLiteral("复制文件"), QStringLiteral("copy"));
    m_syncModeCombo->addItem(QStringLiteral("创建软链"), QStringLiteral("symlink"));
    m_syncModeCombo->setFixedWidth(110);
    syncRow->addWidget(m_syncFilesEdit, 1);
    syncRow->addWidget(m_syncModeCombo);
    m_formLayout->addRow(QStringLiteral("同步忽略文件:"), syncRow);

    root->addLayout(m_formLayout);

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
    connect(m_newBranchEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
        updateTargetPathPreview();
        updateCandidateSelectionHighlight(text.trimmed());
    });
    connect(m_existingBranchCombo, &QComboBox::currentTextChanged, this, &CreateWorktreeDialog::updateTargetPathPreview);
    connect(m_aiGenerateBtn, &QPushButton::clicked, this, &CreateWorktreeDialog::onAiGenerateClicked);
    connect(m_aiConfigBtn, &QPushButton::clicked, this, &CreateWorktreeDialog::onOpenAiConfigClicked);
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

    updateAiButtonTooltip();
    onBranchModeChanged();
}

CreateWorktreeDialog::~CreateWorktreeDialog() {
    if (m_aiGenerator != nullptr) {
        m_aiGenerator->cancelActiveRequest();
    }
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
    m_newBranchRowWidget->setVisible(isNew);

    m_existingBranchLabel->setVisible(!isNew);
    m_existingBranchCombo->setVisible(!isNew);
    updateAiPanelVisibility();
    updateTargetPathPreview();
}

void CreateWorktreeDialog::updateAiPanelVisibility() {
    const bool showPanel = m_newBranchRadio->isChecked() && m_hasAiPanelContent;
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
    m_formLayout->setRowVisible(m_aiPanelWidget, showPanel);
#else
    m_aiPanelWidget->setVisible(showPanel);
#endif
}

void CreateWorktreeDialog::updateAiButtonTooltip() {
    QString err;
    if (AiBranchGenerator::validateSettings(m_settings, &err)) {
        m_aiGenerateBtn->setToolTip(
            QStringLiteral("根据中文描述生成 3 个英文候选分支名（当前模型: %1）").arg(m_settings.aiModel.trimmed())
        );
    } else {
        m_aiGenerateBtn->setToolTip(QStringLiteral("尚未配置 AI 模型，点击可快速前往配置"));
    }
}

QString CreateWorktreeDialog::resolveAiInputText() const {
    const QString branchInput = m_newBranchEdit->text().trimmed();
    const QString noteInput = m_noteEdit->text().trimmed();

    // 若当前新分支名框里就是刚点选过的英文候选，优先沿用原始中文描述（或已填备注）重新生成
    if (!branchInput.isEmpty() && m_lastCandidates.contains(branchInput)) {
        if (!m_lastAiSourceText.isEmpty()) {
            return m_lastAiSourceText;
        }
        if (!noteInput.isEmpty()) {
            return noteInput;
        }
    }

    if (!branchInput.isEmpty()) {
        return branchInput;
    }
    return noteInput;
}

void CreateWorktreeDialog::onOpenAiConfigClicked() {
    AiConfigDialog dlg(m_settings, this);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    m_settings = dlg.resultSettings();
    if (m_store != nullptr) {
        m_store->saveSettings(m_settings);
    }
    updateAiButtonTooltip();
    emit settingsUpdated(m_settings);
}

void CreateWorktreeDialog::onAiGenerateClicked() {
    QString validationErr;
    if (!AiBranchGenerator::validateSettings(m_settings, &validationErr)) {
        const auto reply = QMessageBox::question(
            this,
            QStringLiteral("尚未配置 AI 模型"),
            validationErr + QStringLiteral("\n\n是否现在打开 AI 模型配置窗口？"),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::Yes
        );
        if (reply != QMessageBox::Yes) {
            return;
        }
        onOpenAiConfigClicked();
        if (!AiBranchGenerator::validateSettings(m_settings, &validationErr)) {
            return;
        }
    }

    const QString sourceText = resolveAiInputText();
    if (sourceText.isEmpty()) {
        m_hasAiPanelContent = true;
        clearAiCandidates();
        setAiStatus(QStringLiteral("请先在“新分支名”或“功能备注”中输入中文需求描述，再点击 AI 生成。"), QStringLiteral("error"));
        updateAiPanelVisibility();
        m_newBranchEdit->setFocus();
        return;
    }

    m_lastAiSourceText = sourceText;
    m_hasAiPanelContent = true;
    clearAiCandidates();
    setAiStatus(
        QStringLiteral("正在调用 %1 生成 3 个英文候选分支名...").arg(m_settings.aiModel.trimmed()),
        QStringLiteral("info")
    );
    updateAiPanelVisibility();

    m_aiGenerateBtn->setEnabled(false);
    m_aiGenerateBtn->setText(QStringLiteral("生成中..."));
    m_aiConfigBtn->setEnabled(false);

    QString repoName;
    const int idx = m_projectCombo->currentIndex();
    if (idx >= 0 && idx < m_projects.size()) {
        repoName = m_projects.at(idx).name;
    }
    const QString baseRef = currentBaseRef();

    QPointer<CreateWorktreeDialog> guard(this);
    m_aiGenerator->generateBranchCandidates(
        m_settings,
        sourceText,
        repoName,
        baseRef,
        [guard](const AiGenerateResult &res) {
            if (!guard) {
                return;
            }
            guard->m_aiGenerateBtn->setEnabled(true);
            guard->m_aiGenerateBtn->setText(QStringLiteral("AI 生成"));
            guard->m_aiConfigBtn->setEnabled(true);

            if (!res.ok || res.candidates.isEmpty()) {
                guard->clearAiCandidates();
                guard->setAiStatus(
                    QStringLiteral("生成失败: ") + res.errorMessage,
                    QStringLiteral("error")
                );
                guard->updateAiPanelVisibility();
                return;
            }

            guard->m_lastCandidates = res.candidates;
            guard->setAiStatus(
                QStringLiteral("点击下方候选填入新分支名（模型: %1，可再点“AI 生成”换一批）：")
                    .arg(guard->m_settings.aiModel.trimmed()),
                QStringLiteral("success")
            );
            guard->renderAiCandidates(res.candidates);
            guard->updateAiPanelVisibility();
        }
    );
}

void CreateWorktreeDialog::clearAiCandidates() {
    m_candidateButtons.clear();
    while (QLayoutItem *item = m_aiCandidatesLayout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
    m_aiCandidatesContainer->hide();
}

void CreateWorktreeDialog::renderAiCandidates(const QStringList &candidates) {
    clearAiCandidates();
    for (int i = 0; i < candidates.size(); ++i) {
        const QString branch = candidates.at(i);
        auto *btn = new QPushButton(QStringLiteral("%1.  %2").arg(i + 1).arg(branch), m_aiCandidatesContainer);
        btn->setObjectName(QStringLiteral("AiCandidateButton"));
        btn->setProperty("candidateBranch", branch);
        btn->setProperty("selected", false);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setToolTip(QStringLiteral("点击将 %1 填入新分支名").arg(branch));
        connect(btn, &QPushButton::clicked, this, [this, branch]() {
            onCandidateSelected(branch);
        });
        m_aiCandidatesLayout->addWidget(btn);
        m_candidateButtons.append(btn);
    }
    m_aiCandidatesContainer->show();
    updateCandidateSelectionHighlight(m_newBranchEdit->text().trimmed());
}

void CreateWorktreeDialog::onCandidateSelected(const QString &branchName) {
    m_newBranchEdit->setText(branchName);
    if (m_noteEdit->text().trimmed().isEmpty() && AiBranchGenerator::containsChinese(m_lastAiSourceText)) {
        m_noteEdit->setText(m_lastAiSourceText);
    }
    updateCandidateSelectionHighlight(branchName);
}

void CreateWorktreeDialog::updateCandidateSelectionHighlight(const QString &selectedBranch) {
    for (QPushButton *btn : m_candidateButtons) {
        if (btn == nullptr) {
            continue;
        }
        const bool isSelected = !selectedBranch.isEmpty()
            && btn->property("candidateBranch").toString() == selectedBranch;
        if (btn->property("selected").toBool() != isSelected) {
            btn->setProperty("selected", isSelected);
            btn->style()->unpolish(btn);
            btn->style()->polish(btn);
        }
    }
}

void CreateWorktreeDialog::setAiStatus(const QString &text, const QString &state) {
    m_aiStatusLabel->setText(text);
    m_aiStatusLabel->setProperty("aiState", state);
    m_aiStatusLabel->style()->unpolish(m_aiStatusLabel);
    m_aiStatusLabel->style()->polish(m_aiStatusLabel);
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

AppSettings CreateWorktreeDialog::currentSettings() const {
    return m_settings;
}

} // namespace wt
