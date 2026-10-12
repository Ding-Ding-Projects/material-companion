#include "registration.h"
#include "protocol.h"
#include <QStandardPaths>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QRegularExpression>
#include <QLockFile>
#include <stdexcept>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
namespace companion {
static constexpr auto HostName="org.material_companion.host";
static void fail(const char *code) { throw std::runtime_error(code); }
static void validId(const QString &id) { if(!QRegularExpression("^[a-p]{32}$").match(id).hasMatch()) fail("extension-id-invalid"); }
QString nativeHostConfigPath() { auto override=qEnvironmentVariable("MATERIAL_COMPANION_HOST_CONFIG"); return override.isEmpty()?QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/MaterialCompanion/native-host/config.json":override; }
static QJsonObject readJson(const QString &path) {
 QFile file(path); if(!file.open(QIODevice::ReadOnly)||file.size()>16384) fail("registration-config-unavailable"); auto bytes=file.readAll(); auto document=QJsonDocument::fromJson(bytes);
 if(!document.isObject()||canonical(document.object())!=bytes) fail("registration-config-invalid"); return document.object();
}
QString installedExtensionId() {
 auto config=readJson(nativeHostConfigPath()); if(config.size()!=4||config["schemaVersion"]!=1||config["hostName"]!=HostName||config["ownerSid"]!=currentUser()||!config["extensionId"].isString()) fail("registration-config-invalid"); auto id=config["extensionId"].toString(); validId(id); return id;
}
static void save(const QString &path,const QByteArray &bytes) { QSaveFile file(path); if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit()) fail("registration-write-failed"); }
static QString readKey(const QString &key) {
#ifdef Q_OS_WIN
 HKEY handle=nullptr; auto status=RegOpenKeyExW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(key.utf16()),0,KEY_QUERY_VALUE,&handle); if(status==ERROR_FILE_NOT_FOUND) return {}; if(status!=ERROR_SUCCESS) fail("registration-read-failed"); DWORD type=0,size=0; status=RegQueryValueExW(handle,nullptr,nullptr,&type,nullptr,&size);
 if(status==ERROR_FILE_NOT_FOUND) { RegCloseKey(handle); return {}; } if(status!=ERROR_SUCCESS||type!=REG_SZ||size>32768) {RegCloseKey(handle);fail("registration-value-invalid");}
 QByteArray data(size,0); status=RegQueryValueExW(handle,nullptr,nullptr,&type,reinterpret_cast<LPBYTE>(data.data()),&size); RegCloseKey(handle); if(status!=ERROR_SUCCESS) fail("registration-read-failed"); return QString::fromWCharArray(reinterpret_cast<const wchar_t*>(data.constData()));
#else
 Q_UNUSED(key); fail("unsupported-platform"); return {};
#endif
}
static void writeKey(const QString &key,const QString &value) {
#ifdef Q_OS_WIN
 if(value.isEmpty()) { auto status=RegDeleteKeyW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(key.utf16())); if(status!=ERROR_SUCCESS&&status!=ERROR_FILE_NOT_FOUND) fail("registration-delete-failed"); return; }
 HKEY handle=nullptr; if(RegCreateKeyExW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(key.utf16()),0,nullptr,0,KEY_SET_VALUE,nullptr,&handle,nullptr)!=ERROR_SUCCESS) fail("registration-write-failed"); auto status=RegSetValueExW(handle,nullptr,0,REG_SZ,reinterpret_cast<const BYTE*>(value.utf16()),DWORD((value.size()+1)*sizeof(wchar_t))); RegCloseKey(handle); if(status!=ERROR_SUCCESS) fail("registration-write-failed");
#else
 Q_UNUSED(key);Q_UNUSED(value);fail("unsupported-platform");
#endif
}
static bool exclusiveKey(const QString &key) {
#ifdef Q_OS_WIN
 HKEY handle=nullptr; auto status=RegOpenKeyExW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(key.utf16()),0,KEY_QUERY_VALUE,&handle); if(status==ERROR_FILE_NOT_FOUND) return false; if(status!=ERROR_SUCCESS) fail("registration-read-failed");
 DWORD subkeys=0,values=0; status=RegQueryInfoKeyW(handle,nullptr,nullptr,nullptr,&subkeys,nullptr,nullptr,&values,nullptr,nullptr,nullptr,nullptr); RegCloseKey(handle);
 if(status!=ERROR_SUCCESS||subkeys!=0||values!=1||readKey(key).isEmpty()) fail("registration-conflict"); return true;
#else
 Q_UNUSED(key);fail("unsupported-platform");return false;
#endif
}
Registration::Registration():Registration(QFileInfo(nativeHostConfigPath()).absolutePath(),"Software") {}
Registration::Registration(QString path,QString prefix):directory(std::move(path)),registryPrefix(std::move(prefix)) {}
#ifdef COMPANION_TESTING
Registration Registration::forTest(const QString &path,const QString &prefix) { if(!prefix.startsWith("Software\\MaterialCompanionTests\\")||prefix.contains("..")) fail("test-registry-boundary"); return Registration(path,prefix); }
#endif
QJsonObject Registration::inspect() const {
 const auto manifestPath=QDir(directory).absoluteFilePath("org.material_companion.host.json"),configPath=QDir(directory).absoluteFilePath("config.json");
 const QStringList keys={registryPrefix+"\\Google\\Chrome\\NativeMessagingHosts\\"+HostName,registryPrefix+"\\Microsoft\\Edge\\NativeMessagingHosts\\"+HostName};
 QJsonObject result{{"state","unregistered"},{"hostName",HostName},{"manifestPath",manifestPath},{"configPath",configPath},{"registryKeys",QJsonArray::fromStringList(keys)}};
 try {
  bool any=QFile::exists(configPath)||QFile::exists(manifestPath); for(const auto &key:keys) any=exclusiveKey(key)||any;
  if(!any) return result;
  auto config=readJson(configPath),manifest=readJson(manifestPath); auto id=config["extensionId"].toString(); validId(id);
  if(config.size()!=4||config["schemaVersion"]!=1||config["ownerSid"]!=currentUser()||config["hostName"]!=HostName||manifest["name"]!=HostName||manifest["type"]!="stdio"||manifest["allowed_origins"].toArray()!=QJsonArray{"chrome-extension://"+id+"/"}) fail("registration-conflict");
  for(const auto &key:keys) if(!exclusiveKey(key)||readKey(key)!=manifestPath) fail("registration-conflict");
  QFileInfo host(manifest["path"].toString()); if(!host.isAbsolute()||!host.isFile()||host.isSymLink()||host.fileName()!="companion-host.exe") fail("host-executable-invalid");
  result["state"]="registered"; result["extensionId"]=id; result["hostPath"]=host.absoluteFilePath();
 } catch(...) {result["state"]="conflict";result["reason"]="registration-readback-invalid";} return result;
}
QJsonObject Registration::registerHost(const QString &id,const QString &executable,bool reviewed) {
 mutationResult={{"mutationStarted",false},{"rollbackState","not-needed"}};
 if(!reviewed) fail("native-registration-review-required"); validId(id); auto info=QFileInfo(executable); if(!info.exists()||!info.isFile()||info.isSymLink()||info.fileName()!="companion-host.exe") fail("host-executable-invalid");
 if(!QDir().mkpath(directory)) fail("registration-write-failed"); QLockFile lease(QDir(directory).absoluteFilePath("registration.lock")); if(!lease.tryLock(0)) fail("registration-owned");
 auto manifestPath=QDir(directory).absoluteFilePath("org.material_companion.host.json"),configPath=QDir(directory).absoluteFilePath("config.json");
 QStringList keys={registryPrefix+"\\Google\\Chrome\\NativeMessagingHosts\\"+HostName,registryPrefix+"\\Microsoft\\Edge\\NativeMessagingHosts\\"+HostName};
 QStringList previous; for(const auto &key:keys) { exclusiveKey(key); auto value=readKey(key); if(!value.isEmpty()&&value!=manifestPath) fail("registration-conflict"); previous<<value; }
 if(QFile::exists(configPath)) { auto config=readJson(configPath); if(config["extensionId"]!=id||config["ownerSid"]!=currentUser()||config["hostName"]!=HostName) fail("registration-conflict"); }
 if(QFile::exists(manifestPath)) { if(!QFile::exists(configPath)) fail("registration-conflict"); auto manifest=readJson(manifestPath); if(manifest["name"]!=HostName||manifest["type"]!="stdio"||manifest["allowed_origins"].toArray()!=QJsonArray{"chrome-extension://"+id+"/"}) fail("registration-conflict"); }
 QByteArray oldConfig,oldManifest; for(auto pair:{std::pair<QString,QByteArray*>(configPath,&oldConfig),{manifestPath,&oldManifest}}) { QFile file(pair.first); if(file.exists()) { if(!file.open(QIODevice::ReadOnly)) fail("registration-read-failed"); *pair.second=file.readAll(); } }
 try {
  mutationResult["mutationStarted"]=true;
  save(configPath,canonical({{"schemaVersion",1},{"extensionId",id},{"ownerSid",currentUser()},{"hostName",HostName}}));
  save(manifestPath,canonical({{"name",HostName},{"description","Material Companion native messaging host"},{"path",info.absoluteFilePath()},{"type","stdio"},{"allowed_origins",QJsonArray{"chrome-extension://"+id+"/"}}}));
  for(int i=0;i<keys.size();++i) { writeKey(keys[i],manifestPath); if(readKey(keys[i])!=manifestPath) fail("registration-readback-failed");
#ifdef COMPANION_TESTING
   if(i==0&&failFirstMutation) fail("registration-test-failure");
#endif
  }
 } catch(...) { bool restored=true; for(int i=0;i<keys.size();++i) { try {auto current=readKey(keys[i]); if(current!=manifestPath&&current!=previous[i]) {restored=false;continue;} writeKey(keys[i],previous[i]); if(readKey(keys[i])!=previous[i]) restored=false;} catch(...) {restored=false;} } try {if(oldConfig.isEmpty()) {if(QFile::exists(configPath)&&!QFile::remove(configPath)) restored=false;} else save(configPath,oldConfig); if(oldManifest.isEmpty()) {if(QFile::exists(manifestPath)&&!QFile::remove(manifestPath)) restored=false;} else save(manifestPath,oldManifest);} catch(...) {restored=false;} mutationResult["rollbackState"]=restored?"restored":"incomplete"; if(!restored) fail("registration-rollback-incomplete"); throw; }
 return {{"state","registered"},{"extensionId",id},{"hostName",HostName},{"manifestPath",manifestPath}};
}
QJsonObject Registration::unregisterHost(const QString &id,bool reviewed) {
 mutationResult={{"mutationStarted",false},{"rollbackState","not-needed"}};
 if(!reviewed) fail("native-registration-review-required"); validId(id); QLockFile lease(QDir(directory).absoluteFilePath("registration.lock")); if(!lease.tryLock(0)) fail("registration-owned"); auto manifestPath=QDir(directory).absoluteFilePath("org.material_companion.host.json"),configPath=QDir(directory).absoluteFilePath("config.json"); auto config=readJson(configPath);
 if(config["extensionId"]!=id||config["ownerSid"]!=currentUser()||config["hostName"]!=HostName) fail("registration-conflict");
 QStringList keys={registryPrefix+"\\Google\\Chrome\\NativeMessagingHosts\\"+HostName,registryPrefix+"\\Microsoft\\Edge\\NativeMessagingHosts\\"+HostName};
 for(const auto &key:keys) if(!exclusiveKey(key)||readKey(key)!=manifestPath) fail("registration-conflict");
 QFile originalConfig(configPath),originalManifest(manifestPath); if(!originalConfig.open(QIODevice::ReadOnly)||!originalManifest.open(QIODevice::ReadOnly)) fail("registration-read-failed"); auto configBytes=originalConfig.readAll(),manifestBytes=originalManifest.readAll(); originalConfig.close();originalManifest.close();
 try { mutationResult["mutationStarted"]=true; for(int i=0;i<keys.size();++i) { writeKey(keys[i],{}); if(!readKey(keys[i]).isEmpty()) fail("registration-readback-failed");
#ifdef COMPANION_TESTING
   if(i==0&&failFirstMutation) fail("registration-test-failure");
#endif
  } if(!QFile::remove(manifestPath)||!QFile::remove(configPath)) fail("registration-remove-incomplete");
 } catch(...) { bool restored=true; for(const auto &key:keys) { try {auto current=readKey(key); if(!current.isEmpty()&&current!=manifestPath) {restored=false;continue;} writeKey(key,manifestPath); if(readKey(key)!=manifestPath) restored=false;} catch(...) {restored=false;} } try {save(configPath,configBytes);save(manifestPath,manifestBytes);} catch(...) {restored=false;} mutationResult["rollbackState"]=restored?"restored":"incomplete"; if(!restored) fail("registration-rollback-incomplete"); throw; }
 return {{"state","unregistered"},{"hostName",HostName}};
}
}
