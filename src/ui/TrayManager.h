#pragma once

#include "model/Types.h"

#include <QList>
#include <QObject>
#include <QSystemTrayIcon>

class QMenu;

namespace wt {

class QuickSwitcherPopup;

class TrayManager : public QObject {
    Q_OBJECT

public:
    explicit TrayManager(QObject *parent = nullptr);
    ~TrayManager() override;

    void updateData(
        const QList<ProjectInfo> &projects,
        const QList<IdeInfo> &installedIdes,
        const QString &fallbackIdeId
    );
    void showQuickSwitcher();

signals:
    void showMainWindowRequested();
    void createWorktreeRequested();
    void refreshRequested();
    void openWorktreeRequested(const WorktreeInfo &worktree, const IdeInfo &ide);
    void quitRequested();

private:
    QIcon buildTemplateTrayIcon() const;
    void rebuildTrayMenu();

    QSystemTrayIcon *m_trayIcon = nullptr;
    QMenu *m_menu = nullptr;
    QuickSwitcherPopup *m_popup = nullptr;

    QList<ProjectInfo> m_projects;
    QList<IdeInfo> m_installedIdes;
    QString m_fallbackIdeId;
};

} // namespace wt
