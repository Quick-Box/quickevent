#include "service.h"

#include "../eventplugin.h"

#include <qf/gui/framework/dialogwidget.h>
#include <qf/gui/framework/mainwindow.h>
#include <qf/gui/dialogs/dialog.h>

#include <qf/core/assert.h>

#include <QSettings>

namespace qff = qf::gui::framework;
namespace qfd = qf::gui::dialogs;
using qf::gui::framework::getPlugin;
using Event::EventPlugin;


namespace Event::services {

QList<Service*> Service::m_services; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

Service::Service(const QString &name, QObject *parent)
	: QObject(parent)
{
	//qfDebug() << name;
	setObjectName(name);
	setStatus(Status::Stopped);
	connect(getPlugin<EventPlugin>(), &Event::EventPlugin::eventOpenChanged, this, &Service::onEventOpen, Qt::QueuedConnection);
	// direct connection, the queued onEventOpen() would see the next event already opened
	connect(getPlugin<EventPlugin>(), &Event::EventPlugin::eventOpenChanged, this, [this](bool is_open) {
		if (!is_open) {
			onEventClose();
		}
	});
}

Service::~Service()
{
	saveSettings();
}

QString Service::settingsGroup() const
{
	if (m_eventName.isEmpty()) {
		return QStringLiteral("services/%1").arg(serviceId());
	}
	return QStringLiteral("services/%1/%2").arg(m_eventName, serviceId());
}

void Service::onEventOpen()
{
	auto *event_plugin = getPlugin<EventPlugin>();
	if(event_plugin->isEventOpen()) {
		loadSettingsForEvent(event_plugin->eventDbName());
		ServiceSettings ss = settings();
		if(ss.isAutoStart()) {
			run();
		}
	}
}

void Service::onEventClose()
{
	if (isStarted()) {
		qfInfo() << "Stopping service" << serviceId() << "on event close:" << m_eventName;
		stop();
	}
}

void Service::loadSettings()
{
	qfDebug() << "loading settings for" << settingsGroup();
	m_settings.clear();
	QSettings ss;
	ss.beginGroup(settingsGroup());
	for(const QString &key : ss.childKeys()) {
		m_settings[key] = ss.value(key);
		qfDebug() << "\t" << key << "->" << m_settings.value(key);
	}
}

void Service::saveSettings()
{
	QSettings ss;
	ss.beginGroup(settingsGroup());
	for(const auto &[key, _] : m_settings.asKeyValueRange()) {
		ss.setValue(key, m_settings[key]);
	}
}

void Service::setSettings(const QVariantMap &s)
{
	//qfInfo() << __FUNCTION__ << settingsGroup() << s;
	if(!(m_settings == s)) {
		m_settings = s;
		emit settingsChanged();
	}
}

namespace {
QString stageSettingKey(const QString &key, int stage_id)
{
	return key + '.' + QString::number(stage_id);
}
}

QVariant Service::stageSetting(const QString &key, int stage_id) const
{
	return m_settings.value(stageSettingKey(key, stage_id));
}

void Service::setStageSetting(const QString &key, int stage_id, const QVariant &val)
{
	auto s = m_settings;
	s[stageSettingKey(key, stage_id)] = val;
	setSettings(s);
	saveSettings();
}

void Service::run()
{
	setStatus(Status::Running);
}

void Service::stop()
{
	setStatus(Status::Stopped);
}

void Service::setStatusMessage(const QString &message, NecroLogLevel level)
{
	if (message == m_statusMessage && level == m_statusMessageLevel) {
		return;
	}
	m_statusMessage = message;
	m_statusMessageLevel = level;
	emit statusMessageChanged(message, level);
}

void Service::loadSettingsForEvent(const QString &event_name)
{
	m_eventName = event_name;
	loadSettings();
}

void Service::setRunning(bool on)
{
	if(on && !isStarted()) {
		run();
	}
	else if(!on) {
		saveAutoStart(false);
		if (isStarted()) {
			stop();
		}
	}
}

void Service::setStatus(Status st)
{
	if(st == status())
		return;
	m_status = st;
	if (st == Status::Running) {
		saveAutoStart(true);
	}
	emit statusChanged(st);
}

void Service::saveAutoStart(bool on)
{
	ServiceSettings ss = settings();
	if (ss.isAutoStart() == on) {
		return;
	}
	ss.setAutoStart(on);
	setSettings(ss);
	saveSettings();
}

void Service::showDetail(QWidget *parent)
{
	qff::DialogWidget *cw = createDetailWidget();
	if(!cw)
		return;
	qfd::Dialog dlg(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, parent);
	dlg.setCentralWidget(cw);
	dlg.setWindowTitle(serviceId());
	dlg.exec();
}

void Service::addService(Service *service)
{
	if(service)
		m_services << service;
}

Service *Service::serviceAt(int ix)
{
	return m_services.at(ix);
}

Service *Service::serviceByName(const QString &service_name)
{
	for (int i = 0; i < serviceCount(); ++i) {
		Service *svc = serviceAt(i);
		if(svc->serviceId() == service_name) {
			return svc;
		}
	}
	return nullptr;
}

qf::gui::framework::DialogWidget *Service::createDetailWidget()
{
	return nullptr;
}

}
