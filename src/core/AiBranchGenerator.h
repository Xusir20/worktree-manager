#pragma once

#include "model/Types.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

class QNetworkAccessManager;
class QNetworkReply;

namespace wt {

struct AiProviderPreset {
    QString id;
    QString name;
    QString baseUrl;
    QString defaultModel;
    bool requiresApiKey = true;
};

struct AiGenerateResult {
    bool ok = false;
    QStringList candidates;
    QString errorMessage;
};

struct AiModelListResult {
    bool ok = false;
    QStringList models;
    QString errorMessage;
};

struct AiTestResult {
    bool ok = false;
    QString message;
};

class AiBranchGenerator : public QObject {
    Q_OBJECT

public:
    explicit AiBranchGenerator(QObject *parent = nullptr);
    ~AiBranchGenerator() override;

    static QList<AiProviderPreset> availablePresets();
    static QString findMatchingPresetId(const QString &baseUrl);
    static bool isLocalEndpoint(const QString &baseUrl);
    static bool validateSettings(const AppSettings &settings, QString *errorOut = nullptr);
    static bool containsChinese(const QString &text);

    static QString buildChatCompletionsUrl(const QString &baseUrl);
    static QString buildModelsUrl(const QString &baseUrl);
    static QByteArray buildChatRequestBody(
        const QString &description,
        const QString &repoName,
        const QString &baseRef,
        const QString &model,
        const QString &customRule,
        int candidateCount = 3
    );

    static QString sanitizeBranchName(const QString &raw);
    static QStringList parseBranchCandidates(
        const QByteArray &responseBody,
        QString *errorOut = nullptr,
        int maxCount = 3
    );
    static QStringList parseModelsResponse(
        const QByteArray &responseBody,
        QString *errorOut = nullptr
    );
    static QString extractApiErrorMessage(
        const QByteArray &responseBody,
        const QString &fallbackError,
        int httpStatus = 0
    );

    void cancelActiveRequest();
    bool isBusy() const;

    void generateBranchCandidates(
        const AppSettings &settings,
        const QString &description,
        const QString &repoName,
        const QString &baseRef,
        std::function<void(const AiGenerateResult &)> callback
    );

    void fetchModels(
        const AppSettings &settings,
        std::function<void(const AiModelListResult &)> callback
    );

    void testConnection(
        const AppSettings &settings,
        std::function<void(const AiTestResult &)> callback
    );

private:
    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_activeReply;
};

} // namespace wt
