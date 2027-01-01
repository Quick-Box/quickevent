#include "qxeventservice.h"
#include "qxeventservicewidget.h"
#include "nodes.h"
#include "sqlapinode.h"
#include "qxchangesfeed.h"

#include "../../eventplugin.h"

#include <qf/gui/framework/mainwindow.h>
#include <qf/core/log.h>
#include <qf/core/sql/connection.h>

#include <shv/iotqt/rpc/deviceconnection.h>
#include <shv/iotqt/node/shvnodetree.h>
#include <shv/iotqt/rpc/rpccall.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTextStream>

using namespace shv::chainpack;
using namespace shv::iotqt::rpc;
using namespace shv::iotqt::node;

using namespace qf::core;
using namespace qf::gui;
using namespace qf::gui::dialogs;
using namespace qf::core::sql;

namespace Event::services::qx {

namespace {
constexpr auto SIG_EVENT_DB_MODE_CHANGED = "eventDbModeChng";
// emitted on eventctl with the changed event record, must match qxeventd state::SIG_EVENT_RECORD_CHNG
constexpr auto SIG_EVENT_RECORD_CHANGED = "eventRecordChng";
}

//===============================================
// QxEventServiceSettings
//===============================================

// QX_QE_PASSWORD is provided by the build system (CMake option, set from a CI secret)
#ifndef QX_QE_PASSWORD
#define QX_QE_PASSWORD ""
#endif

QString QxEventServiceSettings::defaultBrokerUrl(bool is_local_host)
{
	if (is_local_host) {
		return QStringLiteral("tcp://localhost:3755?user=qe&password=test");
	}
	return QStringLiteral("tcp://qxqx.org:3755?user=qe&password=%1").arg(QStringLiteral(QX_QE_PASSWORD));
}


//===============================================
// QxClientService
//===============================================
QxEventService::QxEventService(QObject *parent)
	: Super(QxEventService::serviceId(), parent)
	, m_rootNode(new shv::iotqt::node::ShvRootNode(this))
{
	new DotAppNode(m_rootNode);
	m_sqlApiNode = new SqlApiNode(m_rootNode);
	m_qxChangesFeed = new QxChangesFeed(this);

	connect(m_rootNode, &shv::iotqt::node::ShvNode::sendRpcMessage, this, &QxEventService::sendRpcMessage);
}

QString QxEventService::serviceDescription() const
{
	return tr("Electronic late entries.\nhttps://qxqx.org");
}

QString QxEventService::serviceDisplayName() const
{
	return tr("QX Event");
}

QString QxEventService::serviceId()
{
	return QStringLiteral("qx");
}

void QxEventService::run() {
	using namespace shv::iotqt::rpc;

	auto ss = qxSettings();

	delete m_rpcConnection;
	m_rpcConnection = nullptr;
	resetEventState();

	auto api_token = apiToken();
	if (api_token.isEmpty()) {
		setStatus(Status::Stopped);
		setStatusMessage(tr("API token is not set."), NecroLogLevel::Error);
		return;
	}
	setStatusMessage(tr("Connecting to broker"));

	m_rpcConnection = new DeviceConnection("QuickEvent", this);
	m_rpcConnection->setShvApiVersion(shv::chainpack::IRpcConnection::ShvApiVersion::V3);
	m_rpcConnection->setConnectionString(ss.shvBrokerUrl());
	{
		RpcValue::Map opts;
		RpcValue::Map device;
		device["deviceId"] = api_token.toStdString();
		opts["device"] = device;
		m_rpcConnection->setConnectionOptions(opts);
	}

	connect(m_rpcConnection, &ClientConnection::brokerConnectedChanged, this, &QxEventService::onBrokerConnectedChanged);
	connect(m_rpcConnection, &ClientConnection::socketError, this, &QxEventService::onBrokerSocketError);
	connect(m_rpcConnection, &ClientConnection::brokerLoginError, this, &QxEventService::onBrokerLoginError);
	connect(m_rpcConnection, &ClientConnection::rpcMessageReceived, this, &QxEventService::onRpcMessageReceived);

	// connect(::qx::SqlApi::instance(), &::qx::SqlApi::recchng, this, &QxEventService::sendRecchgShvSignal);
	qfInfo() << "connectiog to broker:" << ss.shvBrokerUrl();
	m_rpcConnection->open();
}

void QxEventService::stop()
{
	delete m_rpcConnection;
	m_rpcConnection = nullptr;
	resetEventState();
	Super::stop();
	setStatusMessage({});
}

qf::gui::framework::DialogWidget *QxEventService::createDetailWidget()
{
	auto *w = new QxEventServiceWidget();
	return w;
}

void QxEventService::loadSettings()
{
	Super::loadSettings();
	auto ss = qxSettings();
	if (ss.shvBrokerUrl().isEmpty()) {
		ss.setShvBrokerUrl("tcp://localhost?user=test&password=test");
	}
	m_settings = ss;
}

void QxEventService::setRecChngSignalsPostponed(bool is_postponed)
{
	m_sqlApiNode->setRecChngSignalsPostponed(is_postponed);
}

int QxEventService::eventId() const
{
	// if (m_eventId == 0) {
	// 	throw qf::core::Exception(tr("Event ID is not loaded, service is not probably running."));
	// }
	return m_eventId;
}

int QxEventService::currentConnectionId()
{
	return qf::core::sql::Connection::forName().connectionId();
}

QString QxEventService::eventctlShvPath()
{
	QString ret = "qx/qxeventd/eventctl";
	return ret;
}

QString QxEventService::eventApiShvPath(int event_id)
{
	return QxEventService::eventctlShvPath() + "/" + QString::number(event_id);
}

QString QxEventService::eventApiShvPath() const
{
	return QxEventService::eventApiShvPath(m_eventId);
}

void QxEventService::onBrokerConnectedChanged(bool is_connected)
{
	if(is_connected) {
		// the event is identified by the API token in the request meta-data
		auto *rpc_call = createEventApiRpcCall(eventctlShvPath(), "openEventApiToken", {});
		connect(rpc_call, &shv::iotqt::rpc::RpcCall::maybeResult, this, [this](const ::shv::chainpack::RpcValue &result, const shv::chainpack::RpcError &error) {
			if (error.isValid()) {
				resetEventState();
				setStatus(Status::Stopped);
				setStatusMessage(tr("Open event error: %1").arg(error.toString()), NecroLogLevel::Error);
			}
			else {
				const auto &info = result.asMap();
				m_eventId = info.value("event_id").toInt();
				setStatus(Status::Running);
				setStatusMessage(tr("Event ID: %1").arg(m_eventId));
				subscribeChanges();
				auto *rpc_call2 = shv::iotqt::rpc::RpcCall::create(m_rpcConnection)
						->setShvPath(eventApiShvPath())
						->setMethod("eventDbMode");
				connect(rpc_call2, &shv::iotqt::rpc::RpcCall::maybeResult, this, [this](const ::shv::chainpack::RpcValue &result, const shv::chainpack::RpcError &error) {
					if (error.isValid()) {
						setStatusMessage(tr("Event ID: %1, event DB mode error: %2").arg(m_eventId).arg(error.message()), NecroLogLevel::Warning);
					}
					else {
						onEventDbModeChanged(result);
					}
				});
				rpc_call2->start();
			}
		});
		rpc_call->start();
	} else {
		resetEventState();
		setStatus(Status::Stopped);
	}

}

void QxEventService::onBrokerSocketError(const QString &err)
{
	qfWarning() << "onBrokerSocketError:" << err;
	setStatusMessage(tr("Broker socket error: %1").arg(err), NecroLogLevel::Error);
}

void QxEventService::onBrokerLoginError(const shv::chainpack::RpcError &err)
{
	qfWarning() << "onBrokerLoginError:" << err.toString();
	setStatusMessage(tr("Broker login error: %1").arg(err.toString()), NecroLogLevel::Error);
}

void QxEventService::onRpcMessageReceived(const shv::chainpack::RpcMessage &msg)
{
//	shvLogFuncFrame() << msg.toCpon();
	if(msg.isRequest()) {
		RpcRequest rq(msg);
		if (rq.shvPath().asString().starts_with(".broker/")) {
			// ignore broker discovery messages
			return;
		}
		qfMessage() << "RPC request received:" << rq.toPrettyString();
		m_rootNode->handleRpcRequest(rq);
	}
	else if(msg.isResponse()) {
		RpcResponse rp(msg);
		qfMessage() << "RPC response received:" << rp.toPrettyString();
	}
	else if(msg.isSignal()) {
		RpcSignal nt(msg);
		qfMessage() << "RPC signal received:" << nt.toPrettyString();
		if (m_eventId == 0) {
			return;
		}
		if (nt.signal() == SIG_EVENT_RECORD_CHANGED
				&& nt.shvPath().asString() == eventctlShvPath().toStdString()) {
			// emitted for every event, the record id tells which one
			if (nt.params().asMap().value("id").toInt() == m_eventId) {
				m_qxChangesFeed->setEventRecord(nt.params());
			}
			return;
		}
		if (nt.signal() == SIG_EVENT_DB_MODE_CHANGED
				&& nt.shvPath().asString() == eventApiShvPath().toStdString()) {
			onEventDbModeChanged(nt.params());
		}
		else if (nt.signal() == QxChangesFeed::SIG_LAST_ID_CHNG
				&& nt.shvPath().asString() == QxChangesFeed::shvPath(m_eventId).toStdString()) {
			m_qxChangesFeed->sync();
		}
	}
}

void QxEventService::sendRpcMessage(const shv::chainpack::RpcMessage &rpc_msg)
{
	if(m_rpcConnection && m_rpcConnection->isBrokerConnected()) {
		m_rpcConnection->sendRpcMessage(rpc_msg);
	}
}

void QxEventService::subscribeChanges()
{
	Q_ASSERT(m_rpcConnection);
	auto subscribe = [this](const QString &shv_path, const QString &signal_name) {
		auto *rpc_call = RpcCall::createSubscriptionRequestV3(m_rpcConnection, shv_path, signal_name, {});
		connect(rpc_call, &RpcCall::maybeResult, this, [this, shv_path, signal_name](const ::shv::chainpack::RpcValue &result, const shv::chainpack::RpcError &error) {
			Q_UNUSED(result)
			if(error.isValid()) {
				qfWarning() << "Signal:" << signal_name << "on SHV path:" << shv_path << "subscribe error:" << error.toString();
				setStatusMessage(tr("Event ID: %1, subscribe %2 error: %3").arg(m_eventId).arg(signal_name, QString::fromStdString(error.message())), NecroLogLevel::Warning);
			}
			else {
				qfMessage() << "Signal:" << signal_name << "on SHV path:" << shv_path << "subscribed successfully";
			}
		});
		rpc_call->start();
	};
	subscribe(eventApiShvPath(), SIG_EVENT_DB_MODE_CHANGED);
	subscribe(eventctlShvPath(), SIG_EVENT_RECORD_CHANGED);
	subscribe(QxChangesFeed::shvPath(m_eventId), QxChangesFeed::SIG_LAST_ID_CHNG);
}

shv::iotqt::rpc::RpcCall *QxEventService::createEventApiRpcCall(const QString &shv_path, const std::string &method, const shv::chainpack::RpcValue &params)
{
	Q_ASSERT(m_rpcConnection);
	return shv::iotqt::rpc::RpcCall::create(m_rpcConnection)
			->setShvPath(shv_path)
			->setMethod(method)
			->setParams(params)
			// methods are flagged UserIDRequired, the broker fills the ID in
			->setUserId(std::string{})
			->setExtraMetaData(RpcValue::Map{{"qx_api_token", apiToken().toStdString()}});
}

void QxEventService::onEventDbModeChanged(const shv::chainpack::RpcValue &params)
{
	QString db_mode;
	if (params.isMap()) {
		const auto &m = params.asMap();
		if (m.hasKey("event_id") && m.value("event_id").toInt() != m_eventId) {
			return;
		}
		db_mode = QString::fromStdString(m.value("db_mode").to<std::string>());
	}
	else {
		db_mode = QString::fromStdString(params.to<std::string>());
	}
	setEventDbMode(db_mode);
}

QStringList QxEventService::eventDbModes()
{
	// must match qxeventd EventDbMode
	return {QStringLiteral("Archived"), QStringLiteral("ReadOnly"), QStringLiteral("Master"), QStringLiteral("Replica")};
}

void QxEventService::requestEventDbModeChange(const QString &db_mode, QObject *context, const std::function<void (const QString &)> &callback)
{
	if (!m_rpcConnection || !m_rpcConnection->isBrokerConnected() || m_eventId == 0) {
		callback(tr("Event not opened on the server, start the service first"));
		return;
	}
	auto *rpc_call = createEventApiRpcCall(eventApiShvPath(), "setEventDbMode", RpcValue(db_mode.toStdString()));
	connect(rpc_call, &shv::iotqt::rpc::RpcCall::maybeResult, context, [this, event_id = m_eventId, db_mode, callback](const ::shv::chainpack::RpcValue &result, const shv::chainpack::RpcError &error) {
		Q_UNUSED(result)
		if (error.isValid()) {
			callback(QString::fromStdString(error.message()));
			return;
		}
		// eventDbModeChng signal will come as well, but do not rely on it
		if (event_id == m_eventId) {
			setEventDbMode(db_mode);
		}
		callback({});
	});
	rpc_call->start();
}

void QxEventService::setEventDbMode(const QString &db_mode)
{
	const bool is_mode_changed = m_eventDbMode != db_mode;
	if (is_mode_changed) {
		m_eventDbMode = db_mode;
		emit eventDbModeChanged(m_eventDbMode);
	}
	if (m_eventId > 0) {
		// show DB mode in the services overview, but do not hide pending warnings / errors
		auto level = statusMessageLevel();
		if (level != NecroLogLevel::Warning && level != NecroLogLevel::Error && level != NecroLogLevel::Fatal) {
			setStatusMessage(tr("Event ID: %1 %2").arg(m_eventId).arg(m_eventDbMode).trimmed());
		}
	}
	updateQxChangesFeedActive();
	// the mode is reset on disconnect, so this is done after each connect too
	auto *event_plugin = qf::gui::framework::getPlugin<EventPlugin>();
	if (is_mode_changed && m_eventId > 0 && event_plugin->stageCount() > 1 && isEventDbModeReplica()) {
		syncCurrentStage();
	}
}

void QxEventService::syncCurrentStage()
{
	auto *event_plugin = qf::gui::framework::getPlugin<EventPlugin>();
	if (!m_rpcConnection || !m_rpcConnection->isBrokerConnected() || !event_plugin->isEventOpen()) {
		return;
	}
	auto *rpc_call = createEventApiRpcCall(eventApiShvPath(), "setCurrentStageId", RpcValue(event_plugin->currentStageId()));
	connect(rpc_call, &shv::iotqt::rpc::RpcCall::maybeResult, this, [this, event_id = m_eventId](const ::shv::chainpack::RpcValue &result, const shv::chainpack::RpcError &error) {
		Q_UNUSED(result)
		if (error.isValid()) {
			qfWarning() << "Set current stage of event:" << event_id << "on the server error:" << error.toString();
			setStatusMessage(tr("Event ID: %1, set current stage on the server error: %2").arg(event_id).arg(QString::fromStdString(error.message())), NecroLogLevel::Warning);
		}
	});
	rpc_call->start();
}

void QxEventService::resetEventState()
{
	m_eventId = 0;
	setEventDbMode({});
}

void QxEventService::updateQxChangesFeedActive()
{
	// the server queues changes in the feed only in Replica mode, otherwise it writes them to its event DB
	m_qxChangesFeed->setActive(m_rpcConnection && m_rpcConnection->isBrokerConnected() && m_eventId > 0 && isEventDbModeReplica());
}

} // namespace Event::services::qx
