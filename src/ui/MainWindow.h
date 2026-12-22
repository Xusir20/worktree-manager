#pragma once

#include "model/Types.h"

#include <QDateTime>
#include <QFutureWatcher>
#include <QList>
#include <QMainWindow>
#include <QSet>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTreeWidget;
class QVBoxLayout;
class QWidget;

namespace wt {

class MetadataStore;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(MetadataStore *store, QWidget *parent = nullptr);
    ~MainWindow() override = default;

    void refreshAsync(bool silent = false);
    void openCreateWorktreeDialog();
    void openBranchManagerDialog(const QString &preselectedRepoPath = {});
    void openSettingsDialog();
    void bringToFront();
    void prepareToQuit();

    static void applyTheme(const QString &themeName);

signals:
    void projectsUpdated(
        const QList<ProjectInfo> &projects,
        const QList<IdeInfo> &installedIdes,
        const QString &fallbackIdeId
    );

public slots:
    void handleOpenInIde(const WorktreeInfo &worktree, const IdeInfo &ide);

protected:
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    enum class NavMode {
        All,
        Dirty,
        CleanCandidates,
        Project,
        Worktree
    };

    void setupUi();
    void onScanFinished();
    void rebuildSidebar();
    void rebuildCards();
    void updateTopProjectIdeBar();

    void handleNoteUpdated(const WorktreeInfo &info, const QString &newNote, const QString &newStatus);
    void handleCleanWorktree(const WorktreeInfo &info);
    void handleOpenTerminal(const WorktreeInfo &info);
    void handleRevealFinder(const WorktreeInfo &info);
    void handleOpenRecycleDir();
    void updateRecycleButtonText();
    void handleAddManualProject();
    void handleProjectListContextMenu(const QPoint &pos);
    void handleEditProjectNote(const ProjectInfo &project);
    void handleEditWorktreeNoteDialog(const WorktreeInfo &worktree);
    void handleOpenSelectedFolderInIde();
    void openProjectInIde(const ProjectInfo &project, const IdeInfo &ide);
    const IdeInfo *resolveEffectiveIde(const ProjectInfo &project) const;
    QList<ProjectInfo> collectGitRepos(QString *preselectRepoOut = nullptr) const;

    MetadataStore *m_store = nullptr;
    AppSettings m_settings;
    QList<IdeInfo> m_installedIdes;
    QList<ProjectInfo> m_projects;

    NavMode m_navMode = NavMode::All;
    QString m_selectedRepoPath;
    QString m_selectedWorktreePath;
    QSet<QString> m_expandedFolders;
    QSet<QString> m_knownWorkspaceFolders;
    bool m_isScanning = false;
    bool m_quitting = false;
    QDateTime m_lastScanTime;

    QFutureWatcher<QList<ProjectInfo>> m_scanWatcher;

    QListWidget *m_filterList = nullptr;
    QTreeWidget *m_projectTree = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QComboBox *m_statusFilterCombo = nullptr;
    QLabel *m_projectIdeLabel = nullptr;
    QComboBox *m_projectIdeCombo = nullptr;
    QPushButton *m_openFolderBtn = nullptr;
    QPushButton *m_branchManagerBtn = nullptr;
    QPushButton *m_recycleDirBtn = nullptr;
    QPushButton *m_refreshBtn = nullptr;
    QWidget *m_cardContainer = nullptr;
    QVBoxLayout *m_cardLayout = nullptr;
};

} // namespace wt
