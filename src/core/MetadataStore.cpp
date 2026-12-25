#include "core/MetadataStore.h"

#include "core/GitRunner.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutexLocker>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>

namespace wt {

namespace {

QString nonNull(const QString &s) {
    return s.isNull() ? QStringLiteral("") : s;
}

QString stringListToJson(const QStringList &list) {
    QJsonArray arr;
    for (const auto &s : list) {
        if (!s.trimmed().isEmpty()) {
            arr.append(s.trimmed());
        }
    }
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

QStringList jsonToStringList(const QString &json) {
    QStringList out;
    const auto doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isArray()) {
        return out;
    }
    for (const auto &v : doc.array()) {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty()) {
            out.append(s);
        }
    }
    return out;
}

} // namespace

MetadataStore::MetadataStore(const QString &dbPath)
    : m_dbPath(dbPath.isEmpty() ? defaultDbPath() : dbPath),
      m_connectionName(QStringLiteral("wt_store_") + QUuid::createUuid().toString(QUuid::Id128)) {}

MetadataStore::~MetadataStore() {
    QMutexLocker locker(&m_mutex);
    if (QSqlDatabase::contains(m_connectionName)) {
        {
            QSqlDatabase db = QSqlDatabase::database(m_connectionName, false);
            if (db.isOpen()) {
                db.close();
            }
        }
        QSqlDatabase::removeDatabase(m_connectionName);
    }
}

QString MetadataStore::defaultDbPath() {
    return QDir::homePath() + QStringLiteral("/.config/worktree-manager/data.db");
}

AppSettings MetadataStore::defaultSettings() {
    AppSettings settings;
    settings.scanRoots = {QDir::homePath() + QStringLiteral("/projects")};
    settings.worktreeBaseDir = QDir::homePath() + QStringLiteral("/worktrees");
    settings.recycleDir = QDir::homePath() + QStringLiteral("/worktrees/_recycle");
    settings.theme = QStringLiteral("light");
    settings.syncNoteToGitDescription = true;
    settings.minimizeToTrayOnClose = true;
    settings.autoOpenIdeAfterCreate = true;
    return settings;
}

bool MetadataStore::init() {
    QMutexLocker locker(&m_mutex);
    QFileInfo info(m_dbPath);
    QDir().mkpath(info.absolutePath());

    QSqlDatabase db = QSqlDatabase::contains(m_connectionName)
        ? QSqlDatabase::database(m_connectionName)
        : QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    db.setDatabaseName(m_dbPath);
    if (!db.open()) {
        return false;
    }

    QSqlQuery q(db);
    const QStringList ddlList = {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS app_settings ("
            "  key TEXT PRIMARY KEY,"
            "  value TEXT NOT NULL"
            ")"
        ),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS worktree_meta ("
            "  worktree_path TEXT PRIMARY KEY,"
            "  note TEXT NOT NULL DEFAULT '',"
            "  status TEXT NOT NULL DEFAULT 'active',"
            "  created_from TEXT NOT NULL DEFAULT '',"
            "  last_opened_at INTEGER NOT NULL DEFAULT 0,"
            "  updated_at INTEGER NOT NULL DEFAULT 0"
            ")"
        ),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS project_config ("
            "  repo_path TEXT PRIMARY KEY,"
            "  preferred_ide_id TEXT NOT NULL DEFAULT '',"
            "  sync_files TEXT NOT NULL DEFAULT '[\".env\",\".env.local\"]',"
            "  sync_mode TEXT NOT NULL DEFAULT 'copy',"
            "  note TEXT NOT NULL DEFAULT ''"
            ")"
        ),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS manual_projects ("
            "  folder_path TEXT PRIMARY KEY,"
            "  added_at INTEGER NOT NULL DEFAULT 0"
            ")"
        )
    };

    for (const auto &ddl : ddlList) {
        if (!q.exec(ddl)) {
            return false;
        }
    }

    // 平滑迁移旧版数据库：若 project_config 缺少 note 列则自动补充
    bool hasNoteCol = false;
    if (q.exec(QStringLiteral("PRAGMA table_info(project_config)"))) {
        while (q.next()) {
            if (q.value(1).toString() == QStringLiteral("note")) {
                hasNoteCol = true;
                break;
            }
        }
    }
    if (!hasNoteCol) {
        if (!q.exec(QStringLiteral("ALTER TABLE project_config ADD COLUMN note TEXT NOT NULL DEFAULT ''"))) {
            return false;
        }
    }

    // 平滑迁移旧版数据库：若 worktree_meta 缺少 created_from 列则自动补充
    bool hasCreatedFromCol = false;
    if (q.exec(QStringLiteral("PRAGMA table_info(worktree_meta)"))) {
        while (q.next()) {
            if (q.value(1).toString() == QStringLiteral("created_from")) {
                hasCreatedFromCol = true;
                break;
            }
        }
    }
    if (!hasCreatedFromCol) {
        if (!q.exec(QStringLiteral("ALTER TABLE worktree_meta ADD COLUMN created_from TEXT NOT NULL DEFAULT ''"))) {
            return false;
        }
    }

    return true;
}

AppSettings MetadataStore::loadSettings() {
    QMutexLocker locker(&m_mutex);
    AppSettings settings = defaultSettings();
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return settings;
    }

    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("SELECT key, value FROM app_settings"))) {
        return settings;
    }

    QHash<QString, QString> kv;
    while (q.next()) {
        kv.insert(q.value(0).toString(), q.value(1).toString());
    }

    if (kv.contains(QStringLiteral("scan_roots"))) {
        settings.scanRoots = jsonToStringList(kv.value(QStringLiteral("scan_roots")));
    }
    if (kv.contains(QStringLiteral("worktree_base_dir"))) {
        const QString dir = kv.value(QStringLiteral("worktree_base_dir")).trimmed();
        if (!dir.isEmpty()) {
            settings.worktreeBaseDir = dir;
        }
    }
    if (kv.contains(QStringLiteral("recycle_dir"))) {
        const QString dir = kv.value(QStringLiteral("recycle_dir")).trimmed();
        if (!dir.isEmpty()) {
            settings.recycleDir = dir;
        }
    }
    if (kv.contains(QStringLiteral("default_ide_id"))) {
        settings.defaultIdeId = kv.value(QStringLiteral("default_ide_id"));
    }
    if (kv.contains(QStringLiteral("theme"))) {
        settings.theme = kv.value(QStringLiteral("theme"));
    }
    if (kv.contains(QStringLiteral("sync_note_to_git"))) {
        settings.syncNoteToGitDescription = (kv.value(QStringLiteral("sync_note_to_git")) == QStringLiteral("1"));
    }
    if (kv.contains(QStringLiteral("minimize_to_tray"))) {
        settings.minimizeToTrayOnClose = (kv.value(QStringLiteral("minimize_to_tray")) == QStringLiteral("1"));
    }
    if (kv.contains(QStringLiteral("auto_open_ide"))) {
        settings.autoOpenIdeAfterCreate = (kv.value(QStringLiteral("auto_open_ide")) == QStringLiteral("1"));
    }
    if (kv.contains(QStringLiteral("ai_api_base_url"))) {
        settings.aiApiBaseUrl = kv.value(QStringLiteral("ai_api_base_url")).trimmed();
    }
    if (kv.contains(QStringLiteral("ai_api_key"))) {
        settings.aiApiKey = kv.value(QStringLiteral("ai_api_key")).trimmed();
    }
    if (kv.contains(QStringLiteral("ai_model"))) {
        settings.aiModel = kv.value(QStringLiteral("ai_model")).trimmed();
    }
    if (kv.contains(QStringLiteral("ai_branch_prompt"))) {
        settings.aiBranchPrompt = kv.value(QStringLiteral("ai_branch_prompt")).trimmed();
    }

    return settings;
}

bool MetadataStore::saveSettings(const AppSettings &settings) {
    QMutexLocker locker(&m_mutex);
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return false;
    }

    const QList<QPair<QString, QString>> entries = {
        {QStringLiteral("scan_roots"), stringListToJson(settings.scanRoots)},
        {QStringLiteral("worktree_base_dir"), settings.worktreeBaseDir.trimmed()},
        {QStringLiteral("recycle_dir"), settings.recycleDir.trimmed()},
        {QStringLiteral("default_ide_id"), settings.defaultIdeId},
        {QStringLiteral("theme"), settings.theme},
        {QStringLiteral("sync_note_to_git"), settings.syncNoteToGitDescription ? QStringLiteral("1") : QStringLiteral("0")},
        {QStringLiteral("minimize_to_tray"), settings.minimizeToTrayOnClose ? QStringLiteral("1") : QStringLiteral("0")},
        {QStringLiteral("auto_open_ide"), settings.autoOpenIdeAfterCreate ? QStringLiteral("1") : QStringLiteral("0")},
        {QStringLiteral("ai_api_base_url"), settings.aiApiBaseUrl.trimmed()},
        {QStringLiteral("ai_api_key"), settings.aiApiKey.trimmed()},
        {QStringLiteral("ai_model"), settings.aiModel.trimmed()},
        {QStringLiteral("ai_branch_prompt"), settings.aiBranchPrompt.trimmed()}
    };

    if (!db.transaction()) {
        return false;
    }
    bool allOk = true;
    {
        QSqlQuery q(db);
        if (!q.prepare(QStringLiteral("INSERT OR REPLACE INTO app_settings (key, value) VALUES (?, ?)"))) {
            allOk = false;
        } else {
            for (const auto &entry : entries) {
                q.bindValue(0, nonNull(entry.first));
                q.bindValue(1, nonNull(entry.second));
                if (!q.exec()) {
                    allOk = false;
                    break;
                }
            }
        }
        q.finish();
    }
    if (!allOk) {
        db.rollback();
        return false;
    }
    return db.commit();
}

WorktreeMeta MetadataStore::loadWorktreeMeta(const QString &worktreePath) {
    QMutexLocker locker(&m_mutex);
    WorktreeMeta meta;
    const QString key = GitRunner::canonicalPath(worktreePath);
    meta.worktreePath = key;

    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return meta;
    }

    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT note, status, created_from, last_opened_at FROM worktree_meta WHERE worktree_path = ?"
    ));
    q.bindValue(0, key);
    if (q.exec() && q.next()) {
        meta.note = q.value(0).toString();
        meta.status = q.value(1).toString();
        meta.createdFromBranch = q.value(2).toString();
        const qint64 ts = q.value(3).toLongLong();
        if (ts > 0) {
            meta.lastOpenedAt = QDateTime::fromSecsSinceEpoch(ts);
        }
    }
    return meta;
}

QHash<QString, WorktreeMeta> MetadataStore::loadAllWorktreeMeta() {
    QMutexLocker locker(&m_mutex);
    QHash<QString, WorktreeMeta> result;
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return result;
    }

    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("SELECT worktree_path, note, status, created_from, last_opened_at FROM worktree_meta"))) {
        return result;
    }
    while (q.next()) {
        WorktreeMeta meta;
        meta.worktreePath = q.value(0).toString();
        meta.note = q.value(1).toString();
        meta.status = q.value(2).toString();
        meta.createdFromBranch = q.value(3).toString();
        const qint64 ts = q.value(4).toLongLong();
        if (ts > 0) {
            meta.lastOpenedAt = QDateTime::fromSecsSinceEpoch(ts);
        }
        result.insert(meta.worktreePath, meta);
    }
    return result;
}

bool MetadataStore::saveWorktreeNote(const QString &worktreePath, const QString &note, const QString &status) {
    QMutexLocker locker(&m_mutex);
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return false;
    }

    const QString key = GitRunner::canonicalPath(worktreePath);
    const qint64 now = QDateTime::currentSecsSinceEpoch();

    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO worktree_meta (worktree_path, note, status, created_from, last_opened_at, updated_at) "
        "VALUES (?, ?, ?, '', 0, ?) "
        "ON CONFLICT(worktree_path) DO UPDATE SET note = excluded.note, status = excluded.status, updated_at = excluded.updated_at"
    ));
    q.bindValue(0, nonNull(key));
    q.bindValue(1, nonNull(note.trimmed()));
    q.bindValue(2, status.isEmpty() ? QStringLiteral("active") : status);
    q.bindValue(3, now);
    return q.exec();
}

bool MetadataStore::saveWorktreeCreatedFrom(const QString &worktreePath, const QString &createdFromBranch) {
    QMutexLocker locker(&m_mutex);
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return false;
    }

    const QString key = GitRunner::canonicalPath(worktreePath);
    const qint64 now = QDateTime::currentSecsSinceEpoch();

    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO worktree_meta (worktree_path, note, status, created_from, last_opened_at, updated_at) "
        "VALUES (?, '', 'active', ?, 0, ?) "
        "ON CONFLICT(worktree_path) DO UPDATE SET created_from = excluded.created_from, updated_at = excluded.updated_at"
    ));
    q.bindValue(0, nonNull(key));
    q.bindValue(1, nonNull(createdFromBranch.trimmed()));
    q.bindValue(2, now);
    return q.exec();
}

bool MetadataStore::touchWorktreeOpened(const QString &worktreePath) {
    QMutexLocker locker(&m_mutex);
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return false;
    }

    const QString key = GitRunner::canonicalPath(worktreePath);
    const qint64 now = QDateTime::currentSecsSinceEpoch();

    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO worktree_meta (worktree_path, note, status, last_opened_at, updated_at) "
        "VALUES (?, '', 'active', ?, ?) "
        "ON CONFLICT(worktree_path) DO UPDATE SET last_opened_at = excluded.last_opened_at"
    ));
    q.bindValue(0, key);
    q.bindValue(1, now);
    q.bindValue(2, now);
    return q.exec();
}

bool MetadataStore::deleteWorktreeMeta(const QString &worktreePath) {
    QMutexLocker locker(&m_mutex);
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return false;
    }

    const QString key = GitRunner::canonicalPath(worktreePath);
    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM worktree_meta WHERE worktree_path = ?"));
    q.bindValue(0, key);
    return q.exec();
}

ProjectConfig MetadataStore::loadProjectConfig(const QString &repoPath) {
    QMutexLocker locker(&m_mutex);
    ProjectConfig cfg;
    const QString key = GitRunner::canonicalPath(repoPath);
    cfg.repoPath = key;
    cfg.syncFiles = {QStringLiteral(".env"), QStringLiteral(".env.local")};
    cfg.syncMode = QStringLiteral("copy");

    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return cfg;
    }

    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT preferred_ide_id, sync_files, sync_mode, note FROM project_config WHERE repo_path = ?"
    ));
    q.bindValue(0, key);
    if (q.exec() && q.next()) {
        cfg.preferredIdeId = q.value(0).toString();
        cfg.syncFiles = jsonToStringList(q.value(1).toString());
        const QString mode = q.value(2).toString();
        cfg.syncMode = (mode == QStringLiteral("symlink")) ? QStringLiteral("symlink") : QStringLiteral("copy");
        cfg.note = q.value(3).toString();
    }
    return cfg;
}

QHash<QString, ProjectConfig> MetadataStore::loadAllProjectConfigs() {
    QMutexLocker locker(&m_mutex);
    QHash<QString, ProjectConfig> result;
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return result;
    }

    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("SELECT repo_path, preferred_ide_id, sync_files, sync_mode, note FROM project_config"))) {
        return result;
    }
    while (q.next()) {
        ProjectConfig cfg;
        cfg.repoPath = q.value(0).toString();
        cfg.preferredIdeId = q.value(1).toString();
        cfg.syncFiles = jsonToStringList(q.value(2).toString());
        cfg.syncMode = q.value(3).toString();
        cfg.note = q.value(4).toString();
        result.insert(cfg.repoPath, cfg);
    }
    return result;
}

bool MetadataStore::saveProjectConfig(const ProjectConfig &config) {
    QMutexLocker locker(&m_mutex);
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return false;
    }

    const QString key = GitRunner::canonicalPath(config.repoPath);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO project_config (repo_path, preferred_ide_id, sync_files, sync_mode, note) "
        "VALUES (?, ?, ?, ?, '') "
        "ON CONFLICT(repo_path) DO UPDATE SET "
        "  preferred_ide_id = excluded.preferred_ide_id, "
        "  sync_files = excluded.sync_files, "
        "  sync_mode = excluded.sync_mode"
    ));
    q.bindValue(0, nonNull(key));
    q.bindValue(1, nonNull(config.preferredIdeId));
    q.bindValue(2, nonNull(stringListToJson(config.syncFiles)));
    q.bindValue(3, config.syncMode == QStringLiteral("symlink") ? QStringLiteral("symlink") : QStringLiteral("copy"));
    return q.exec();
}

bool MetadataStore::saveProjectNote(const QString &repoPath, const QString &note) {
    QMutexLocker locker(&m_mutex);
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return false;
    }

    const QString key = GitRunner::canonicalPath(repoPath);
    if (key.isEmpty()) {
        return false;
    }

    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO project_config (repo_path, preferred_ide_id, sync_files, sync_mode, note) "
        "VALUES (?, '', '[\".env\",\".env.local\"]', 'copy', ?) "
        "ON CONFLICT(repo_path) DO UPDATE SET note = excluded.note"
    ));
    q.bindValue(0, nonNull(key));
    q.bindValue(1, nonNull(note.trimmed()));
    return q.exec();
}

QStringList MetadataStore::loadManualProjects() {
    QMutexLocker locker(&m_mutex);
    QStringList result;
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return result;
    }

    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("SELECT folder_path FROM manual_projects ORDER BY added_at DESC"))) {
        return result;
    }
    while (q.next()) {
        const QString p = q.value(0).toString().trimmed();
        if (!p.isEmpty()) {
            result.append(p);
        }
    }
    return result;
}

bool MetadataStore::addManualProject(const QString &folderPath) {
    QMutexLocker locker(&m_mutex);
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return false;
    }

    const QString key = GitRunner::canonicalPath(folderPath);
    if (key.isEmpty()) {
        return false;
    }

    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT OR REPLACE INTO manual_projects (folder_path, added_at) VALUES (?, ?)"
    ));
    q.bindValue(0, nonNull(key));
    q.bindValue(1, QDateTime::currentSecsSinceEpoch());
    return q.exec();
}

bool MetadataStore::removeManualProject(const QString &folderPath) {
    QMutexLocker locker(&m_mutex);
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    if (!db.isOpen()) {
        return false;
    }

    const QString key = GitRunner::canonicalPath(folderPath);
    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM manual_projects WHERE folder_path = ?"));
    q.bindValue(0, nonNull(key));
    return q.exec();
}

} // namespace wt
