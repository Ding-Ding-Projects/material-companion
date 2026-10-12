#include "workspace.h"
#include <QStandardPaths>
#include <QDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QFile>
#include <QUrl>
#include <QUuid>
#include <QTimer>
#include <stdexcept>
Workspace::Workspace(QObject *parent, QString dataRoot):QObject(parent),m_store((dataRoot.isEmpty()?QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation):dataRoot)+"/settings.ini",QSettings::IniFormat){
 auto path=dataRoot.isEmpty()?QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation):dataRoot;
 try { if(!QDir().mkpath(path))throw std::runtime_error("store-unavailable");
 m_core=std::make_unique<companion::Core>(path+"/operations.sqlite");
 m_projects=m_store.value("projects").toList();refreshOperations();
 m_broker=std::make_unique<companion::Broker>(*m_core,this);
 m_broker->attachReviewConsumer([this]{
  try{const auto previous=pendingCount();refreshPending();refreshOperations();
   if(pendingCount()>previous&&!m_busy)notify("A browser request awaits native review. Open Operations to inspect its exact target and effects.");
   else emit changed();
  }catch(...){failure("Refresh native requests");}
 });
 m_transportReady=m_broker->start();
 if(!m_transportReady)notify("Native browser transport unavailable: another listener may own the current-user endpoint. Local tools remain available.");
 } catch(...) {m_broker.reset();m_core.reset();failure("Open local operation store");}
}
QVariantList Workspace::projects()const{return m_projects;}
QVariantList Workspace::operations()const{
 return m_operations;
}
void Workspace::refreshOperations(){
 if(!m_core)return;
 QVariantList records;
 for(int offset=0;offset<=1000000;offset+=1000){
  const auto page=m_core->listJobs(1000,offset);records.append(page.toVariantList());
  if(page.size()<1000)break;
 }
 m_operations=records;
}
void Workspace::refreshPending(){
 if(!m_broker)return;
 m_pending=m_broker->pendingRequests().toVariantList();
 if(m_fromBroker&&!m_busy&&!m_review.isEmpty()){
  bool invalid=false;
  try{invalid=m_broker->pendingRequest(m_request["projectId"].toString(),m_request["requestId"].toString())!=m_request;}catch(...){invalid=true;}
  if(invalid){m_request={};m_review.clear();m_fromBroker=false;notify("Pending request expired, withdrawn or changed. Nothing executed by this review.");}
 }
}
void Workspace::failure(QString operation){
 QString reason="native-validation-or-store-unavailable";
 const QStringList safe={"store-unavailable","store-owned","store-ownership-lost","pending-unavailable","request-fields","missing-request-field","request-field-type","grant-generation","field-bound","text-bound","unsupported-action-binding","outside-scope","project-bound","review-lifetime","grant-stale","request-digest-mismatch","request-stale","review-invalid","review-consumed","execution-digest-mismatch","execution-state","execution-grant-stale","accept-rejected","pending-request-invalid"};
 if(std::current_exception()){try{std::rethrow_exception(std::current_exception());}catch(const std::exception &e){QString code=QString::fromUtf8(e.what());if(safe.contains(code))reason=code;}catch(...){}}
 notify(operation+": "+reason+". No success is claimed; inspect durable operation history before retrying.");
}
QVariantMap Workspace::settings()const{
 return {{"language",m_store.value("language",0)},{"dark",m_store.value("dark",false)},{"reducedMotion",m_store.value("reducedMotion",true)},{"englishHumor",qBound(1,m_store.value("englishHumor",5).toInt(),5)},{"cantoneseHumor",qBound(1,m_store.value("cantoneseHumor",5).toInt(),5)},{"tab",m_store.value("tab",0)},{"vocabularyLoaded",!m_words.isEmpty()}};
}
void Workspace::notify(QString text){m_notice=text;emit changed();}
void Workspace::createProject(QString name,QString scope){
 try {if(!m_core){failure("Create project");return;}
 QUrl url(scope); name=name.trimmed();
 if(name.isEmpty()||name.size()>100||!url.isValid()||url.scheme()!="https"||url.host().isEmpty()||!url.userInfo().isEmpty()||url.hasQuery()||url.hasFragment()){notify("Enter a name and an exact HTTPS origin/path without credentials, query or fragment.");return;}
 auto id=QUuid::createUuid().toString(QUuid::WithoutBraces); m_core->enableProject(id,scope);

 m_projects.append(QVariantMap{{"id",id},{"name",name},{"scope",scope},{"generation",1},{"enabled",true}});
 m_store.setValue("projects",m_projects);notify("Project created with an explicit local grant.");
 }catch(...){failure("Create project");}
}
void Workspace::revoke(QString project){
 try {if(!m_core){failure("Revoke grant");return;}
 m_core->revoke(project); for(auto &v:m_projects){auto p=v.toMap();if(p["id"]==project){p["enabled"]=false;v=p;}}
 m_request={};m_review.clear();m_fromBroker=false;refreshPending();m_store.setValue("projects",m_projects);notify("Grant revoked. Pending review withdrawn.");
 }catch(...){failure("Revoke grant");}
}
void Workspace::prepare(QString project,QString text){
 try {if(!m_core){failure("Prepare review");return;}
 if(m_busy)return;
 m_fromBroker=false;m_review.clear();m_request={};
 if(text.toUtf8().size()>65536){notify("Text exceeds the 64 KiB limit.");return;}
 QVariantMap p;for(auto v:m_projects)if(v.toMap()["id"]==project)p=v.toMap();
 if(p.isEmpty()||!p["enabled"].toBool()){notify("Select a project with an active grant.");return;}
 m_request={{"requestId",QUuid::createUuid().toString(QUuid::WithoutBraces)},{"projectId",project},{"scope",p["scope"].toString()},{"url",p["scope"].toString()},{"adapterVersion","1"},{"actionId","text.sha256"},{"text",text},{"targetId","submitted-data"},{"targetRevision","1"},{"documentId","native-editor"},{"tabId","native-tools"},{"frameId","0"},{"grantGeneration",p["generation"].toInt()}};
 m_review=m_core->review(m_request);notify(m_review.isEmpty()?"Review rejected. Check grant and request conditions.":"Review prepared. Content stays in memory and is not stored in history.");
 }catch(...){m_request={};m_review.clear();failure("Prepare review");}
}
void Workspace::preparePending(QString projectId,QString requestId){
 if(m_busy)return;
 try{
  if(!m_broker||!m_core){failure("Review pending request");return;}
  const auto request=m_broker->pendingRequest(projectId,requestId);
  if(request.isEmpty()){notify("Pending request unavailable, expired or withdrawn.");return;}
  const auto review=m_core->review(request);
  m_request=request;m_review=review;m_fromBroker=true;
  notify("Native review prepared for the immutable browser request. No execution has occurred.");
 }catch(...){m_request={};m_review.clear();m_fromBroker=false;failure("Review pending request");}
}
void Workspace::declinePending(QString projectId,QString requestId){
 if(m_busy)return;
 try{if(!m_broker){failure("Decline pending request");return;}
  m_broker->decline(projectId,requestId);
  if(m_fromBroker&&m_request["projectId"].toString()==projectId&&m_request["requestId"].toString()==requestId){m_request={};m_review.clear();m_fromBroker=false;}
  refreshPending();notify("Pending request declined. No execution authorized.");
 }catch(...){failure("Decline pending request");}
}
QString Workspace::reviewSummary()const{
 if(m_review.isEmpty())return {};
 QStringList facts;
 const auto field=[&](QString en,QString zh,QString key){facts.append(label(en,zh)+": "+displayValue(m_request[key].toString()));};
 field("Project","專案","projectId");field("Request","請求","requestId");field("Action","操作","actionId");
 field("Scope","範圍","scope");field("Target URL","目標 URL","url");field("Adapter version","適配器版本","adapterVersion");
 field("Target identity","目標身分","targetId");field("Target revision","目標版本","targetRevision");
 field("Document","文件","documentId");field("Tab","分頁","tabId");field("Frame","框架","frameId");
 facts.append(label("Input size","輸入大小")+": "+QString::number(m_request["text"].toString().toUtf8().size())+" UTF-8 bytes");
 facts.append(label("Effects: compute SHA-256 locally. No file or page changes. Text is not persisted. Review validity is at most 120 seconds and remains bounded by pending-request expiry.","效果：在本機計算 SHA-256。不會更改檔案或網頁。不會保存文字。檢視有效期最多 120 秒，並受待處理請求到期時間限制。"));
 return facts.join('\n');
}
void Workspace::authorize(){
 if(m_busy||m_review.isEmpty())return;m_busy=true;emit changed();
 const auto request=m_request;const auto review=m_review;
 const bool fromBroker=m_fromBroker;
 QTimer::singleShot(0,this,[this,request,review,fromBroker]{
 QString acceptedId;
 try {if(!m_core)throw std::runtime_error("store-unavailable");
 if(fromBroker&&(!m_broker||m_broker->pendingRequest(request["projectId"].toString(),request["requestId"].toString())!=request))throw std::runtime_error("pending-request-invalid");
 auto accepted=m_core->accept(request,review);acceptedId=accepted["jobId"].toString();
 if(acceptedId.isEmpty())throw std::runtime_error("accept-rejected");
 const auto result=m_core->execute(request);
 m_request={};m_review.clear();m_fromBroker=false;
 if(fromBroker)m_broker->resolve(request["projectId"].toString(),request["requestId"].toString());
 refreshOperations();refreshPending();m_busy=false;
 notify("Job "+acceptedId+": "+QJsonDocument(result).toJson(QJsonDocument::Compact));
 }catch(...){m_request={};m_review.clear();m_fromBroker=false;m_busy=false;
 try{refreshOperations();refreshPending();}catch(...){}
 failure(acceptedId.isEmpty()?"Authorize operation":"Accepted job "+acceptedId+", execution outcome uncertain");}
 });
}
void Workspace::dismissReview(){if(!m_busy&&!m_review.isEmpty()){
 if(m_fromBroker){declinePending(m_request["projectId"].toString(),m_request["requestId"].toString());return;}
 m_request={};m_review.clear();notify("Pending review dismissed. Nothing executed by this review.");}}
void Workspace::setSetting(QString key,QVariant value){
 if(key=="language"||key=="tab"||key=="englishHumor"||key=="cantoneseHumor"){int n=value.toInt();bool humor=key.endsWith("Humor");if(n<(humor?1:0)||n>(key=="language"?2:key=="tab"?4:5))return;value=n;}
 else if(key=="dark"||key=="reducedMotion")value=value.toBool();else return;
 m_store.setValue(key,value);emit changed();
}
QString Workspace::label(QString en,QString zh)const{
 QString out;int language=m_store.value("language",0).toInt();out=language==1?zh:language==2?en+" / "+zh:en;
 for(auto it=m_words.cbegin();it!=m_words.cend();++it)out.replace(it.key(),it.value());return out;
}
QString Workspace::displayValue(QString value)const{
 QString visible;
 for(const auto character:value){
  if(character.category()==QChar::Other_Control||character.category()==QChar::Other_Format)visible+="\\u"+QString::number(character.unicode(),16).rightJustified(4,'0');
  else visible+=character;
 }
 auto encoded=QString::fromUtf8(QJsonDocument(QJsonArray{visible}).toJson(QJsonDocument::Compact));
 return encoded.mid(1,encoded.size()-2);
}
QString Workspace::humorCopy()const{
 const QStringList en={"Text remains local.","Text remains local. No travel itinerary needed.","Text remains local. The cloud can take a break.","Text remains local. It already has a perfectly good chair here.","Text remains local. Sending it sightseeing would only create paperwork."};
 const QStringList zh={"文字留在本機。","文字留喺本機，唔使訂車票。","文字留喺本機，雲端可以休息。","文字留喺本機，呢度已經有張好椅。","文字留喺本機，送佢去旅行只會多咗手續。"};
 return label(en[settings()["englishHumor"].toInt()-1],zh[settings()["cantoneseHumor"].toInt()-1]);
}
void Workspace::loadVocabulary(QUrl url){
 QFile f(url.toLocalFile());if(!url.isLocalFile()||!f.open(QIODevice::ReadOnly)||f.size()>262144){notify("Vocabulary file unavailable or too large.");return;}
 QJsonParseError error;auto doc=QJsonDocument::fromJson(f.readAll(),&error);auto root=doc.object();
 if(error.error!=QJsonParseError::NoError||root.size()!=2||root["version"].toInt()!=1||!root["entries"].isArray()){notify("Invalid vocabulary schema. Current wording retained.");return;}
 QHash<QString,QString> words;auto entries=root["entries"].toArray();if(entries.size()>1000){notify("Too many entries.");return;}
 for(auto v:entries){auto e=v.toObject();auto from=e["from"].toString(),to=e["to"].toString();if(e.size()!=2||from.isEmpty()||to.isEmpty()||from.size()>100||to.size()>200||words.contains(from)||from.contains(QChar::Null)||to.contains(QChar::Null)){notify("Invalid vocabulary entry. Current wording retained.");return;}words.insert(from,to);}
 m_words=words;notify("Local presentation wording loaded for this session only.");
}
void Workspace::clearVocabulary(){m_words.clear();notify("Original wording restored.");}
