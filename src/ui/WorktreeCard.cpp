#include "ui/WorktreeCard.h"

#include "core/IdeLauncher.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

namespace wt {

WorktreeCard::WorktreeCard(
    const WorktreeInfo &info,
    const ProjectInfo &project,
    const QList<IdeInfo> &installedIdes,
    const QString &fallbackIdeId,
    QWidget *parent
)
    : QFrame(parent), m_info(info) {
    setObjectName(QStringLiteral("WorktreeCard"));
    setFrameShape(QFrame::StyledPanel);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(8);

    // Row 1: Repo/Branch + Badges + Status Selector
    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(6);

    auto *repoBranchLabel = new QLabel(
        QStringLiteral("%1  /  %2").arg(info.repoName, info.branch),
        this
    );
    repoBranchLabel->setObjectName(QStringLiteral("CardRepoBranch"));
    topRow->addWidget(repoBranchLabel);

    if (info.isMainWorktree) {
        topRow->addWidget(createBadge(QStringLiteral("主工作树"), QStringLiteral("main")));
    }

    if (info.isDirty()) {
        QStringList parts;
        if (info.stagedCount > 0) parts << QStringLiteral("暂存 %1").arg(info.stagedCount);
        if (info.modifiedCount > 0) parts << QStringLiteral("修改 %1").arg(info.modifiedCount);
        if (info.untrackedCount > 0) parts << QStringLiteral("未跟踪 %1").arg(info.untrackedCount);
        topRow->addWidget(createBadge(parts.join(QStringLiteral(" · ")), QStringLiteral("dirty")));
    } else {
        topRow->addWidget(createBadge(QStringLiteral("干净"), QStringLiteral("clean")));
    }

    if (!info.isDetached && !info.isBare) {
        if (info.hasRemoteBranch()) {
            QString remoteText = QStringLiteral("本地+远端");
            if (info.aheadCount > 0 || info.behindCount > 0) {
                QStringList diffParts;
                if (info.aheadCount > 0) diffParts << QStringLiteral("领先 %1").arg(info.aheadCount);
                if (info.behindCount > 0) diffParts << QStringLiteral("落后 %1").arg(info.behindCount);
                remoteText += QStringLiteral(" · ") + diffParts.join(QStringLiteral(" / "));
            }
            QLabel *remoteBadge = createBadge(remoteText, QStringLiteral("ahead"));
            remoteBadge->setToolTip(QStringLiteral("远端分支: ") + info.remoteBranch);
            topRow->addWidget(remoteBadge);
        } else {
            QLabel *localBadge = createBadge(QStringLiteral("仅本地"), QStringLiteral("main"));
            localBadge->setToolTip(QStringLiteral("该分支仅存在于本地，尚未推送到远端"));
            topRow->addWidget(localBadge);
        }

        if (!info.parentBaseBranch.isEmpty()) {
            QLabel *baseBadge = createBadge(QStringLiteral("基于 ") + info.parentBaseBranch, QStringLiteral("main"));
            baseBadge->setToolTip(QStringLiteral("该分支的基底分支: ") + info.parentBaseBranch);
            topRow->addWidget(baseBadge);
        }
    }

    if (info.isMerged()) {
        QLabel *mergedBadge = createBadge(QStringLiteral("已合入 ") + info.mergedSummary(), QStringLiteral("merged"));
        mergedBadge->setToolTip(QStringLiteral("已合入以下分支: ") + info.mergedIntoBranches.join(QStringLiteral(", ")));
        topRow->addWidget(mergedBadge);
    }

    if (info.isPrunable) {
        topRow->addWidget(createBadge(QStringLiteral("目录已缺失"), QStringLiteral("warning")));
    }

    topRow->addStretch(1);

    m_statusCombo = new QComboBox(this);
    m_statusCombo->setFixedWidth(96);
    for (const QString &key : allStatusKeys()) {
        m_statusCombo->addItem(statusLabel(key), key);
    }
    const int idx = m_statusCombo->findData(info.status);
    m_statusCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    connect(m_statusCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        const QString newStatus = m_statusCombo->currentData().toString();
        m_info.status = newStatus;
        emit noteUpdated(m_info, m_info.displayNote(), newStatus);
    });
    topRow->addWidget(m_statusCombo);
    root->addLayout(topRow);

    // Row 2: Prominent Chinese Task Note + Inline Editor
    auto *noteDisplayRow = new QHBoxLayout();
    noteDisplayRow->setSpacing(8);

    const QString noteText = info.displayNote();
    m_noteLabel = new QLabel(
        noteText.isEmpty() ? QStringLiteral("未填写功能备注（点击右侧添加说明，方便记住当前任务）") : noteText,
        this
    );
    m_noteLabel->setObjectName(noteText.isEmpty() ? QStringLiteral("CardNotePlaceholder") : QStringLiteral("CardNote"));
    m_noteLabel->setWordWrap(true);
    m_noteLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    noteDisplayRow->addWidget(m_noteLabel, 1);

    m_editNoteBtn = new QPushButton(QStringLiteral("编辑备注"), this);
    m_editNoteBtn->setObjectName(QStringLiteral("GhostButton"));
    connect(m_editNoteBtn, &QPushButton::clicked, this, &WorktreeCard::enterEditMode);
    noteDisplayRow->addWidget(m_editNoteBtn);
    root->addLayout(noteDisplayRow);

    m_editRow = new QWidget(this);
    auto *editLayout = new QHBoxLayout(m_editRow);
    editLayout->setContentsMargins(0, 0, 0, 0);
    editLayout->setSpacing(6);
    m_noteEdit = new QLineEdit(noteText, m_editRow);
    m_noteEdit->setPlaceholderText(QStringLiteral("输入该工作树正在开发的功能说明，回车保存"));
    auto *saveNoteBtn = new QPushButton(QStringLiteral("保存"), m_editRow);
    saveNoteBtn->setObjectName(QStringLiteral("PrimaryButton"));
    auto *cancelNoteBtn = new QPushButton(QStringLiteral("取消"), m_editRow);
    editLayout->addWidget(m_noteEdit, 1);
    editLayout->addWidget(saveNoteBtn);
    editLayout->addWidget(cancelNoteBtn);
    m_editRow->hide();
    root->addWidget(m_editRow);

    connect(m_noteEdit, &QLineEdit::returnPressed, this, [this]() { exitEditMode(true); });
    connect(saveNoteBtn, &QPushButton::clicked, this, [this]() { exitEditMode(true); });
    connect(cancelNoteBtn, &QPushButton::clicked, this, [this]() { exitEditMode(false); });

    // Row 3: Commit info + Path
    auto *metaRow = new QHBoxLayout();
    metaRow->setSpacing(12);

    QString commitLine;
    if (!info.lastCommitSubject.isEmpty()) {
        commitLine = QStringLiteral("%1 · %2 %3")
                         .arg(formatRelativeTime(info.lastCommitTime), info.headCommit, info.lastCommitSubject);
    } else if (!info.headCommit.isEmpty()) {
        commitLine = QStringLiteral("HEAD %1").arg(info.headCommit);
    } else {
        commitLine = QStringLiteral("尚无提交记录");
    }
    auto *commitLabel = new QLabel(commitLine, this);
    commitLabel->setObjectName(QStringLiteral("CardCommit"));
    commitLabel->setToolTip(commitLine);
    metaRow->addWidget(commitLabel, 1);

    auto *pathLabel = new QLabel(shortenHomePath(info.path), this);
    pathLabel->setObjectName(QStringLiteral("CardPath"));
    pathLabel->setToolTip(info.path);
    pathLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    metaRow->addWidget(pathLabel);
    root->addLayout(metaRow);

    // Row 4: Action Bar
    auto *actionRow = new QHBoxLayout();
    actionRow->setSpacing(8);

    QString targetIdeId = project.effectiveIdeId();
    if (targetIdeId.isEmpty()) {
        targetIdeId = fallbackIdeId;
    }
    const IdeInfo *defaultIde = IdeLauncher::findIdeById(installedIdes, targetIdeId);
    if (defaultIde == nullptr && !installedIdes.isEmpty()) {
        defaultIde = &installedIdes.first();
    }

    if (defaultIde != nullptr) {
        const IdeInfo ideCopy = *defaultIde;
        auto *openDefaultBtn = new QPushButton(QStringLiteral("在 %1 打开").arg(ideCopy.name), this);
        openDefaultBtn->setObjectName(QStringLiteral("PrimaryButton"));
        if (!ideCopy.icon.isNull()) {
            openDefaultBtn->setIcon(ideCopy.icon);
            openDefaultBtn->setIconSize(QSize(16, 16));
        }
        connect(openDefaultBtn, &QPushButton::clicked, this, [this, ideCopy]() {
            emit openInIdeRequested(m_info, ideCopy);
        });
        actionRow->addWidget(openDefaultBtn);
    }

    if (installedIdes.size() > 1) {
        auto *otherIdeBtn = new QPushButton(QStringLiteral("其他 IDE"), this);
        auto *ideMenu = new QMenu(otherIdeBtn);
        for (const auto &ide : installedIdes) {
            QAction *act = ideMenu->addAction(ide.icon, ide.name);
            connect(act, &QAction::triggered, this, [this, ide]() {
                emit openInIdeRequested(m_info, ide);
            });
        }
        otherIdeBtn->setMenu(ideMenu);
        actionRow->addWidget(otherIdeBtn);
    }

    auto *termBtn = new QPushButton(QStringLiteral("终端"), this);
    connect(termBtn, &QPushButton::clicked, this, [this]() { emit openInTerminalRequested(m_info); });
    actionRow->addWidget(termBtn);

#ifdef Q_OS_WIN
    auto *finderBtn = new QPushButton(QStringLiteral("资源管理器"), this);
#else
    auto *finderBtn = new QPushButton(QStringLiteral("Finder"), this);
#endif
    connect(finderBtn, &QPushButton::clicked, this, [this]() { emit revealInFinderRequested(m_info); });
    actionRow->addWidget(finderBtn);

    auto *copyPathBtn = new QPushButton(QStringLiteral("复制路径"), this);
    connect(copyPathBtn, &QPushButton::clicked, this, [this, copyPathBtn]() {
        if (auto *cb = QApplication::clipboard()) {
            cb->setText(m_info.path);
            copyPathBtn->setText(QStringLiteral("已复制"));
        }
    });
    actionRow->addWidget(copyPathBtn);

    actionRow->addStretch(1);

    if (!info.isMainWorktree) {
        auto *cleanBtn = new QPushButton(QStringLiteral("移入回收站"), this);
        cleanBtn->setObjectName(QStringLiteral("DangerButton"));
        connect(cleanBtn, &QPushButton::clicked, this, [this]() { emit cleanRequested(m_info); });
        actionRow->addWidget(cleanBtn);
    }

    root->addLayout(actionRow);
}

QLabel *WorktreeCard::createBadge(const QString &text, const QString &badgeType) {
    auto *label = new QLabel(text, this);
    label->setProperty("badge", badgeType);
    return label;
}

void WorktreeCard::enterEditMode() {
    m_noteLabel->hide();
    m_editNoteBtn->hide();
    m_noteEdit->setText(m_info.displayNote());
    m_editRow->show();
    m_noteEdit->setFocus();
    m_noteEdit->selectAll();
}

void WorktreeCard::exitEditMode(bool save) {
    m_editRow->hide();
    m_noteLabel->show();
    m_editNoteBtn->show();
    if (!save) {
        return;
    }

    const QString newNote = m_noteEdit->text().trimmed();
    m_info.note = newNote;
    m_noteLabel->setText(
        newNote.isEmpty() ? QStringLiteral("未填写功能备注（点击右侧添加说明，方便记住当前任务）") : newNote
    );
    m_noteLabel->setObjectName(newNote.isEmpty() ? QStringLiteral("CardNotePlaceholder") : QStringLiteral("CardNote"));
    m_noteLabel->style()->unpolish(m_noteLabel);
    m_noteLabel->style()->polish(m_noteLabel);

    emit noteUpdated(m_info, newNote, m_statusCombo->currentData().toString());
}

QString WorktreeCard::formatRelativeTime(const QDateTime &dt) const {
    if (!dt.isValid()) {
        return QStringLiteral("未知时间");
    }
    const qint64 secs = dt.secsTo(QDateTime::currentDateTime());
    if (secs < 60) {
        return QStringLiteral("刚刚");
    }
    if (secs < 3600) {
        return QStringLiteral("%1 分钟前").arg(secs / 60);
    }
    if (secs < 86400) {
        return QStringLiteral("%1 小时前").arg(secs / 3600);
    }
    const qint64 days = secs / 86400;
    if (days < 30) {
        return QStringLiteral("%1 天前").arg(days);
    }
    return dt.toString(QStringLiteral("yyyy-MM-dd"));
}

QString WorktreeCard::shortenHomePath(const QString &path) const {
    const QString home = QDir::homePath();
    if (path.startsWith(home)) {
        return QStringLiteral("~") + path.mid(home.size());
    }
    return path;
}

} // namespace wt
