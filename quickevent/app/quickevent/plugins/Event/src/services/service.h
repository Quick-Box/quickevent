#pragma once

#include <qf/core/utils.h>

#include <necrolog/necrologlevel.h>

#include <QObject>

namespace qf { namespace gui { namespace framework { class DialogWidget; }}}
namespace Event { class EventPlugin; }

namespace Event {
namespace services {

class ServiceSettings : public QVariantMap
{
	using Super = QVariantMap;

	QF_VARIANTMAP_FIELD(bool, is, set, AutoStart)

public:
	ServiceSettings(const QVariantMap &o = QVariantMap()) : Super(o) {}
};

class Service : public QObject
{
	Q_OBJECT
public:
	enum class Status { Unknown, Stopped, Running};
public:
	explicit Service(const QString &name, QObject *parent = nullptr);
	~Service() override;

	QString serviceId() const {return objectName();}
	virtual QString serviceDisplayName() const {return serviceId();}
	virtual QString serviceDescription() const {return {};}

	virtual void run();
	virtual void stop();
	void restart()
	{
		stop();
		loadSettings();
		run();
	}

	void loadSettingsForEvent(const QString &event_name);
	ServiceSettings settings() const {return ServiceSettings(m_settings);}
	void saveSettings();
	void setSettings(const QVariantMap &s);
	// Secrets (API keys, passwords) must not be stored in the event DB config table,
	// which is shared with other clients and with the QX server in Replica mode.
	// Keep them in the local per-event service settings.
	QVariant stageSetting(const QString &key, int stage_id) const;
	void setStageSetting(const QString &key, int stage_id, const QVariant &val);
	Q_SIGNAL void settingsChanged();

	void showDetail(QWidget *parent);

	Status status() const {return m_status;}
	Q_SIGNAL void statusChanged(Status new_status);

	// Start or stop the service on user request, the manual stop switches auto start off.
	virtual void setRunning(bool on);
	bool isRunning() const { return status() == Status::Running; }
	// running or starting, a service can be Stopped while it is starting (e.g. connecting to a server)
	virtual bool isStarted() const { return isRunning(); }

	QString statusMessage() const {return m_statusMessage;}
	NecroLogLevel statusMessageLevel() const {return m_statusMessageLevel;}
	void setStatusMessage(const QString &message, NecroLogLevel level = NecroLogLevel::Info);
	Q_SIGNAL void statusMessageChanged(const QString &message, NecroLogLevel level);

	static void addService(Service *service);
	static int serviceCount() {return m_services.count();}
	static Service* serviceAt(int ix);
	static Service* serviceByName(const QString &service_name);
protected:
	virtual void loadSettings();
	QString settingsGroup() const;
	virtual void onEventOpen();
	// Called synchronously when the event is closed, before another event is opened.
	// The service is bound to the closed event (settings, credentials, event DB), it is stopped.
	virtual void onEventClose();
	// Running status switches auto start on, the service is started on the next event open then.
	void setStatus(Status st);

	virtual qf::gui::framework::DialogWidget *createDetailWidget();
protected:
	QVariantMap m_settings;
private:
	void saveAutoStart(bool on);
private:
	QString m_eventName;
	Status m_status = Status::Unknown;
	QString m_statusMessage;
	NecroLogLevel m_statusMessageLevel = NecroLogLevel::Info;
	static QList<Service*> m_services;
};

}}
