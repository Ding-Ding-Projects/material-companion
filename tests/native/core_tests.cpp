#include "core.h"
#include "protocol.h"
#include "broker.h"
#include "registration.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QThread>
#include <QFile>
#include <QSqlQuery>
#include <QFileInfo>
#include <QUuid>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include <cstdio>
#include <stdexcept>
static int count=0;
static void check(bool value) { ++count; if(!value) throw std::runtime_error("assertion-failed"); }
template<class F> void rejects(F f) { bool rejected=false; try { f(); } catch(...) { rejected=true; } check(rejected); }
int main(int argc,char **argv) {
 QCoreApplication app(argc,argv);
 try {
  using namespace companion;
  check(matches("https://EXAMPLE.com:443/project","https://example.com/project/docs"));
  check(!matches("https://example.com/project","https://example.com/projects"));
  check(!matches("https://example.com/project","https://example.com:444/project"));
  for(const auto &path:QStringList{"/%2fsecret","/%5csecret","/%2e%2e/secret","/%252fsecret","//secret","/%ff","/%xx","/../secret"}) rejects([&]{parseScope("https://example.com"+path);});
  rejects([]{parseScope("https://example.com./project");});
  rejects([]{parseScope("https://user@example.com/project");});
  rejects([]{parseEnvelope("{\"version\":1,\"version\":1}");});
  rejects([]{parseEnvelope("{\"method\":\"query\",\"request\":{},\"version\":2}");});
  rejects([]{parseEnvelope("{\"method\":\"approve\",\"request\":{},\"version\":1}");});
  QTemporaryDir temp; check(temp.isValid()); auto path=temp.path()+"/jobs.db";
  QJsonObject r{{"requestId","r1"},{"projectId","p1"},{"scope","https://example.com/project"},{"url","https://example.com/project/docs"},{"adapterVersion","1"},{"actionId","text.sha256"},{"text","abc"},{"targetId","submitted-data"},{"targetRevision","1"},{"documentId","d1"},{"tabId","1"},{"frameId","0"},{"grantGeneration",1}};
  QString job,oldReview;
  {
   Core core(path); core.enableProject("p1",r["scope"].toString());
   rejects([&]{core.accept(r,"page-consent");});
   auto review=core.review(r); auto accepted=core.accept(r,review); job=accepted["jobId"].toString(); check(!job.isEmpty()); check(accepted["state"]=="accepted");
   check(core.accept(r,review)["jobId"].toString()==job);
   auto changed=r; changed["text"]="other"; rejects([&]{core.accept(changed,review);});
   auto reused=r; reused["requestId"]="r2"; rejects([&]{core.accept(reused,review);});
   check(core.execute(r)["result"]=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
   rejects([&]{core.execute(r);});
   check(core.query("other","r1")["state"]=="unknown");
   r["requestId"]="r2"; auto pending=core.review(r); core.revoke("p1"); rejects([&]{core.accept(r,pending);});
   core.enableProject("p1",r["scope"].toString()); r["grantGeneration"]=3;
   auto expired=core.review(r,1); QThread::msleep(1100); rejects([&]{core.accept(r,expired);});
   auto rv=core.review(r); core.accept(r,rv); check(core.cancel("p1","r2")["state"]=="cancelled"); rejects([&]{core.execute(r);});
   r["requestId"]="r3"; auto rr=core.review(r); core.accept(r,rr);
   { QSqlQuery fixture(QSqlDatabase::database(QSqlDatabase::connectionNames().last())); check(fixture.exec("UPDATE jobs SET state='running' WHERE request='r3'")); }
   rejects([&]{Core overlapping(path);}); check(core.query("p1","r3")["state"]=="running");
   { QSqlQuery fixture(QSqlDatabase::database(QSqlDatabase::connectionNames().last())); check(fixture.exec("UPDATE jobs SET state='accepted' WHERE request='r3'")); }
   check(core.listJobs(1).size()==1); rejects([&]{core.listJobs(1001);});
   auto pendingRequest=r; pendingRequest["requestId"]="r4"; oldReview=core.review(pendingRequest);
  }
  {
   Core core(path); check(core.query("p1","r1")["jobId"].toString()==job); check(core.query("p1","r3")["state"]=="interrupted");
   check(core.query("p1","r3")["phase"]=="reviewed-input-unavailable-new-review-required");
   check(core.accept(r,"old-session")["state"]=="interrupted"); rejects([&]{core.execute(r);});
   r["requestId"]="r4"; rejects([&]{core.accept(r,oldReview);});
   auto review=core.review(r); core.accept(r,review); core.revoke("p1"); rejects([&]{core.execute(r);});
   bool retained=false; for(const auto &entry:core.listJobs()) if(entry.toObject()["requestId"]=="r4") { retained=true; check(entry.toObject()["state"]=="cancelled"); check(entry.toObject()["phase"]=="revoked-before-execution-no-effects"); } check(retained);
   // The test-only target releases its real lease. Production has no release
   // API and Windows can prevent deletion of an actively held lock file.
   core.releaseOwnershipForTest(); rejects([&]{core.listJobs();});
  }
  {
   Core core(temp.path()+"/broker.sqlite"); core.enableProject("p1","https://example.com/project"); r["grantGeneration"]=1; r["requestId"]="browser1";
   Broker broker(core);
   rejects([&]{core.enableProject("oversized",QString(2049,'a'));});
   auto page=broker.dispatch({{"version",1},{"method","grants"},{"request",QJsonObject{{"limit",1},{"offset",0}}}});check(page["state"]=="grants"&&page["grants"].toArray().size()==1);check(page["grants"].toArray()[0].toObject().size()==5);
   rejects([&]{broker.dispatch({{"version",1},{"method","grants"},{"request",QJsonObject{{"limit",33},{"offset",0}}}});});
   rejects([&]{broker.dispatch({{"version",1},{"method","grants"},{"request",QJsonObject{{"limit",1},{"offset",-1}}}});});
   check(broker.dispatch({{"version",1},{"method","hello"},{"request",QJsonObject{}}})["reviewTransport"]=="unavailable");
   check(broker.dispatch({{"version",1},{"method","submit"},{"request",r}})["state"]=="review-unavailable");
   int notifications=0; broker.attachReviewConsumer([&]{++notifications; broker.pendingRequests();});
   auto envelope=QJsonObject{{"version",1},{"method","submit"},{"request",r}}; auto first=broker.dispatch(envelope); check(first["state"]=="pending"); check(broker.dispatch(envelope)["pendingId"]==first["pendingId"]); check(core.listJobs().isEmpty());
   auto mismatch=r; mismatch["text"]="changed"; rejects([&]{broker.dispatch({{"version",1},{"method","submit"},{"request",mismatch}});});
   check(broker.pendingRequest("p1","browser1")==r); check(!broker.pendingRequests()[0].toObject().contains("text"));
   QCoreApplication::processEvents(); check(notifications==1);
   auto review=core.review(broker.pendingRequest("p1","browser1")); auto accepted=core.accept(r,review); core.execute(r); broker.resolve("p1","browser1");
   check(broker.dispatch(envelope)["jobId"]==accepted["jobId"]); check(broker.dispatch({{"version",1},{"method","query"},{"request",QJsonObject{{"projectId","p1"},{"requestId","browser1"}}}})["state"]=="succeeded");
   r["requestId"]="browser2"; broker.dispatch({{"version",1},{"method","submit"},{"request",r}}); broker.decline("p1","browser2"); rejects([&]{broker.pendingRequest("p1","browser2");});
   check(broker.dispatch({{"version",1},{"method","submit"},{"request",r}})["state"]=="declined");
   r["requestId"]="browser3"; broker.dispatch({{"version",1},{"method","submit"},{"request",r}}); broker.expireForTest(); rejects([&]{broker.pendingRequest("p1","browser3");});
   check(broker.dispatch({{"version",1},{"method","submit"},{"request",r}})["state"]=="expired");
   r["requestId"]="browser4"; broker.dispatch({{"version",1},{"method","submit"},{"request",r}}); core.revoke("p1"); rejects([&]{broker.pendingRequest("p1","browser4");});
   rejects([&]{broker.dispatch({{"version",1},{"method","approve"},{"request",r}});});
   core.enableProject("p2","https://example.com/project"); r["projectId"]="p2"; r["requestId"]="pending-only"; r["grantGeneration"]=1;
   { Broker beforeRestart(core); beforeRestart.attachReviewConsumer([]{}); check(beforeRestart.dispatch({{"version",1},{"method","submit"},{"request",r}})["state"]=="pending"); }
   Broker afterRestart(core); check(afterRestart.dispatch({{"version",1},{"method","query"},{"request",QJsonObject{{"projectId","p2"},{"requestId","pending-only"}}}})["state"]=="unknown");
   afterRestart.attachReviewConsumer([]{}); for(int i=0;i<128;++i) {r["requestId"]="capacity-"+QString::number(i); afterRestart.dispatch({{"version",1},{"method","submit"},{"request",r}});}
   r["requestId"]="capacity-overflow"; rejects([&]{afterRestart.dispatch({{"version",1},{"method","submit"},{"request",r}});}); check(afterRestart.pendingRequests().size()==128);
  }
  {
   auto prefix="Software\\MaterialCompanionTests\\"+QUuid::createUuid().toString(QUuid::WithoutBraces); auto registration=Registration::forTest(temp.path()+"/registration",prefix); auto host=QFileInfo(QCoreApplication::applicationFilePath()).absolutePath()+"/companion-host.exe";
   check(registration.inspect()["state"]=="unregistered"); rejects([&]{registration.registerHost(QString(32,'a'),host,false);}); check(!registration.lastMutationResult()["mutationStarted"].toBool()); rejects([&]{registration.registerHost("invalid",host,true);});
   registration.failAfterFirstMutationForTest(); rejects([&]{registration.registerHost(QString(32,'a'),host,true);}); check(!QFile::exists(temp.path()+"/registration/config.json")); check(registration.lastMutationResult()["rollbackState"]=="restored"); registration.failAfterFirstMutationForTest(false);
   auto registered=registration.registerHost(QString(32,'a'),host,true); check(registered["state"]=="registered"); check(registration.inspect()["state"]=="registered"); check(registration.inspect()["registryKeys"].toArray()[0].toString().startsWith(prefix));
   qputenv("MATERIAL_COMPANION_HOST_CONFIG",(temp.path()+"/registration/config.json").toUtf8()); check(installedExtensionId()==QString(32,'a'));
   rejects([&]{registration.registerHost(QString(32,'b'),host,true);}); rejects([&]{registration.unregisterHost(QString(32,'b'),true);});
   registration.failAfterFirstMutationForTest(); rejects([&]{registration.unregisterHost(QString(32,'a'),true);}); check(installedExtensionId()==QString(32,'a')); check(registration.lastMutationResult()["rollbackState"]=="restored"); registration.failAfterFirstMutationForTest(false);
   check(registration.unregisterHost(QString(32,'a'),true)["state"]=="unregistered"); rejects([&]{installedExtensionId();}); qunsetenv("MATERIAL_COMPANION_HOST_CONFIG");
#ifdef Q_OS_WIN
   check(RegDeleteTreeW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(prefix.utf16()))==ERROR_SUCCESS);
#endif
  }
  printf("PASS %d native contract assertions\n",count); return 0;
 } catch(const std::exception &e) { fprintf(stderr,"FAIL %s after %d assertions\n",e.what(),count); return 1; }
}
