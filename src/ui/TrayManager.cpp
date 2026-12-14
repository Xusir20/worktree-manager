#include "ui/TrayManager.h"

#include "core/IdeLauncher.h"
#include "ui/QuickSwitcherPopup.h"

#include <QCursor>
#include <QGuiApplication>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QScreen>

#include <algorithm>

namespace wt {

TrayManager::TrayManager(QObject *parent)
    : QObject(parent),
      m_trayIcon(new QSystemTrayIcon(this)),
      m_menu(new QMenu()),
      m_popup(new QuickSwitcherPopup()) {
    m_trayIcon->setIcon(buildTemplateTrayIcon());
    m_trayIcon->setToolTip(QStringLiteral("Worktree Manager"));
    m_trayIcon->setContextMenu(m_menu);
    rebuildTrayMenu();
    m_trayIcon->show();

#ifdef Q_OS_WIN
    connect(m_trayIcon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            emit showMainWindowRequested();
        }
    });
#endif

    connect(m_popup, &QuickSwitcherPopup::openWorktreeRequested, this, &TrayManager::openWorktreeRequested);
    connect(m_popup, &QuickSwitcherPopup::showMainWindowRequested, this, &TrayManager::showMainWindowRequested);
    connect(m_popup, &QuickSwitcherPopup::refreshRequested, this, &TrayManager::refreshRequested);
}

TrayManager::~TrayManager() {
    delete m_popup;
    delete m_menu;
}

QIcon TrayManager::buildTemplateTrayIcon() const {
#ifdef Q_OS_WIN
    QIcon appIcon(QStringLiteral(":/icons/app_icon.png"));
    if (!appIcon.isNull()) {
        return appIcon;
    }
#endif
    QPixmap pixmap(36, 36);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    QPen pen(Qt::black, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);

    // Minimal git worktree branch glyph
    painter.drawLine(11, 9, 11, 27);
    painter.drawLine(11, 18, 25, 11);
    painter.drawLine(11, 22, 25, 25);

    painter.setBrush(Qt::black);
    painter.drawEllipse(QPointF(11, 9), 3.2, 3.2);
    painter.drawEllipse(QPointF(11, 27), 3.2, 3.2);
    painter.drawEllipse(QPointF(25, 11), 3.2, 3.2);
    painter.drawEllipse(QPointF(25, 25), 3.2, 3.2);

    QIcon icon(pixmap);
#ifdef Q_OS_MACOS
    icon.setIsMask(true);
#endif
    return icon;
}

void TrayManager::updateData(
    const QList<ProjectInfo> &projects,
    const QList<IdeInfo> &installedIdes,
    const QString &fallbackIdeId
) {
    m_projects = projects;
    m_installedIdes = installedIdes;
    m_fallbackIdeId = fallbackIdeId;
    m_popup->setData(projects, installedIdes, fallbackIdeId);
    rebuildTrayMenu();
}

void TrayManager::showQuickSwitcher() {
    QPoint pos = QCursor::pos();
    const QRect trayRect = m_trayIcon->geometry();
    if (trayRect.isValid() && !trayRect.isNull()) {
        pos = QPoint(trayRect.center().x() - m_popup->width() / 2, trayRect.bottom() + 6);
    } else if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QRect avail = screen->availableGeometry();
        pos = QPoint(avail.right() - m_popup->width() - 16, avail.top() + 8);
    }
    m_popup->showAtPosition(pos);
}

void TrayManager::rebuildTrayMenu() {
    m_menu->clear();

    QAction *quickAct = m_menu->addAction(QStringLiteral("极速搜索工作树..."));
    connect(quickAct, &QAction::triggered, this, &TrayManager::showQuickSwitcher);

    QAction *showMainAct = m_menu->addAction(QStringLiteral("打开主窗口"));
    connect(showMainAct, &QAction::triggered, this, &TrayManager::showMainWindowRequested);

    QAction *newWtAct = m_menu->addAction(QStringLiteral("新建 Worktree..."));
    connect(newWtAct, &QAction::triggered, this, &TrayManager::createWorktreeRequested);

    QAction *refreshAct = m_menu->addAction(QStringLiteral("刷新状态"));
    connect(refreshAct, &QAction::triggered, this, &TrayManager::refreshRequested);

    // Quick access to top 8 active/recent worktrees
    QList<WorktreeInfo> flat;
    for (const auto &p : m_projects) {
        for (const auto &wtItem : p.worktrees) {
            flat.append(wtItem);
        }
    }
    std::sort(flat.begin(), flat.end(), [](const WorktreeInfo &a, const WorktreeInfo &b) {
        if (a.lastOpenedAt != b.lastOpenedAt) {
            return a.lastOpenedAt > b.lastOpenedAt;
        }
        if (a.isDirty() != b.isDirty()) {
            return a.isDirty();
        }
        return a.lastCommitTime > b.lastCommitTime;
    });

    if (!flat.isEmpty()) {
        m_menu->addSeparator();
        QAction *header = m_menu->addAction(QStringLiteral("最近 / 活跃工作树"));
        header->setEnabled(false);

        const int limit = qMin(8, static_cast<int>(flat.size()));
        for (int i = 0; i < limit; ++i) {
            const WorktreeInfo wtItem = flat.at(i);
            QString ideId;
            for (const auto &p : m_projects) {
                bool matched = (p.mainRepoPath == wtItem.repoPath);
                if (!matched) {
                    for (const auto &item : p.worktrees) {
                        if (item.path == wtItem.path) {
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
            if (ideId.isEmpty()) ideId = m_fallbackIdeId;
            const IdeInfo *ide = IdeLauncher::findIdeById(m_installedIdes, ideId);
            if (ide == nullptr && !m_installedIdes.isEmpty()) {
                ide = &m_installedIdes.first();
            }

            QString label = QStringLiteral("%1 / %2").arg(wtItem.repoName, wtItem.branch);
            if (!wtItem.displayNote().isEmpty()) {
                QString shortNote = wtItem.displayNote();
                if (shortNote.size() > 18) shortNote = shortNote.left(18) + QStringLiteral("...");
                label += QStringLiteral(" — ") + shortNote;
            }
            if (wtItem.isDirty()) {
                label += QStringLiteral(" *");
            }

            QAction *act = (ide != nullptr)
                ? m_menu->addAction(ide->icon, label)
                : m_menu->addAction(label);
            if (ide != nullptr) {
                const IdeInfo ideCopy = *ide;
                connect(act, &QAction::triggered, this, [this, wtItem, ideCopy]() {
                    emit openWorktreeRequested(wtItem, ideCopy);
                });
            }
        }
    }

    m_menu->addSeparator();
    QAction *quitAct = m_menu->addAction(QStringLiteral("退出 Worktree Manager"));
    connect(quitAct, &QAction::triggered, this, &TrayManager::quitRequested);
}

} // namespace wt
