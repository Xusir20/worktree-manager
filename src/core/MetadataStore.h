#pragma once

#include "model/Types.h"

#include <QHash>
#include <QMutex>
#include <QString>

namespace wt {

class MetadataStore {
public:
    explicit MetadataStore(const QString &dbPath = QString());
    ~MetadataStore();

    MetadataStore(const MetadataStore &) = delete;
    MetadataStore &operator=(const MetadataStore &) = delete;

    bool init();
    QString dbPath() const { return m_dbPath; }

    AppSettings loadSettings();
    bool saveSettings(const AppSettings &settings);

    WorktreeMeta loadWorktreeMeta(const QString &worktreePath);
    QHash<QString, WorktreeMeta> loadAllWorktreeMeta();
    bool saveWorktreeNote(const QString &worktreePath, const QString &note, const QString &status);
    bool saveWorktreeCreatedFrom(const QString &worktreePath, const QString &createdFromBranch);
    bool touchWorktreeOpened(const QString &worktreePath);
    bool deleteWorktreeMeta(const QString &worktreePath);

    ProjectConfig loadProjectConfig(const QString &repoPath);
    QHash<QString, ProjectConfig> loadAllProjectConfigs();
    bool saveProjectConfig(const ProjectConfig &config);
    bool saveProjectNote(const QString &repoPath, const QString &note);

    QStringList loadManualProjects();
    bool addManualProject(const QString &folderPath);
    bool removeManualProject(const QString &folderPath);

    static QString defaultDbPath();
    static AppSettings defaultSettings();

private:
    QString m_dbPath;
    QString m_connectionName;
    mutable QMutex m_mutex;
};

} // namespace wt
