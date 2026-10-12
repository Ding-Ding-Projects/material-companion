#pragma once
#include <QObject>
#include <QSettings>
#include <QVariantList>
#include <QJsonObject>
#include <QUrl>
#include <memory>
#include "core.h"
#include "broker.h"
#include "registration.h"
class Workspace final : public QObject {
 Q_OBJECT
 Q_PROPERTY(QVariantList projects READ projects NOTIFY changed)
 Q_PROPERTY(QVariantList operations READ operations NOTIFY changed)
 Q_PROPERTY(QVariantMap settings READ settings NOTIFY changed)
 Q_PROPERTY(QString notice READ notice NOTIFY changed)
 Q_PROPERTY(bool busy READ busy NOTIFY changed)
 Q_PROPERTY(QString reviewSummary READ reviewSummary NOTIFY changed)
 Q_PROPERTY(QVariantList pendingRequests READ pendingRequests NOTIFY changed)
 Q_PROPERTY(bool transportReady READ transportReady NOTIFY changed)
 Q_PROPERTY(int pendingCount READ pendingCount NOTIFY changed)
 Q_PROPERTY(QVariantMap registrationState READ registrationState NOTIFY changed)
 Q_PROPERTY(QString registrationSummary READ registrationSummary NOTIFY changed)
 Q_PROPERTY(bool registrationBusy READ registrationBusy NOTIFY changed)
public:
 using BrokerFactory=std::function<std::unique_ptr<companion::Broker>(companion::Core&,QObject*)>;
 explicit Workspace(QObject *parent=nullptr, QString dataRoot={},std::unique_ptr<companion::Registration> registration={},BrokerFactory brokerFactory={});
 QVariantList projects() const; QVariantList operations() const;
 QVariantMap settings() const; QString notice()const{return m_notice;}
 bool busy()const{return m_busy;} QString reviewSummary()const;
 QVariantList pendingRequests()const{return m_pending;}
 bool transportReady()const{return m_transportReady;}
 int pendingCount()const{int count=0;for(const auto &row:m_pending)if(row.toMap()["state"]=="pending")++count;return count;}
 QVariantMap registrationState()const{return m_registrationState.toVariantMap();}
 QString registrationSummary()const{return m_registrationSummary;}
 bool registrationBusy()const{return m_registrationBusy;}
 Q_INVOKABLE void createProject(QString name,QString scope);
 Q_INVOKABLE void revoke(QString project);
 Q_INVOKABLE void prepare(QString project,QString text);
 Q_INVOKABLE void authorize(); Q_INVOKABLE void dismissReview();
 Q_INVOKABLE void preparePending(QString projectId,QString requestId);
 Q_INVOKABLE void declinePending(QString projectId,QString requestId);
 Q_INVOKABLE void prepareRegistration(QString extensionId,bool remove);
 Q_INVOKABLE void confirmRegistration();
 Q_INVOKABLE void dismissRegistrationReview();
 Q_INVOKABLE void dismissNotice(){m_notice.clear();emit changed();}
 Q_INVOKABLE void setSetting(QString key,QVariant value);
 Q_INVOKABLE QString label(QString en,QString zh)const;
 Q_INVOKABLE QString humorCopy()const;
 Q_INVOKABLE QString displayValue(QString value)const;
 Q_INVOKABLE void loadVocabulary(QUrl url); Q_INVOKABLE void clearVocabulary();
signals: void changed();
private:
 void notify(QString text); void refreshOperations(); void refreshPending(); void failure(QString operation);
 QString verifiedHostPath()const;
 QSettings m_store;
 std::unique_ptr<companion::Core> m_core;
 std::unique_ptr<companion::Broker> m_broker;
 std::unique_ptr<companion::Registration> m_registration;
 QVariantList m_projects,m_operations,m_pending;
 QJsonObject m_request; QString m_review,m_notice; bool m_busy=false;
 QHash<QString,QString> m_words;
 bool m_fromBroker=false,m_transportReady=false;
 QJsonObject m_registrationState,m_registrationBefore;
 QString m_registrationSummary,m_registrationId,m_registrationHost;
 bool m_registrationBusy=false,m_registrationRemove=false;
};
