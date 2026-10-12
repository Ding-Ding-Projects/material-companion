#include "broker.h"
#include "protocol.h"
#include <QLocalSocket>
#include <QDateTime>
#include <QUuid>
#include <stdexcept>
namespace companion {
static void fail(const char *code) { throw std::runtime_error(code); }
QString Broker::key(const QString &project,const QString &rid) const { return digest(QJsonObject{{"project",project},{"request",rid}}); }
void Broker::notify() { if(!consumer||notificationQueued) return; notificationQueued=true; QTimer::singleShot(0,this,[this]{ notificationQueued=false; if(consumer) {try {consumer();} catch(...) {consumer={};}} }); }
Broker::Broker(Core &owner,QObject *parent):QObject(parent),core(owner) {
 server.setSocketOptions(QLocalServer::UserAccessOption); expiryTimer.setInterval(250);
 QObject::connect(&expiryTimer,&QTimer::timeout,this,[this]{expire();});
 QObject::connect(&server,&QLocalServer::newConnection,this,[this]{
  while(server.hasPendingConnections()) {
   auto socket=server.nextPendingConnection();
   if(!pipeOwnedByCurrentUser(socket->socketDescriptor())) { socket->abort(); socket->deleteLater(); continue; }
   auto timer=new QTimer(socket); timer->setSingleShot(true); timer->start(5000);
   QObject::connect(timer,&QTimer::timeout,socket,&QLocalSocket::abort); QObject::connect(socket,&QLocalSocket::disconnected,socket,&QObject::deleteLater);
   QObject::connect(socket,&QLocalSocket::readyRead,this,[this,socket,timer]{
    auto bytes=socket->property("buffer").toByteArray()+socket->readAll(); if(bytes.size()>MaximumMessage+1) { socket->abort(); return; }
    socket->setProperty("buffer",bytes); if(!bytes.endsWith('\n')) return; timer->stop(); bytes.chop(1); QJsonObject reply;
    try { reply=dispatch(parseEnvelope(bytes)); } catch(...) { reply={{"state","rejected"},{"reason","invalid-or-unauthorized-request"}}; }
    reply["version"]=ProtocolVersion; if(canonical(reply).size()>MaximumMessage) reply={{"version",ProtocolVersion},{"state","rejected"},{"reason","response-size"}}; socket->write(canonical(reply)+'\n'); socket->disconnectFromServer();
   });
  }
 });
}
bool Broker::start() { if(server.isListening()) return true; if(!server.listen(endpoint())) return false; expiryTimer.start(); return true; }
void Broker::attachReviewConsumer(std::function<void()> callback) { consumer=std::move(callback); }
void Broker::expire() {
 bool changed=false; const auto now=QDateTime::currentSecsSinceEpoch();
 for(auto it=pending.begin();it!=pending.end();) {
  auto &entry=it.value();
  if(entry.state=="pending") {
   QString state; if(entry.expires<=now) state="expired";
   else { try { auto record=core.inspectRequest(entry.request); if(record["state"]!="unknown") state=record["state"].toString(); } catch(...) { state="invalidated"; } }
   if(!state.isEmpty()) { entry.state=state; entry.request={}; changed=true; }
  }
  if(entry.state!="pending"&&entry.expires+300<=now) { it=pending.erase(it); changed=true; } else ++it;
 }
 if(changed) notify();
}
QJsonArray Broker::pendingRequests() {
 expire(); QJsonArray rows; for(const auto &entry:pending) {
  QJsonObject row=entry.projection; row["projectId"]=entry.project; row["requestId"]=entry.requestId; row["pendingId"]=entry.id; row["digest"]=entry.digest; row["state"]=entry.state; row["expiresAt"]=double(entry.expires); rows.append(row);
 } return rows;
}
QJsonObject Broker::pendingRequest(const QString &project,const QString &rid) {
 expire(); auto it=pending.find(key(project,rid)); if(it==pending.end()||it->state!="pending") fail("pending-unavailable"); core.inspectRequest(it->request); return it->request;
}
void Broker::decline(const QString &project,const QString &rid) {
 auto it=pending.find(key(project,rid)); if(it==pending.end()||it->state!="pending") fail("pending-unavailable"); it->state="declined"; it->request={}; notify();
}
void Broker::resolve(const QString &project,const QString &rid) { pending.remove(key(project,rid)); notify(); }
QJsonObject Broker::dispatch(const QJsonObject &envelope) {
 auto validated=parseEnvelope(canonical(envelope)); auto method=validated["method"].toString(); auto request=validated["request"].toObject(); expire();
 if(method=="hello") { if(!request.isEmpty()) fail("invalid-hello"); return {{"state","ready"},{"capabilities",QJsonArray{"text.sha256"}},{"reviewTransport",consumer?"available":"unavailable"}}; }
 if(method=="grants") {
  if(request.size()!=2||!request["limit"].isDouble()||!request["offset"].isDouble()||request["limit"].toDouble()!=request["limit"].toInt(-1)||request["offset"].toDouble()!=request["offset"].toInt(-1)) fail("grant-page-bound");
  auto limit=request["limit"].toInt(-1),offset=request["offset"].toInt(-1);auto rows=core.listProjectGrants(limit,offset);
  return {{"state","grants"},{"grants",rows},{"limit",limit},{"offset",offset},{"hasMore",offset+limit<=1000000&&!core.listProjectGrants(1,offset+limit).isEmpty()}};
 }
 if(method=="submit") {
  Core::validateRequest(request); auto record=core.inspectRequest(request); if(record["state"]!="unknown") return record;
  if(!consumer) return {{"state","review-unavailable"},{"reason","native-workspace-review-consumer-unavailable"}};
  const auto project=request["projectId"].toString(),rid=request["requestId"].toString(),identity=key(project,rid),hash=digest(request); auto found=pending.find(identity);
  if(found!=pending.end()) { if(found->digest!=hash) fail("request-digest-mismatch"); return {{"state",found->state},{"requestId",rid},{"pendingId",found->id},{"digest",hash},{"expiresAt",double(found->expires)}}; }
  if(pending.size()>=128) fail("pending-capacity"); Pending entry; entry.request=request; entry.projection=request; entry.projection.remove("text"); entry.digest=hash; entry.id=QUuid::createUuid().toString(QUuid::WithoutBraces); entry.expires=QDateTime::currentSecsSinceEpoch()+120; entry.project=project; entry.requestId=rid;
  pending.insert(identity,entry); notify(); return {{"state","pending"},{"requestId",rid},{"pendingId",entry.id},{"digest",hash},{"expiresAt",double(entry.expires)}};
 }
 if(request.size()!=2||!request["projectId"].isString()||!request["requestId"].isString()||request["projectId"].toString().isEmpty()||request["requestId"].toString().isEmpty()||request["projectId"].toString().size()>2048||request["requestId"].toString().size()>2048) fail("invalid-identity");
 const auto project=request["projectId"].toString(),rid=request["requestId"].toString(); auto record=core.query(project,rid);
 if(record["state"]!="unknown") { if(method=="cancel") record=core.cancel(project,rid); return record; }
 if(!core.projectGrant(project)["enabled"].toBool()) fail("grant-stale"); auto found=pending.find(key(project,rid));
 if(found==pending.end()) return {{"state","unknown"},{"reason","no-durable-acceptance-or-current-pending-record"}};
 if(method=="cancel"&&found->state=="pending") { found->state="cancelled"; found->request={}; notify(); }
 return {{"state",found->state},{"pendingId",found->id},{"requestId",rid}};
}
}
