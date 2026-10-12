#pragma once
#include "core.h"
#include <QObject>
#include <QLocalServer>
#include <QTimer>
#include <QMap>
#include <functional>
#include <QDateTime>
namespace companion {
class Broker final : public QObject {
 struct Pending { QJsonObject request,projection; QString digest,state="pending",id; qint64 expires=0; QString project,requestId; };
 Core &core; QLocalServer server; QTimer expiryTimer;
 QMap<QString,Pending> pending; std::function<void()> consumer; bool notificationQueued=false;
 QString key(const QString &project,const QString &requestId) const;
 void expire(); void notify();
public:
 explicit Broker(Core &core,QObject *parent=nullptr);
 bool start();
 void attachReviewConsumer(std::function<void()> notification);
 QJsonArray pendingRequests();
 QJsonObject pendingRequest(const QString &projectId,const QString &requestId);
 void decline(const QString &projectId,const QString &requestId);
 void resolve(const QString &projectId,const QString &requestId);
 QJsonObject dispatch(const QJsonObject &envelope);
#ifdef COMPANION_TESTING
 void expireForTest() { for(auto &entry:pending) entry.expires=QDateTime::currentSecsSinceEpoch()-1; expire(); }
#endif
};
}
