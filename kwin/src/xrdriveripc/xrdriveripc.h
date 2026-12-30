#pragma once
#include <QJsonObject>
#include <optional>
// Local RayNeo edition. No account or network client.
class XRDriverIPC {
public:
    static XRDriverIPC &instance();
    std::optional<QJsonObject> retrieveConfig();
    std::optional<QJsonObject> retrieveDriverState();
    bool writeConfig(const QJsonObject &);
    bool writeControlFlags(const QJsonObject &);
    bool resetDriver();
private:
    QByteArray request(const QString &method, const QJsonObject &data={});
};
