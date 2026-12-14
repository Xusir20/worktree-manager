#pragma once

#include "model/Types.h"

#include <QList>
#include <QWidget>

class QLineEdit;
class QListWidget;

namespace wt {

class QuickSwitcherPopup : public QWidget {
    Q_OBJECT

public:
    explicit QuickSwitcherPopup(QWidget *parent = nullptr);

    void setData(
        const QList<ProjectInfo> &projects,
        const QList<IdeInfo> &installedIdes,
        const QString &fallbackIdeId
    );
    void showAtPosition(const QPoint &globalPos);

signals:
    void openWorktreeRequested(const WorktreeInfo &worktree, const IdeInfo &ide);
    void showMainWindowRequested();
    void refreshRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void rebuildList(const QString &query);
    void activateCurrentItem();
    const IdeInfo *resolveIdeForWorktree(const WorktreeInfo &wt) const;

    QList<ProjectInfo> m_projects;
    QList<WorktreeInfo> m_filtered;
    QList<IdeInfo> m_installedIdes;
    QString m_fallbackIdeId;

    QLineEdit *m_searchEdit = nullptr;
    QListWidget *m_resultList = nullptr;
};

} // namespace wt
