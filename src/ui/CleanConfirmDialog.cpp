#include "ui/CleanConfirmDialog.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace wt {

CleanConfirmDialog::CleanConfirmDialog(
    const WorktreeInfo &worktree,
    const RemovalCheckResult &safetyCheck,
    const QString &recycleTargetPreview,
    QWidget *parent
)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("移入 Worktree 回收目录"));
    setMinimumWidth(560);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 18, 18, 18);
    root->setSpacing(10);

    auto *title = new QLabel(
        QStringLiteral("将工作树移入回收目录: %1 / %2").arg(worktree.repoName, worktree.branch),
        this
    );
    title->setObjectName(QStringLiteral("CardNote"));
    root->addWidget(title);

    auto *policyHint = new QLabel(
        QStringLiteral("不会物理删除任何文件，仅将该目录整体移动至回收目录并解除 Git worktree 关联，后续可自行手动删除。"),
        this
    );
    policyHint->setWordWrap(true);
    root->addWidget(policyHint);

    auto *pathLabel = new QLabel(
        QStringLiteral("原路径: %1\n目标回收路径: %2").arg(worktree.path, recycleTargetPreview),
        this
    );
    pathLabel->setObjectName(QStringLiteral("CardPath"));
    pathLabel->setWordWrap(true);
    pathLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(pathLabel);

    if (!worktree.displayNote().isEmpty()) {
        auto *noteLabel = new QLabel(QStringLiteral("备注: ") + worktree.displayNote(), this);
        noteLabel->setWordWrap(true);
        root->addWidget(noteLabel);
    }

    if (!safetyCheck.submodules.isEmpty()) {
        auto *subLabel = new QLabel(
            QStringLiteral("包含子模块: %1（将随工作树目录完整移入回收目录）").arg(safetyCheck.submodules.join(QStringLiteral(", "))),
            this
        );
        subLabel->setProperty("badge", QStringLiteral("ahead"));
        subLabel->setWordWrap(true);
        root->addWidget(subLabel);
    }

    if (safetyCheck.hasRisks()) {
        auto *warnLabel = new QLabel(
            QStringLiteral("检测到未提交改动或未推送提交，默认已阻止操作，请核对以下明细:"),
            this
        );
        warnLabel->setProperty("badge", QStringLiteral("warning"));
        warnLabel->setWordWrap(true);
        root->addWidget(warnLabel);

        auto *detailBox = new QPlainTextEdit(this);
        detailBox->setReadOnly(true);
        detailBox->setMaximumHeight(180);

        QStringList lines;
        if (!safetyCheck.dirtyFiles.isEmpty()) {
            lines << QStringLiteral("[未提交文件 (%1)]").arg(safetyCheck.dirtyFiles.size());
            lines << safetyCheck.dirtyFiles;
        }
        if (!safetyCheck.unpushedCommits.isEmpty()) {
            if (!lines.isEmpty()) lines << QString();
            lines << QStringLiteral("[未推送提交 (%1)]").arg(safetyCheck.unpushedCommits.size());
            lines << safetyCheck.unpushedCommits;
        }
        if (!safetyCheck.submoduleRisks.isEmpty()) {
            if (!lines.isEmpty()) lines << QString();
            lines << QStringLiteral("[子模块风险 (%1)]").arg(safetyCheck.submoduleRisks.size());
            lines << safetyCheck.submoduleRisks;
        }
        detailBox->setPlainText(lines.join(QLatin1Char('\n')));
        root->addWidget(detailBox);

        m_forceCheck = new QCheckBox(
            QStringLiteral("我已知晓上述未提交/未推送风险，仍将该工作树移入回收目录"),
            this
        );
        root->addWidget(m_forceCheck);
    } else {
        auto *safeLabel = new QLabel(
            QStringLiteral("安全检查通过: 工作区与子模块均无未提交改动和未推送提交，可以放心移入回收目录。"),
            this
        );
        safeLabel->setProperty("badge", QStringLiteral("clean"));
        safeLabel->setWordWrap(true);
        root->addWidget(safeLabel);
    }

    const bool canDeleteBranch = !worktree.isDetached && !worktree.branch.isEmpty()
                                 && worktree.branch != worktree.baseBranch;
    m_deleteBranchCheck = new QCheckBox(
        QStringLiteral("同时删除本地分支 (%1)（默认不删除）").arg(worktree.branch),
        this
    );
    m_deleteBranchCheck->setEnabled(canDeleteBranch);
    m_deleteBranchCheck->setChecked(false);
    root->addWidget(m_deleteBranchCheck);

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), this);
    m_confirmBtn = new QPushButton(QStringLiteral("确认移入回收目录"), this);
    m_confirmBtn->setObjectName(QStringLiteral("DangerButton"));
    if (safetyCheck.hasRisks()) {
        m_confirmBtn->setEnabled(false);
        connect(m_forceCheck, &QCheckBox::toggled, m_confirmBtn, &QPushButton::setEnabled);
    }
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(m_confirmBtn);
    root->addLayout(btnRow);

    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_confirmBtn, &QPushButton::clicked, this, &QDialog::accept);
}

bool CleanConfirmDialog::forceRemove() const {
    return m_forceCheck != nullptr && m_forceCheck->isChecked();
}

bool CleanConfirmDialog::deleteLocalBranch() const {
    return m_deleteBranchCheck != nullptr && m_deleteBranchCheck->isChecked();
}

} // namespace wt
