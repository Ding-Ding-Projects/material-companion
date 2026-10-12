#pragma once
#include <QString>
#include <QJsonObject>
namespace companion {
QString nativeHostConfigPath();
QString installedExtensionId();
class Registration final {
 QString directory,registryPrefix;
 QJsonObject mutationResult{{"mutationStarted",false},{"rollbackState","not-needed"}};
 Registration(QString directory,QString registryPrefix);
#ifdef COMPANION_TESTING
 bool failFirstMutation=false;
#endif
public:
 Registration();
 QJsonObject inspect() const;
 QJsonObject lastMutationResult() const { return mutationResult; }
 QJsonObject registerHost(const QString &extensionId,const QString &executable,bool reviewed);
 QJsonObject unregisterHost(const QString &extensionId,bool reviewed);
#ifdef COMPANION_TESTING
 static Registration forTest(const QString &directory,const QString &registryPrefix);
 void failAfterFirstMutationForTest(bool enabled=true) { failFirstMutation=enabled; }
#endif
};
}
