#include "ui/QuickSwitcherPopup.h"

#include "core/IdeLauncher.h"

#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

#include <algorithm>

namespace wt {

QuickSwitcherPopup::QuickSwitcherPopup(QWidget *parent)
    : QWidget(parent, Qt::Popup | Qt::FramelessWindowHint) {
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFixedSize(460, 420);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 6, 6, 6);

    auto *frame = new QFrame(this);
    frame->setObjectName(QStringLiteral("QuickPopupFrame"));
    outer->addWidget(frame);

    auto *layout = new QVBoxLayout(frame);
    layout->setContentsMargins(12, 12, 12, 10);
    layout->setSpacing(8);

    m_searchEdit = new QLineEdit(frame);
    m_searchEdit->setPlaceholderText(QStringLiteral("输入项目名、分支名或中文备注快速直达 IDE..."));
    m_searchEdit->installEventFilter(this);
    layout->addWidget(m_searchEdit);

    m_resultList = new QListWidget(frame);
    m_resultList->setObjectName(QStringLiteral("QuickResultList"));
    layout->addWidget(m_resultList, 1);

    auto *footer = new QHBoxLayout();
    auto *tip = new QLabel(QStringLiteral("回车直接用默认 IDE 打开"), frame);
    tip->setObjectName(QStringLiteral("CardPath"));
    auto *refreshBtn = new QPushButton(QStringLiteral("刷新"), frame);
    refreshBtn->setObjectName(QStringLiteral("GhostButton"));
    auto *mainBtn = new QPushButton(QStringLiteral("打开主窗口"), frame);
    mainBtn->setObjectName(QStringLiteral("PrimaryButton"));
    footer->addWidget(tip);
    footer->addStretch(1);
    footer->addWidget(refreshBtn);
    footer->addWidget(mainBtn);
    layout->addLayout(footer);

    connect(m_searchEdit, &QLineEdit::textChanged, this, &QuickSwitcherPopup::rebuildList);
    connect(m_resultList, &QListWidget::itemActivated, this, [this]() { activateCurrentItem(); });
    connect(m_resultList, &QListWidget::itemClicked, this, [this]() { activateCurrentItem(); });
    connect(refreshBtn, &QPushButton::clicked, this, [this]() { emit refreshRequested(); });
    connect(mainBtn, &QPushButton::clicked, this, [this]() {
        hide();
        emit showMainWindowRequested();
    });
}

void QuickSwitcherPopup::setData(
    const QList<ProjectInfo> &projects,
    const QList<IdeInfo> &installedIdes,
    const QString &fallbackIdeId
) {
    m_projects = projects;
    m_installedIdes = installedIdes;
    m_fallbackIdeId = fallbackIdeId;
    rebuildList(m_searchEdit->text());
}

void QuickSwitcherPopup::showAtPosition(const QPoint &globalPos) {
    m_searchEdit->clear();
    rebuildList(QString());

    QPoint pos = globalPos;
    if (QScreen *screen = QGuiApplication::screenAt(globalPos)) {
        const QRect avail = screen->availableGeometry();
        if (pos.x() + width() > avail.right()) {
            pos.setX(avail.right() - width() - 12);
        }
        if (pos.x() < avail.left()) {
            pos.setX(avail.left() + 12);
        }
        if (pos.y() + height() > avail.bottom()) {
            pos.setY(avail.bottom() - height() - 12);
        }
        if (pos.y() < avail.top()) {
            pos.setY(avail.top() + 8);
        }
    }

    move(pos);
    show();
    raise();
    activateWindow();
    m_searchEdit->setFocus();
}

bool QuickSwitcherPopup::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_searchEdit && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (ke->key() == Qt::Key_Down) {
            const int next = qMin(m_resultList->currentRow() + 1, m_resultList->count() - 1);
            if (next >= 0) m_resultList->setCurrentRow(next);
            return true;
        }
        if (ke->key() == Qt::Key_Up) {
            const int prev = qMax(m_resultList->currentRow() - 1, 0);
            if (prev >= 0) m_resultList->setCurrentRow(prev);
            return true;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            activateCurrentItem();
            return true;
        }
        if (ke->key() == Qt::Key_Escape) {
            hide();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void QuickSwitcherPopup::rebuildList(const QString &query) {
    m_filtered.clear();
    m_resultList->clear();

    const QString q = query.trimmed().toLower();
    for (const auto &project : m_projects) {
        for (const auto &wtItem : project.worktrees) {
            if (!q.isEmpty()) {
                const bool matched = wtItem.repoName.toLower().contains(q)
                    || wtItem.branch.toLower().contains(q)
                    || wtItem.displayNote().toLower().contains(q)
                    || wtItem.path.toLower().contains(q);
                if (!matched) {
                    continue;
                }
            }
            m_filtered.append(wtItem);
        }
    }

    std::sort(m_filtered.begin(), m_filtered.end(), [](const WorktreeInfo &a, const WorktreeInfo &b) {
        if (a.lastOpenedAt != b.lastOpenedAt) {
            return a.lastOpenedAt > b.lastOpenedAt;
        }
        if (a.isDirty() != b.isDirty()) {
            return a.isDirty();
        }
        return a.lastCommitTime > b.lastCommitTime;
    });

    for (const auto &wtItem : m_filtered) {
        const IdeInfo *ide = resolveIdeForWorktree(wtItem);
        const QString note = wtItem.displayNote();
        const QString dirtyTag = wtItem.isDirty()
            ? QStringLiteral(" [改动 %1]").arg(wtItem.totalDirtyCount())
            : QString();
        const QString line1 = QStringLiteral("%1 / %2%3").arg(wtItem.repoName, wtItem.branch, dirtyTag);
        const QString line2 = note.isEmpty() ? wtItem.lastCommitSubject : note;

        auto *item = new QListWidgetItem(
            line2.isEmpty() ? line1 : (line1 + QLatin1Char('\n') + line2),
            m_resultList
        );
        if (ide != nullptr && !ide->icon.isNull()) {
            item->setIcon(ide->icon);
        }
        item->setToolTip(wtItem.path);
    }

    if (m_resultList->count() > 0) {
        m_resultList->setCurrentRow(0);
    }
}

const IdeInfo *QuickSwitcherPopup::resolveIdeForWorktree(const WorktreeInfo &wt) const {
    QString ideId;
    for (const auto &p : m_projects) {
        bool matched = (p.mainRepoPath == wt.repoPath);
        if (!matched) {
            for (const auto &item : p.worktrees) {
                if (item.path == wt.path) {
                    matched = true;
                    break;
                }
            }
        }
        if (matched) {
            ideId = p.effectiveIdeId();
            break;
        }
    }
    if (ideId.isEmpty()) {
        ideId = m_fallbackIdeId;
    }
    const IdeInfo *ide = IdeLauncher::findIdeById(m_installedIdes, ideId);
    if (ide == nullptr && !m_installedIdes.isEmpty()) {
        ide = &m_installedIdes.first();
    }
    return ide;
}

void QuickSwitcherPopup::activateCurrentItem() {
    const int row = m_resultList->currentRow();
    if (row < 0 || row >= m_filtered.size()) {
        return;
    }
    const WorktreeInfo wtItem = m_filtered.at(row);
    const IdeInfo *ide = resolveIdeForWorktree(wtItem);
    if (ide != nullptr) {
        hide();
        emit openWorktreeRequested(wtItem, *ide);
    }
}

} // namespace wt
