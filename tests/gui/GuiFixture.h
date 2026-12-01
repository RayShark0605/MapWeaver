#pragma once

#include <mapweaver/Runtime.h>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

namespace mapweaver_test
{
/** @brief GUI集成测试通过独立夹具目录使用正式核心，不访问用户配置或生产服务器。 */
class GuiFixture
{
public:
    explicit GuiFixture(mapweaver::BudgetLimits limits = mapweaver::BudgetLimits(), const mapweaver::CoordinateOperationPolicy policy = mapweaver::CoordinateOperationPolicy::Strict)
    {
        QFile file(qEnvironmentVariable("MAPWEAVER_HTTP_FIXTURE"));
        if (!file.open(QIODevice::ReadOnly))
        {
            return;
        }
        metadata = QJsonDocument::fromJson(file.readAll()).object();
        mapweaver::RuntimeOptions options;
        options.coordinateOperationPolicy = policy;
        options.budgetLimits = std::move(limits);
        options.resourceLocations.resourceDirectory = metadata.value(QStringLiteral("resources")).toObject().value(QStringLiteral("trusted")).toString().toUtf8().toStdString();
        const auto created = mapweaver::Runtime::Create(options);
        if (!created.IsSuccess())
        {
            return;
        }
        runtime = *created.GetValue();
        const auto opened = runtime->CreateMapSession();
        if (opened.IsSuccess())
        {
            session = *opened.GetValue();
        }
    }
    ~GuiFixture()
    {
        if (runtime)
        {
            runtime->Close();
        }
    }
    QString Url(const QString& route) const
    {
        return metadata.value(QStringLiteral("urls")).toObject().value(QStringLiteral("valid")).toString() + route;
    }
    std::shared_ptr<const mapweaver::WmsSourceSnapshot> Discover(const QString& route)
    {
        if (!session)
        {
            return {};
        }
        mapweaver::WmsConnectionSpec connection;
        connection.url = Url(route).toUtf8().toStdString();
        const auto started = session->DiscoverWms(connection);
        if (!started.IsSuccess())
        {
            return {};
        }
        const auto task = *started.GetValue();
        if (!QTest::qWaitFor([&]
                             {
                                 return task->GetOutcome().IsSuccess();
                             },
                             10000))
        {
            return {};
        }
        const auto outcome = task->GetOutcome();
        const auto source = outcome.GetValue()->GetWmsSource();
        return source.IsSuccess() ? *source.GetValue() : nullptr;
    }
    static mapweaver::WmsLayerSelection Select(const std::shared_ptr<const mapweaver::WmsSourceSnapshot>& source, const std::string& crsIdentifier = "CRS:84", const std::uint64_t layerId = 2)
    {
        mapweaver::WmsLayerSelection selection;
        selection.source = source;
        selection.layerId = layerId;
        selection.format = "image/png";
        selection.crsIdentifier = crsIdentifier;
        return selection;
    }
    std::shared_ptr<const mapweaver::CrsSnapshot> Resolve(const std::string& identifier)
    {
        const auto started = session->ResolveCrs({mapweaver::CrsDialect::Authority, identifier});
        if (!started.IsSuccess())
        {
            return {};
        }
        const auto task = *started.GetValue();
        if (!QTest::qWaitFor([&]
                             {
                                 return task->GetOutcome().IsSuccess();
                             },
                             10000))
        {
            return {};
        }
        const auto crs = task->GetOutcome().GetValue()->GetCrs();
        return crs.IsSuccess() ? *crs.GetValue() : nullptr;
    }
    static QString QueryValue(const QJsonObject& request, const QString& name)
    {
        for (const auto& entry : request.value(QStringLiteral("query")).toArray())
        {
            const auto pair = entry.toArray();
            if (pair.size() == 2 && pair[0].toString() == name)
            {
                return pair[1].toString();
            }
        }
        return {};
    }
    unsigned RequestCount(const QString& route, const QString& service = {}) const
    {
        unsigned count = 0;
        for (const auto& request : Requests())
        {
            if (request.value(QStringLiteral("route")).toString() == route && (service.isEmpty() || QueryValue(request, QStringLiteral("SERVICE")).compare(service, Qt::CaseInsensitive) == 0))
            {
                count++;
            }
        }
        return count;
    }
    QList<QJsonObject> Requests() const
    {
        QFile file(metadata.value(QStringLiteral("requestLog")).toString());
        QList<QJsonObject> requests;
        if (!file.open(QIODevice::ReadOnly))
        {
            return requests;
        }
        while (!file.atEnd())
        {
            const auto document = QJsonDocument::fromJson(file.readLine());
            if (document.isObject())
            {
                requests.append(document.object());
            }
        }
        return requests;
    }
    bool Close()
    {
        if (!runtime)
        {
            return false;
        }
        const auto close = runtime->Close();
        return QTest::qWaitFor([&]
                               {
                                   return close->GetState().IsQuiescent();
                               },
                               10000);
    }

    QJsonObject metadata;
    std::shared_ptr<mapweaver::Runtime> runtime;
    std::shared_ptr<mapweaver::MapSession> session;
};
} // namespace mapweaver_test
