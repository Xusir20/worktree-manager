#include "core/AiBranchGenerator.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <algorithm>

namespace wt {

namespace {

constexpr int kGenerateTimeoutMs = 25000;
constexpr int kQuickTimeoutMs = 15000;

QString trimTrailingSlashes(QString url) {
    url = url.trimmed();
    while (url.endsWith(QLatin1Char('/'))) {
        url.chop(1);
    }
    return url;
}

QNetworkRequest buildJsonRequest(const QString &urlStr, const QString &apiKey, int timeoutMs) {
    QNetworkRequest req{QUrl(urlStr)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");
    if (!apiKey.trimmed().isEmpty()) {
        req.setRawHeader("Authorization", QByteArray("Bearer ") + apiKey.trimmed().toUtf8());
    }
    req.setTransferTimeout(timeoutMs);
    return req;
}

QString extractMessageContent(const QJsonObject &root) {
    const QJsonArray choices = root.value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty()) {
        return {};
    }
    const QJsonObject firstChoice = choices.first().toObject();
    const QJsonObject message = firstChoice.value(QStringLiteral("message")).toObject();
    const QJsonValue contentVal = message.value(QStringLiteral("content"));

    if (contentVal.isString()) {
        return contentVal.toString();
    }
    if (contentVal.isArray()) {
        QStringList parts;
        for (const QJsonValue &item : contentVal.toArray()) {
            if (item.isString()) {
                parts.append(item.toString());
            } else if (item.isObject()) {
                const QString text = item.toObject().value(QStringLiteral("text")).toString();
                if (!text.isEmpty()) {
                    parts.append(text);
                }
            }
        }
        return parts.join(QLatin1Char('\n'));
    }

    // 兼容部分旧接口返回 choices[0].text
    if (firstChoice.value(QStringLiteral("text")).isString()) {
        return firstChoice.value(QStringLiteral("text")).toString();
    }
    return {};
}

QString stripReasoningAndFences(QString text) {
    static const QRegularExpression thinkRe(
        QStringLiteral(R"(<think>[\s\S]*?</think>)"),
        QRegularExpression::CaseInsensitiveOption
    );
    text.remove(thinkRe);
    text = text.trimmed();

    static const QRegularExpression fenceRe(
        QStringLiteral(R"(^```[a-zA-Z0-9_-]*\s*\n?([\s\S]*?)\n?```$)")
    );
    const auto m = fenceRe.match(text);
    if (m.hasMatch()) {
        text = m.captured(1).trimmed();
    }
    return text;
}

void collectFromJsonArray(const QJsonArray &arr, QStringList &out, QSet<QString> &seen, int maxCount) {
    for (const QJsonValue &val : arr) {
        if (out.size() >= maxCount) {
            break;
        }
        QString raw;
        if (val.isString()) {
            raw = val.toString();
        } else if (val.isObject()) {
            const QJsonObject obj = val.toObject();
            raw = obj.value(QStringLiteral("name")).toString();
            if (raw.isEmpty()) {
                raw = obj.value(QStringLiteral("branch")).toString();
            }
        }
        const QString cleaned = AiBranchGenerator::sanitizeBranchName(raw);
        if (!cleaned.isEmpty() && !seen.contains(cleaned)) {
            seen.insert(cleaned);
            out.append(cleaned);
        }
    }
}

} // namespace

AiBranchGenerator::AiBranchGenerator(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)) {}

AiBranchGenerator::~AiBranchGenerator() {
    cancelActiveRequest();
}

QList<AiProviderPreset> AiBranchGenerator::availablePresets() {
    return {
        {
            QStringLiteral("deepseek"),
            QStringLiteral("DeepSeek"),
            QStringLiteral("https://api.deepseek.com/v1"),
            QStringLiteral("deepseek-chat"),
            true
        },
        {
            QStringLiteral("dashscope"),
            QStringLiteral("通义千问 (DashScope)"),
            QStringLiteral("https://dashscope.aliyuncs.com/compatible-mode/v1"),
            QStringLiteral("qwen-plus"),
            true
        },
        {
            QStringLiteral("openai"),
            QStringLiteral("OpenAI"),
            QStringLiteral("https://api.openai.com/v1"),
            QStringLiteral("gpt-4o-mini"),
            true
        },
        {
            QStringLiteral("siliconflow"),
            QStringLiteral("硅基流动 (SiliconFlow)"),
            QStringLiteral("https://api.siliconflow.cn/v1"),
            QStringLiteral("Qwen/Qwen2.5-7B-Instruct"),
            true
        },
        {
            QStringLiteral("zhipu"),
            QStringLiteral("智谱 BigModel"),
            QStringLiteral("https://open.bigmodel.cn/api/paas/v4"),
            QStringLiteral("glm-4-flash"),
            true
        },
        {
            QStringLiteral("ollama"),
            QStringLiteral("本地 Ollama"),
            QStringLiteral("http://localhost:11434/v1"),
            QStringLiteral("qwen2.5-coder:7b"),
            false
        },
        {
            QStringLiteral("custom"),
            QStringLiteral("自定义 OpenAI 兼容接口"),
            QString(),
            QString(),
            true
        }
    };
}

QString AiBranchGenerator::findMatchingPresetId(const QString &baseUrl) {
    const QString normalized = trimTrailingSlashes(baseUrl).toLower();
    if (normalized.isEmpty()) {
        return QStringLiteral("custom");
    }
    for (const auto &preset : availablePresets()) {
        if (preset.baseUrl.isEmpty()) {
            continue;
        }
        if (trimTrailingSlashes(preset.baseUrl).toLower() == normalized) {
            return preset.id;
        }
    }
    return QStringLiteral("custom");
}

bool AiBranchGenerator::isLocalEndpoint(const QString &baseUrl) {
    const QUrl url(baseUrl.trimmed());
    const QString host = url.host().toLower();
    return host == QStringLiteral("localhost")
        || host == QStringLiteral("127.0.0.1")
        || host == QStringLiteral("::1")
        || host == QStringLiteral("0.0.0.0")
        || host == QStringLiteral("host.docker.internal");
}

bool AiBranchGenerator::validateSettings(const AppSettings &settings, QString *errorOut) {
    const QString baseUrl = settings.aiApiBaseUrl.trimmed();
    const QString model = settings.aiModel.trimmed();
    const QString apiKey = settings.aiApiKey.trimmed();

    if (baseUrl.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("请先配置 AI 接口地址 (API Base URL)");
        return false;
    }
    const QUrl url(baseUrl);
    if (!url.isValid() || (url.scheme() != QStringLiteral("http") && url.scheme() != QStringLiteral("https")) || url.host().isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("API Base URL 格式无效，请填写以 http:// 或 https:// 开头的地址");
        return false;
    }
    if (model.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("请先配置模型名称 (Model)");
        return false;
    }
    if (!isLocalEndpoint(baseUrl) && apiKey.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("请先配置 API Key（本地地址可留空）");
        return false;
    }
    return true;
}

bool AiBranchGenerator::containsChinese(const QString &text) {
    static const QRegularExpression zhRe(QStringLiteral(R"([\x{4E00}-\x{9FFF}])"));
    return zhRe.match(text).hasMatch();
}

QString AiBranchGenerator::buildChatCompletionsUrl(const QString &baseUrl) {
    const QString cleaned = trimTrailingSlashes(baseUrl);
    if (cleaned.isEmpty()) {
        return {};
    }
    if (cleaned.endsWith(QStringLiteral("/chat/completions"), Qt::CaseInsensitive)) {
        return cleaned;
    }
    const QUrl url(cleaned);
    const QString path = url.path();
    if (path.isEmpty() || path == QStringLiteral("/")) {
        return cleaned + QStringLiteral("/v1/chat/completions");
    }
    return cleaned + QStringLiteral("/chat/completions");
}

QString AiBranchGenerator::buildModelsUrl(const QString &baseUrl) {
    QString cleaned = trimTrailingSlashes(baseUrl);
    if (cleaned.isEmpty()) {
        return {};
    }
    const QString chatSuffix = QStringLiteral("/chat/completions");
    if (cleaned.endsWith(chatSuffix, Qt::CaseInsensitive)) {
        cleaned.chop(chatSuffix.size());
        return cleaned + QStringLiteral("/models");
    }
    if (cleaned.endsWith(QStringLiteral("/models"), Qt::CaseInsensitive)) {
        return cleaned;
    }
    const QUrl url(cleaned);
    const QString path = url.path();
    if (path.isEmpty() || path == QStringLiteral("/")) {
        return cleaned + QStringLiteral("/v1/models");
    }
    return cleaned + QStringLiteral("/models");
}

QByteArray AiBranchGenerator::buildChatRequestBody(
    const QString &description,
    const QString &repoName,
    const QString &baseRef,
    const QString &model,
    const QString &customRule,
    int candidateCount
) {
    const int count = qBound(1, candidateCount, 5);

    QString systemPrompt = QStringLiteral(
        "You are a Git branch naming assistant. Given a Chinese (or bilingual) task description, "
        "generate exactly %1 distinct, idiomatic English Git branch names.\n"
        "Rules:\n"
        "1. Use lowercase ASCII only (a-z, 0-9, '-', '/'). Never output Chinese characters or spaces.\n"
        "2. Choose an appropriate Conventional Branch prefix based on intent "
        "(feat/, fix/, refactor/, perf/, docs/, test/, chore/, hotfix/).\n"
        "3. Make the %1 candidates meaningfully varied in style or conciseness "
        "(e.g. concise core name, descriptive action name, alternative wording).\n"
        "4. Keep each branch name short and readable (typically 2-5 words after the prefix, under 48 chars).\n"
        "5. Output ONLY a valid JSON array of %1 strings, e.g. [\"feat/sso-login\", \"feat/refactor-sso-auth\", \"feat/sso-token-flow\"]. "
        "Do not include markdown code fences or extra explanation."
    ).arg(count);

    if (!customRule.trimmed().isEmpty()) {
        systemPrompt += QStringLiteral("\nAdditional user naming rules (must be followed with highest priority):\n")
            + customRule.trimmed();
    }

    QString userPrompt = QStringLiteral("任务描述: %1").arg(description.trimmed());
    if (!repoName.trimmed().isEmpty()) {
        userPrompt += QStringLiteral("\n仓库名: %1").arg(repoName.trimmed());
    }
    if (!baseRef.trimmed().isEmpty()) {
        userPrompt += QStringLiteral("\n基准分支: %1").arg(baseRef.trimmed());
    }

    QJsonArray messages;
    messages.append(QJsonObject{
        {QStringLiteral("role"), QStringLiteral("system")},
        {QStringLiteral("content"), systemPrompt}
    });
    messages.append(QJsonObject{
        {QStringLiteral("role"), QStringLiteral("user")},
        {QStringLiteral("content"), userPrompt}
    });

    QJsonObject payload;
    payload.insert(QStringLiteral("model"), model.trimmed());
    payload.insert(QStringLiteral("messages"), messages);
    payload.insert(QStringLiteral("temperature"), 0.45);
    payload.insert(QStringLiteral("stream"), false);

    return QJsonDocument(payload).toJson(QJsonDocument::Compact);
}

QString AiBranchGenerator::sanitizeBranchName(const QString &raw) {
    QString s = raw.trimmed();
    if (s.isEmpty()) {
        return {};
    }

    // 去除常见列表编号、项目符号、引号和反引号
    static const QRegularExpression leadingMarkerRe(QStringLiteral(R"(^\s*(?:\d+[\.\)、]\s*|[-*•]\s*))"));
    s.remove(leadingMarkerRe);
    s = s.trimmed();

    while (!s.isEmpty() && (s.startsWith(QLatin1Char('`')) || s.startsWith(QLatin1Char('"')) || s.startsWith(QLatin1Char('\'')))) {
        s.remove(0, 1);
    }
    while (!s.isEmpty() && (s.endsWith(QLatin1Char('`')) || s.endsWith(QLatin1Char('"')) || s.endsWith(QLatin1Char('\'')) || s.endsWith(QLatin1Char(',')))) {
        s.chop(1);
    }
    s = s.trimmed();

    // 若后面跟了中文或括号说明，截断到第一个空白
    static const QRegularExpression trailingCommentRe(QStringLiteral(R"(\s+[\(\[（【—\-].*$)"));
    s.remove(trailingCommentRe);
    s = s.trimmed().toLower();

    // 将空白替换为连字符
    static const QRegularExpression wsRe(QStringLiteral(R"(\s+)"));
    s.replace(wsRe, QStringLiteral("-"));

    // 去除 Git 分支名不安全字符，仅保留小写字母、数字、/、-、_、.
    static const QRegularExpression illegalRe(QStringLiteral(R"([^a-z0-9/_\.\-])"));
    s.remove(illegalRe);

    // 清理非法组合
    s.replace(QStringLiteral(".."), QStringLiteral("-"));
    s.replace(QStringLiteral("@{"), QStringLiteral("-"));

    static const QRegularExpression multiDashRe(QStringLiteral(R"(-{2,})"));
    s.replace(multiDashRe, QStringLiteral("-"));

    // 逐段清洗斜杠分隔的段
    const QStringList rawSegments = s.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QStringList cleanSegments;
    for (QString seg : rawSegments) {
        while (seg.endsWith(QStringLiteral(".lock"))) {
            seg.chop(5);
        }
        while (!seg.isEmpty() && (seg.startsWith(QLatin1Char('-')) || seg.startsWith(QLatin1Char('.')) || seg.startsWith(QLatin1Char('_')))) {
            seg.remove(0, 1);
        }
        while (!seg.isEmpty() && (seg.endsWith(QLatin1Char('-')) || seg.endsWith(QLatin1Char('.')) || seg.endsWith(QLatin1Char('_')))) {
            seg.chop(1);
        }
        if (!seg.isEmpty()) {
            cleanSegments.append(seg);
        }
    }

    QString result = cleanSegments.join(QLatin1Char('/'));
    if (result.size() > 64) {
        result = result.left(64);
        while (!result.isEmpty() && (result.endsWith(QLatin1Char('-')) || result.endsWith(QLatin1Char('/')) || result.endsWith(QLatin1Char('.')))) {
            result.chop(1);
        }
    }

    static const QRegularExpression hasAlphaRe(QStringLiteral("[a-z]"));
    if (result.isEmpty() || !hasAlphaRe.match(result).hasMatch()) {
        return {};
    }
    return result;
}

QStringList AiBranchGenerator::parseBranchCandidates(
    const QByteArray &responseBody,
    QString *errorOut,
    int maxCount
) {
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(responseBody, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errorOut) *errorOut = QStringLiteral("AI 响应不是有效的 JSON 格式");
        return {};
    }

    const QJsonObject root = doc.object();
    if (root.contains(QStringLiteral("error")) && !root.value(QStringLiteral("error")).isNull()) {
        if (errorOut) {
            *errorOut = extractApiErrorMessage(responseBody, QStringLiteral("接口返回错误"));
        }
        return {};
    }

    const QString rawContent = extractMessageContent(root);
    const QString content = stripReasoningAndFences(rawContent);
    if (content.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("AI 返回内容为空");
        return {};
    }

    QStringList out;
    QSet<QString> seen;

    auto tryParseJsonContent = [&](const QString &candidateJson) {
        QJsonParseError innerErr;
        const QJsonDocument innerDoc = QJsonDocument::fromJson(candidateJson.toUtf8(), &innerErr);
        if (innerErr.error != QJsonParseError::NoError) {
            return;
        }
        if (innerDoc.isArray()) {
            collectFromJsonArray(innerDoc.array(), out, seen, maxCount);
        } else if (innerDoc.isObject()) {
            const QJsonObject obj = innerDoc.object();
            for (const QString &key : {QStringLiteral("branches"), QStringLiteral("candidates"), QStringLiteral("names"), QStringLiteral("items")}) {
                if (obj.value(key).isArray()) {
                    collectFromJsonArray(obj.value(key).toArray(), out, seen, maxCount);
                    if (!out.isEmpty()) {
                        return;
                    }
                }
            }
        }
    };

    // 1. 优先直接按 JSON 解析
    tryParseJsonContent(content);

    // 2. 若文本前后夹带说明文字，尝试截取其中的 JSON 数组片段
    if (out.isEmpty()) {
        const int lb = content.indexOf(QLatin1Char('['));
        const int rb = content.lastIndexOf(QLatin1Char(']'));
        if (lb >= 0 && rb > lb) {
            tryParseJsonContent(content.mid(lb, rb - lb + 1));
        }
    }

    // 3. 回退按行或逗号提取
    if (out.isEmpty()) {
        QStringList lines = content.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        if (lines.size() == 1 && lines.first().contains(QLatin1Char(','))) {
            lines = lines.first().split(QLatin1Char(','), Qt::SkipEmptyParts);
        }
        for (const QString &line : lines) {
            if (out.size() >= maxCount) {
                break;
            }
            const QString cleaned = sanitizeBranchName(line);
            if (!cleaned.isEmpty() && !seen.contains(cleaned)) {
                seen.insert(cleaned);
                out.append(cleaned);
            }
        }
    }

    if (out.isEmpty() && errorOut) {
        *errorOut = QStringLiteral("未能从 AI 回复中解析出合法的英文分支名");
    }
    return out;
}

QStringList AiBranchGenerator::parseModelsResponse(
    const QByteArray &responseBody,
    QString *errorOut
) {
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(responseBody, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errorOut) *errorOut = QStringLiteral("模型列表响应不是有效的 JSON 格式");
        return {};
    }

    const QJsonObject root = doc.object();
    if (root.contains(QStringLiteral("error")) && !root.value(QStringLiteral("error")).isNull()) {
        if (errorOut) {
            *errorOut = extractApiErrorMessage(responseBody, QStringLiteral("获取模型列表失败"));
        }
        return {};
    }

    QJsonArray list = root.value(QStringLiteral("data")).toArray();
    if (list.isEmpty() && root.value(QStringLiteral("models")).isArray()) {
        list = root.value(QStringLiteral("models")).toArray();
    }

    QStringList models;
    QSet<QString> seen;
    for (const QJsonValue &v : list) {
        QString id;
        if (v.isString()) {
            id = v.toString().trimmed();
        } else if (v.isObject()) {
            const QJsonObject obj = v.toObject();
            id = obj.value(QStringLiteral("id")).toString().trimmed();
            if (id.isEmpty()) {
                id = obj.value(QStringLiteral("name")).toString().trimmed();
            }
        }
        if (!id.isEmpty() && !seen.contains(id)) {
            seen.insert(id);
            models.append(id);
        }
    }

    std::sort(models.begin(), models.end(), [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });

    if (models.isEmpty() && errorOut) {
        *errorOut = QStringLiteral("接口未返回可用模型列表，可手动输入模型名称");
    }
    return models;
}

QString AiBranchGenerator::extractApiErrorMessage(
    const QByteArray &responseBody,
    const QString &fallbackError,
    int httpStatus
) {
    QString detail;
    const QJsonDocument doc = QJsonDocument::fromJson(responseBody);
    if (doc.isObject()) {
        const QJsonObject root = doc.object();
        const QJsonValue errVal = root.value(QStringLiteral("error"));
        if (errVal.isObject()) {
            detail = errVal.toObject().value(QStringLiteral("message")).toString().trimmed();
        } else if (errVal.isString()) {
            detail = errVal.toString().trimmed();
        }
        if (detail.isEmpty()) {
            detail = root.value(QStringLiteral("message")).toString().trimmed();
        }
    }

    if (detail.isEmpty()) {
        detail = fallbackError.trimmed();
    }
    if (detail.isEmpty()) {
        detail = QStringLiteral("请求失败");
    }
    if (httpStatus >= 400) {
        return QStringLiteral("HTTP %1: %2").arg(httpStatus).arg(detail);
    }
    return detail;
}

void AiBranchGenerator::cancelActiveRequest() {
    if (!m_activeReply) {
        return;
    }
    QNetworkReply *reply = m_activeReply.data();
    m_activeReply.clear();
    reply->disconnect(this);
    if (reply->isRunning()) {
        reply->abort();
    }
    reply->deleteLater();
}

bool AiBranchGenerator::isBusy() const {
    return m_activeReply && m_activeReply->isRunning();
}

void AiBranchGenerator::generateBranchCandidates(
    const AppSettings &settings,
    const QString &description,
    const QString &repoName,
    const QString &baseRef,
    std::function<void(const AiGenerateResult &)> callback
) {
    QString validationErr;
    if (!validateSettings(settings, &validationErr)) {
        if (callback) {
            callback({false, {}, validationErr});
        }
        return;
    }
    if (description.trimmed().isEmpty()) {
        if (callback) {
            callback({false, {}, QStringLiteral("请先输入中文需求描述")});
        }
        return;
    }

    cancelActiveRequest();

    const QString endpoint = buildChatCompletionsUrl(settings.aiApiBaseUrl);
    const QByteArray payload = buildChatRequestBody(
        description,
        repoName,
        baseRef,
        settings.aiModel,
        settings.aiBranchPrompt,
        3
    );

    QNetworkRequest req = buildJsonRequest(endpoint, settings.aiApiKey, kGenerateTimeoutMs);
    QNetworkReply *reply = m_nam->post(req, payload);
    m_activeReply = reply;

    QPointer<AiBranchGenerator> guard(this);
    connect(reply, &QNetworkReply::finished, this, [guard, reply, callback = std::move(callback)]() {
        if (!guard) {
            reply->deleteLater();
            return;
        }
        if (guard->m_activeReply == reply) {
            guard->m_activeReply.clear();
        }

        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto netErr = reply->error();
        const QString netErrStr = reply->errorString();
        const QByteArray body = reply->readAll();
        reply->deleteLater();

        if (netErr == QNetworkReply::OperationCanceledError) {
            return;
        }

        AiGenerateResult res;
        if (netErr != QNetworkReply::NoError || httpStatus >= 400) {
            res.ok = false;
            res.errorMessage = extractApiErrorMessage(body, netErrStr, httpStatus);
        } else {
            QString parseErr;
            res.candidates = parseBranchCandidates(body, &parseErr, 3);
            res.ok = !res.candidates.isEmpty();
            if (!res.ok) {
                res.errorMessage = parseErr;
            }
        }

        if (callback) {
            callback(res);
        }
    });
}

void AiBranchGenerator::fetchModels(
    const AppSettings &settings,
    std::function<void(const AiModelListResult &)> callback
) {
    const QString baseUrl = settings.aiApiBaseUrl.trimmed();
    const QUrl url(baseUrl);
    if (baseUrl.isEmpty() || !url.isValid()
        || (url.scheme() != QStringLiteral("http") && url.scheme() != QStringLiteral("https"))
        || url.host().isEmpty()) {
        if (callback) {
            callback({false, {}, QStringLiteral("请先填写有效的 API Base URL")});
        }
        return;
    }
    if (!isLocalEndpoint(baseUrl) && settings.aiApiKey.trimmed().isEmpty()) {
        if (callback) {
            callback({false, {}, QStringLiteral("请先填写 API Key 再拉取模型列表")});
        }
        return;
    }

    cancelActiveRequest();

    const QString endpoint = buildModelsUrl(baseUrl);
    QNetworkRequest req = buildJsonRequest(endpoint, settings.aiApiKey, kQuickTimeoutMs);
    QNetworkReply *reply = m_nam->get(req);
    m_activeReply = reply;

    QPointer<AiBranchGenerator> guard(this);
    connect(reply, &QNetworkReply::finished, this, [guard, reply, callback = std::move(callback)]() {
        if (!guard) {
            reply->deleteLater();
            return;
        }
        if (guard->m_activeReply == reply) {
            guard->m_activeReply.clear();
        }

        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto netErr = reply->error();
        const QString netErrStr = reply->errorString();
        const QByteArray body = reply->readAll();
        reply->deleteLater();

        if (netErr == QNetworkReply::OperationCanceledError) {
            return;
        }

        AiModelListResult res;
        if (netErr != QNetworkReply::NoError || httpStatus >= 400) {
            res.ok = false;
            res.errorMessage = extractApiErrorMessage(body, netErrStr, httpStatus);
        } else {
            QString parseErr;
            res.models = parseModelsResponse(body, &parseErr);
            res.ok = !res.models.isEmpty();
            if (!res.ok) {
                res.errorMessage = parseErr;
            }
        }

        if (callback) {
            callback(res);
        }
    });
}

void AiBranchGenerator::testConnection(
    const AppSettings &settings,
    std::function<void(const AiTestResult &)> callback
) {
    QString validationErr;
    if (!validateSettings(settings, &validationErr)) {
        if (callback) {
            callback({false, validationErr});
        }
        return;
    }

    generateBranchCandidates(
        settings,
        QStringLiteral("修复用户登录超时问题"),
        QString(),
        QString(),
        [callback = std::move(callback)](const AiGenerateResult &genRes) {
            if (!callback) {
                return;
            }
            if (genRes.ok) {
                callback({
                    true,
                    QStringLiteral("连接成功，示例生成: %1").arg(genRes.candidates.join(QStringLiteral(" / ")))
                });
            } else {
                callback({false, genRes.errorMessage});
            }
        }
    );
}

} // namespace wt
