#include <QtTest>
#include <QTemporaryDir>
#include <QFile>
#include <QSettings>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QEventLoop>
#include <QTimer>
#include <QUuid>
#include <QScopeGuard>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include "protocol.h"
#include "workspace.h"
static QJsonObject callBroker(QString method,QJsonObject request){
 QLocalSocket socket;socket.connectToServer(companion::endpoint());
 if(!socket.waitForConnected(2000))return {};
 QByteArray bytes;QEventLoop loop;QTimer timeout;timeout.setSingleShot(true);
 QObject::connect(&timeout,&QTimer::timeout,&loop,&QEventLoop::quit);
 QObject::connect(&socket,&QLocalSocket::readyRead,&loop,[&]{bytes+=socket.readAll();if(bytes.endsWith('\n'))loop.quit();});
 socket.write(companion::canonical({{"version",1},{"method",method},{"request",request}})+'\n');
 timeout.start(3000);loop.exec();return QJsonDocument::fromJson(bytes).object();
}
static QJsonObject browserRequest(QString project,QString request){return {{"projectId",project},{"requestId",request},{"scope","https://example.com/project"},{"url","https://example.com/project/page"},{"adapterVersion","1"},{"actionId","text.sha256"},{"text","abc"},{"targetId","submitted-data"},{"targetRevision","1"},{"documentId","browser-document"},{"tabId","browser-tab"},{"frameId","0"},{"grantGeneration",1}};}
class WorkspaceTest : public QObject {
 Q_OBJECT
private slots:
 void initTestCase(){QCoreApplication::setOrganizationName("CompanionDesktopTests");QCoreApplication::setApplicationName("WorkspaceTests");}
 void executionAndHistory(){
  QTemporaryDir root;QVERIFY(root.isValid());
  QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,root.path());
  QSettings().clear();
  {Workspace w(nullptr,root.path());w.createProject("Test","https://example.com/project");QCOMPARE(w.projects().size(),1);
   const auto id=w.projects()[0].toMap()["id"].toString();
   w.prepare(id,"abc");QVERIFY(!w.reviewSummary().isEmpty());w.authorize();QTRY_VERIFY(!w.busy());
   QCOMPARE(w.operations().size(),1);const auto record=w.operations()[0].toMap();QCOMPARE(record["state"].toString(),"succeeded");
   QVERIFY(QJsonDocument::fromVariant(record).toJson().contains("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
   const auto outcome=w.notice();w.dismissReview();QCOMPARE(w.notice(),outcome);
   w.prepare(id,"abc");w.revoke(id);const auto revoked=w.notice();w.dismissReview();QCOMPARE(w.notice(),revoked);
  }
  QVERIFY(QFile::remove(root.path()+"/settings.ini"));Workspace reopened(nullptr,root.path());QCOMPARE(reopened.operations().size(),1);
 }
 void caughtValidationAndStoreFailure(){
  QTemporaryDir root;QSettings().clear();Workspace w(nullptr,root.path());
  w.createProject("Test","https://example.com/project");const auto id=w.projects()[0].toMap()["id"].toString();
  w.prepare(id,"");QVERIFY(w.notice().contains("request-field-type"));QVERIFY(w.reviewSummary().isEmpty());QVERIFY(!w.busy());
  QFile file(root.path()+"/not-directory");QVERIFY(file.open(QIODevice::WriteOnly));file.write("x");file.close();
  Workspace unavailable(nullptr,file.fileName());QVERIFY(unavailable.notice().contains("store-unavailable"));
  unavailable.createProject("Unavailable","https://example.com/project");QVERIFY(!unavailable.notice().isEmpty());
 }
 void independentHumorAndPresentation(){
  QSettings().clear();QTemporaryDir root;Workspace w(nullptr,root.path());
  QCOMPARE(w.settings()["englishHumor"].toInt(),5);QCOMPARE(w.settings()["cantoneseHumor"].toInt(),5);
  w.setSetting("englishHumor",1);QCOMPARE(w.settings()["cantoneseHumor"].toInt(),5);QCOMPARE(w.humorCopy(),"Text remains local.");
  w.setSetting("englishHumor",0);QCOMPARE(w.settings()["englishHumor"].toInt(),1);
  w.setSetting("language",1);QCOMPARE(w.label("Clear","清除"),QString("清除"));
  QFile mapping(root.path()+"/words.json");QVERIFY(mapping.open(QIODevice::WriteOnly));mapping.write("{\"version\":1,\"entries\":[{\"from\":\"Clear\",\"to\":\"Erase\"}]}");mapping.close();
  w.setSetting("language",0);w.loadVocabulary(QUrl::fromLocalFile(mapping.fileName()));QCOMPARE(w.label("Clear","清除"),QString("Erase"));
  QVERIFY(mapping.open(QIODevice::WriteOnly|QIODevice::Truncate));mapping.write("{}");mapping.close();
  w.loadVocabulary(QUrl::fromLocalFile(mapping.fileName()));QCOMPARE(w.label("Clear","清除"),QString("Erase"));
  w.clearVocabulary();QCOMPARE(w.label("Clear","清除"),QString("Clear"));
  const auto literal=w.displayValue("<b>target</b>\n"+QString(QChar(0x202e)));QVERIFY(!literal.contains('\n'));QVERIFY(!literal.contains(QChar(0x202e)));QVERIFY(literal.contains("\\u202e"));
 }
 void pendingBrowserReviewExecutesOnlyAfterNativeAction(){
  QTemporaryDir root;Workspace w(nullptr,root.path());QVERIFY(w.transportReady());
  w.createProject("Browser test","https://example.com/project");const auto project=w.projects()[0].toMap()["id"].toString();
  const auto request=browserRequest(project,"pending-native-test");
  const auto submitted=callBroker("submit",request);QVERIFY(!submitted.isEmpty());
  QTRY_COMPARE(w.pendingRequests().size(),1);QVERIFY(w.operations().isEmpty());
  QCOMPARE(callBroker("approve",request)["state"].toString(),"rejected");QVERIFY(w.operations().isEmpty());
  auto altered=request;altered["text"]="changed";QCOMPARE(callBroker("submit",altered)["state"].toString(),"rejected");
  w.preparePending(project,"pending-native-test");QVERIFY(w.reviewSummary().contains("browser-document"));QVERIFY(w.reviewSummary().contains("https://example.com/project/page"));
  w.authorize();QTRY_VERIFY(!w.busy());QCOMPARE(w.operations().size(),1);QCOMPARE(w.operations()[0].toMap()["state"].toString(),"succeeded");QVERIFY(w.pendingRequests().isEmpty());
  const auto identity=QJsonObject{{"projectId",project},{"requestId","pending-native-test"}};
  const auto reconnect=callBroker("query",identity);QCOMPARE(reconnect["state"].toString(),"succeeded");
  const auto replay=callBroker("submit",request);QCOMPARE(replay["jobId"],reconnect["jobId"]);QVERIFY(w.pendingRequests().isEmpty());
 }
 void pendingDeclineAndRevocationDoNotExecute(){
  QTemporaryDir root;Workspace w(nullptr,root.path());QVERIFY(w.transportReady());
  w.createProject("Browser cancel","https://example.com/project");const auto project=w.projects()[0].toMap()["id"].toString();
  callBroker("submit",browserRequest(project,"decline-test"));QTRY_COMPARE(w.pendingRequests().size(),1);
  w.preparePending(project,"decline-test");w.dismissReview();QVERIFY(w.reviewSummary().isEmpty());QCOMPARE(w.pendingCount(),0);QVERIFY(w.operations().isEmpty());
  callBroker("submit",browserRequest(project,"revoke-test"));QTRY_COMPARE(w.pendingCount(),1);
  w.preparePending(project,"revoke-test");w.revoke(project);QVERIFY(w.reviewSummary().isEmpty());w.authorize();QVERIFY(w.operations().isEmpty());QCOMPARE(w.pendingCount(),0);
 }
 void browserCancellationInvalidatesOpenReview(){
  QTemporaryDir root;Workspace w(nullptr,root.path());QVERIFY(w.transportReady());
  w.createProject("Browser withdrawal","https://example.com/project");const auto project=w.projects()[0].toMap()["id"].toString();
  callBroker("submit",browserRequest(project,"withdraw-test"));QTRY_COMPARE(w.pendingCount(),1);
  w.preparePending(project,"withdraw-test");QVERIFY(!w.reviewSummary().isEmpty());
  QCOMPARE(callBroker("cancel",{{"projectId",project},{"requestId","withdraw-test"}})["state"].toString(),"cancelled");
  QTRY_VERIFY(w.reviewSummary().isEmpty());w.authorize();QVERIFY(w.operations().isEmpty());QCOMPARE(w.pendingCount(),0);
 }
 void originalPendingExpiryIsCheckedAtAuthorization(){
  QTemporaryDir root;companion::Broker *broker=nullptr;
  Workspace w(nullptr,root.path(),{},[&](companion::Core &core,QObject *parent){auto result=std::make_unique<companion::Broker>(core,parent);broker=result.get();return result;});
  QVERIFY(w.transportReady());w.createProject("Expiry test","https://example.com/project");const auto project=w.projects()[0].toMap()["id"].toString();
  callBroker("submit",browserRequest(project,"expired-held-review"));QTRY_COMPARE(w.pendingCount(),1);
  w.preparePending(project,"expired-held-review");QVERIFY(!w.reviewSummary().isEmpty());
  broker->expireForTest();w.authorize();QTRY_VERIFY(!w.busy());
  QVERIFY(w.operations().isEmpty());QVERIFY(w.reviewSummary().isEmpty());QCOMPARE(w.pendingCount(),0);
 }
 void reviewedRegistrationUsesDisposableKeysAndSeparatesApproval(){
  QTemporaryDir root;const auto prefix="Software\\MaterialCompanionTests\\"+QUuid::createUuid().toString(QUuid::WithoutBraces);
  const auto id=QString(32,'a');auto registration=std::make_unique<companion::Registration>(companion::Registration::forTest(root.path()+"/registration",prefix));auto *native=registration.get();
  Workspace w(nullptr,root.path(),std::move(registration));
  auto cleanup=qScopeGuard([&]{try{if(native->inspect()["state"]=="registered")native->unregisterHost(id,true);}catch(...){QTest::qFail("Disposable registration cleanup failed",__FILE__,__LINE__);}
#ifdef Q_OS_WIN
   RegDeleteTreeW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(prefix.utf16()));
#endif
  });
  w.prepareRegistration(id,false);QVERIFY(!w.registrationSummary().isEmpty());QVERIFY(w.registrationSummary().contains("MaterialCompanionTests"));
  QCOMPARE(native->inspect()["state"].toString(),"unregistered");w.dismissRegistrationReview();QCOMPARE(native->inspect()["state"].toString(),"unregistered");
  w.prepareRegistration(id,false);w.confirmRegistration();QTRY_VERIFY(!w.registrationBusy());QCOMPARE(w.registrationState()["state"].toString(),"registered");QVERIFY(w.operations().isEmpty());
  w.prepareRegistration(id,true);w.dismissRegistrationReview();QCOMPARE(w.registrationState()["state"].toString(),"registered");
  w.prepareRegistration(id,true);w.confirmRegistration();QTRY_VERIFY(!w.registrationBusy());QCOMPARE(w.registrationState()["state"].toString(),"unregistered");
 }
 void registrationRollbackIsReportedAfterInjectedFailure(){
  QTemporaryDir root;const auto prefix="Software\\MaterialCompanionTests\\"+QUuid::createUuid().toString(QUuid::WithoutBraces);
  auto registration=std::make_unique<companion::Registration>(companion::Registration::forTest(root.path()+"/registration",prefix));auto *native=registration.get();native->failAfterFirstMutationForTest();
  Workspace w(nullptr,root.path(),std::move(registration));
  auto cleanup=qScopeGuard([&]{
#ifdef Q_OS_WIN
   RegDeleteTreeW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(prefix.utf16()));
#endif
  });
  w.prepareRegistration(QString(32,'b'),false);QVERIFY(!w.registrationSummary().isEmpty());w.confirmRegistration();QTRY_VERIFY(!w.registrationBusy());
  QCOMPARE(w.registrationState()["state"].toString(),"unregistered");QCOMPARE(w.registrationState()["rollbackState"].toString(),"restored");QVERIFY(w.operations().isEmpty());
 }
};
QTEST_GUILESS_MAIN(WorkspaceTest)
#include "workspace_test.moc"
