#pragma once

#include "model/Types.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QList>
#include <QString>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTableWidgetItem;

namespace wt {

class MetadataStore;

class BranchManagerDialog : public QDialog {
    Q_OBJECT

public:
    BranchManagerDialog(
        const QList<ProjectInfo> &repos,
        const AppSettings &settings,
        const QList<IdeInfo> &installedIdes,
        MetadataStore *store,
        const QString &preselectedRepoPath,
        QWidget *parent = nullptr
    );
    ~BranchManagerDialog() override;

    bool hasChanges() const { return m_hasChanges; }

private:
    void setupUi(const QString &preselectedRepoPath);
    const ProjectInfo *currentRepo() const;
    const LocalBranchInfo *findBranchByName(const QString &branchName) const;
    const LocalBranchInfo *selectedRowBranch() const;
    QStringList checkedBranchNames() const;

    void reloadBranchesAsync();
    void onBranchesLoaded();
    void rebuildTable();
    void updateActionStates();
    void updateSummaryLabel();
    void setBusy(bool busy, const QString &hint = {});

    void handleFetchAndPrune();
    void onFetchAndPruneFinished();
    void handleSelectSafeCandidates();
    void handleClearChecks();
    void handleDeleteBranches(const QStringList &branchNames, bool force);
    void handleRenameBranch(const LocalBranchInfo &branch);
    void handleEditDescription(const LocalBranchInfo &branch);
    void handleCreateWorktreeFromBranch(const LocalBranchInfo &branch);
    void handleTableContextMenu(const QPoint &pos);

    QList<ProjectInfo> m_repos;
    AppSettings m_settings;
    QList<IdeInfo> m_installedIdes;
    MetadataStore *m_store = nullptr;

    QList<LocalBranchInfo> m_branches;
    QList<LocalBranchInfo> m_visibleBranches;
    bool m_hasChanges = false;
    bool m_isBusy = false;
    bool m_pendingReload = false;

    QFutureWatcher<QList<LocalBranchInfo>> m_loadWatcher;
    QFutureWatcher<OperationResult> m_fetchWatcher;

    QComboBox *m_repoCombo = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QComboBox *m_filterCombo = nullptr;
    QPushButton *m_fetchPruneBtn = nullptr;
    QPushButton *m_refreshBtn = nullptr;

    QTableWidget *m_table = nullptr;

    QPushButton *m_selectSafeBtn = nullptr;
    QPushButton *m_clearSelectBtn = nullptr;
    QPushButton *m_createWtBtn = nullptr;
    QPushButton *m_renameBtn = nullptr;
    QPushButton *m_editDescBtn = nullptr;
    QPushButton *m_deleteSafeBtn = nullptr;
    QPushButton *m_deleteForceBtn = nullptr;
    QLabel *m_summaryLabel = nullptr;
};

} // namespace wt
