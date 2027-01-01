#pragma once

#include "../service.h"

#include <functional>

namespace shv::iotqt::node { class ShvRootNode; }
namespace shv::iotqt::rpc { class DeviceConnection; class RpcCall; }
namespace shv::chainpack { class RpcMessage; class RpcError; class RpcValue; }

namespace Event::services::qx {

class SqlApiNode;
class QxChangesFeed;

class QxEventServiceSettings : public ServiceSettings
{
	using Super = ServiceSettings;

	QF_VARIANTMAP_FIELD(QString, s, setS, hvBrokerUrl)
	QF_VARIANTMAP_FIELD2(bool, is, set, LocalBroker, false)
	// API token is a secret, it must not be stored in the event DB config table,
	// which is shared with other clients and with the server in Replica mode
	QF_VARIANTMAP_FIELD(QString, a, setA, piToken)
public:
	QxEventServiceSettings(const QVariantMap &o = QVariantMap()) : Super(o) {}

	static QString defaultBrokerUrl(bool is_local_host);
};

class QxEventService : public Service
{
	Q_OBJECT

	using Super = Service;
public:
	QxEventService(QObject *parent);

	static QString serviceId();
	QString serviceDisplayName() const override;
	QString serviceDescription() const override;

	void run() override;
	void stop() override;
	// status is Stopped while connecting to the broker and opening the event
	bool isStarted() const override { return m_rpcConnection != nullptr; }
	QxEventServiceSettings qxSettings() const {return QxEventServiceSettings(m_settings);}

	QString apiToken() const { return qxSettings().apiToken(); }
	static int currentConnectionId();

	static QString eventctlShvPath();
	static QString eventApiShvPath(int event_id);
	QString eventApiShvPath() const;

	int eventId() const;
	QString eventDbMode() const { return m_eventDbMode; }
	// the server applies recchng signals of this QE to its event DB only in Replica mode
	bool isEventDbModeReplica() const { return m_eventDbMode == QLatin1String("Replica"); }
	Q_SIGNAL void eventDbModeChanged(const QString &db_mode);
	static QStringList eventDbModes();
	// Ask the server to switch the event DB mode, callback gets empty string on success or error message.
	// Only the event owner or a user with Service access level can change it.
	void requestEventDbModeChange(const QString &db_mode, QObject *context, const std::function<void (const QString &error)> &callback);

	shv::iotqt::rpc::DeviceConnection* rpcConnection() const { return m_rpcConnection; }
	// Call of an event API method that requires event owner rights, the API token is sent in the meta data.
	// The connection must exist, call start() on the returned object.
	shv::iotqt::rpc::RpcCall* createEventApiRpcCall(const QString &shv_path, const std::string &method, const shv::chainpack::RpcValue &params);

	// Event DB push replaces the server DB with a snapshot, recchng signals sent to the server
	// while the snapshot is being created and uploaded would be applied to the replaced DB and lost.
	// Postpone them and send them after the push is finished, the server applies them to the new DB then.
	void setRecChngSignalsPostponed(bool is_postponed);
protected:
	void loadSettings() override;
	qf::gui::framework::DialogWidget *createDetailWidget() override;
private: // shv
	void onBrokerConnectedChanged(bool is_connected);
	void onRpcMessageReceived(const shv::chainpack::RpcMessage &msg);
	void sendRpcMessage(const shv::chainpack::RpcMessage &rpc_msg);
	void onBrokerSocketError(const QString &err);
	void onBrokerLoginError(const shv::chainpack::RpcError &err);

	void subscribeChanges();
	void onEventDbModeChanged(const shv::chainpack::RpcValue &params);
	void setEventDbMode(const QString &db_mode);
	void resetEventState();
	void updateQxChangesFeedActive();
	// Sets the current stage in the server event DB to the one of this QE. Its changes made while the service
	// was not connected, or the event was not in Replica mode, did not get to the server.
	void syncCurrentStage();
private: // shv
	shv::iotqt::rpc::DeviceConnection *m_rpcConnection = nullptr;
	shv::iotqt::node::ShvRootNode *m_rootNode;
	SqlApiNode *m_sqlApiNode;
	QxChangesFeed *m_qxChangesFeed;
private:
	int m_eventId = 0;
	QString m_eventDbMode;
};

}
