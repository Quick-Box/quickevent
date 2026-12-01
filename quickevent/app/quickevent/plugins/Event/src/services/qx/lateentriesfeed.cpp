#include "lateentriesfeed.h"
#include "qxeventservice.h"
#include "runchange.h"

#include "../../eventplugin.h"

#include <qf/core/exception.h>
#include <qf/core/log.h>
#include <qf/core/sql/qxsql.h>
#include <qf/gui/framework/application.h>
#include <qf/gui/framework/mainwindow.h>

#include <shv/chainpack/rpcvalue.h>
#include <shv/coreqt/rpc.h>
#include <shv/iotqt/rpc/rpccall.h>

#include <QJsonDocument>
#include <QJsonObject>

using namespace shv::chainpack;
using qf::gui::framework::getPlugin;

namespace Event::services::qx {

namespace {
constexpr auto METH_READ = "read";
constexpr auto METH_TRIM = "trim";
constexpr auto METH_READ_EVENT_RECORD = "readEventRecord";
// must match qxeventd qefeed::MAX_READ_RECORDS, a shorter result means the end of the feed
constexpr int READ_COUNT = 1000;

constexpr auto QXCHANGES = "qxchanges";

qf::core::sql::QxSql *qxSql()
{
	return qf::gui::framework::Application::instance()->qxSql();
}

// table and id of the run or class the late entry is about
std::pair<QString, int> lateEntryTarget(const LateEntry &late_entry)
{
	return std::visit([](const auto &kind) -> std::pair<QString, int> {
		using T = std::decay_t<decltype(kind)>;
		if constexpr (std::is_same_v<T, NewEntry>) {
			return {QStringLiteral("classes"), kind.classId};
		}
		else {
			return {QStringLiteral("runs"), kind.runId};
		}
	}, late_entry.kind);
}
}

LateEntryUpdate LateEntryUpdate::fromRpcValue(const RpcValue &update)
{
	if (!update.isMap()) {
		QF_EXCEPTION("Late entry update map expected, got: " + QString::fromStdString(update.toCpon()));
	}
	const auto &m = update.asMap();
	LateEntryUpdate ret;
	ret.id = m.value("id").toInt64();
	ret.created = shv::coreqt::rpc::rpcValueToQVariant(m.value("created")).toDateTime();
	ret.user_id = QString::fromStdString(m.value("user_id").to<std::string>());
	ret.stage_id = m.value("stage_id").toInt();
	if (const auto &v = m.valref("change_id"); v.isValid() && !v.isNull()) {
		ret.change_id = v.toInt();
	}
	if (const auto &v = m.valref("late_entry"); v.isValid() && !v.isNull()) {
		ret.late_entry_data = shv::coreqt::rpc::rpcValueToQVariant(v).toMap();
		ret.late_entry = LateEntry::fromVariantMap(ret.late_entry_data);
		if (!ret.late_entry) {
			QF_EXCEPTION("Invalid late entry");
		}
	}
	return ret;
}

LateEntriesFeed::LateEntriesFeed(QxEventService *service)
	: QObject(service)
	, m_service(service)
{
}

QString LateEntriesFeed::shvPath(int event_id)
{
	return QxEventService::eventApiShvPath(event_id) + "/lateEntries";
}

void LateEntriesFeed::setActive(bool is_active)
{
	if (m_isActive == is_active) {
		return;
	}
	m_isActive = is_active;
	m_session++;
	m_isSyncRunning = false;
	m_isSyncPending = false;
	// applied records are skipped when they are read again, see the class doc
	m_lastAppliedId = 0;
	qfInfo() << "Late entries feed" << (is_active? "activated": "deactivated");
	if (is_active) {
		sync();
	}
}

void LateEntriesFeed::sync()
{
	if (!m_isActive) {
		return;
	}
	if (m_isSyncRunning) {
		m_isSyncPending = true;
		return;
	}
	m_isSyncRunning = true;
	m_isSyncPending = false;
	loadEventRoles();
}

void LateEntriesFeed::loadEventRoles()
{
	// the feed contains user IDs only, event roles are needed to check who can change a late entry
	auto *rpc_call = m_service->createEventApiRpcCall(QxEventService::eventctlShvPath(), METH_READ_EVENT_RECORD,
			RpcValue::Map{{"event_id", m_service->eventId()}});
	connect(rpc_call, &shv::iotqt::rpc::RpcCall::maybeResult, this, [this, session = m_session](const RpcValue &result, const RpcError &error) {
		if (session != m_session) {
			return;
		}
		if (error.isValid()) {
			finishSync(tr("Read event record error: %1").arg(QString::fromStdString(error.message())));
			return;
		}
		const auto &rec = result.asMap();
		m_eventRoles = {};
		m_eventRoles.owner = QString::fromStdString(rec.value("owner").to<std::string>());
		for (const auto &[user_id, role] : rec.valref("config").asMap().valref("members").asMap()) {
			if (role.asString() == "Organizer") {
				m_eventRoles.organizers << QString::fromStdString(user_id);
			}
		}
		readRecords();
	});
	rpc_call->start();
}

void LateEntriesFeed::readRecords()
{
	auto *rpc_call = m_service->createEventApiRpcCall(shvPath(m_service->eventId()), METH_READ,
			RpcValue::List{m_lastAppliedId, READ_COUNT}); // [ids_above, count]
	connect(rpc_call, &shv::iotqt::rpc::RpcCall::maybeResult, this, [this, session = m_session](const RpcValue &result, const RpcError &error) {
		if (session != m_session) {
			return;
		}
		if (error.isValid()) {
			finishSync(tr("Read late entries feed error: %1").arg(QString::fromStdString(error.message())));
			return;
		}
		if (!getPlugin<EventPlugin>()->isEventOpen()) {
			// do not refuse the records, they would be trimmed and lost
			finishSync(tr("Late entries cannot be applied, event is not open"));
			return;
		}
		const auto &updates = result.asList();
		for (const auto &update : updates) {
			auto id = update.asMap().value("id").toInt64();
			if (id <= m_lastAppliedId) {
				qfWarning() << "Late entries feed record ID:" << id << "is not above last applied ID:" << m_lastAppliedId << ", skipping it";
				continue;
			}
			QString err;
			try {
				err = applyUpdate(LateEntryUpdate::fromRpcValue(update));
			}
			catch (const std::exception &e) {
				err = QString::fromUtf8(e.what());
			}
			if (!err.isEmpty()) {
				// a refused update cannot be applied later either, it is trimmed as well
				qfWarning() << "Late entries feed record ID:" << id << "refused:" << err << "record:" << update.toCpon();
			}
			m_lastAppliedId = id;
		}
		if (updates.empty()) {
			finishSync();
			return;
		}
		trimRecords(m_lastAppliedId);
		if (updates.size() >= READ_COUNT) {
			readRecords();
		}
		else {
			finishSync();
		}
	});
	rpc_call->start();
}

void LateEntriesFeed::trimRecords(qint64 up_to_id)
{
	auto *rpc_call = m_service->createEventApiRpcCall(shvPath(m_service->eventId()), METH_TRIM, RpcValue(up_to_id));
	connect(rpc_call, &shv::iotqt::rpc::RpcCall::maybeResult, this, [up_to_id](const RpcValue &result, const RpcError &error) {
		if (error.isValid()) {
			// records are trimmed next time, applied ones are skipped
			qfWarning() << "Trim late entries feed up to ID:" << up_to_id << "error:" << error.toString();
			return;
		}
		qfInfo() << "Late entries feed trimmed up to ID:" << up_to_id << "removed records:" << result.toInt64();
	});
	rpc_call->start();
}

void LateEntriesFeed::finishSync(const QString &error)
{
	m_isSyncRunning = false;
	if (!error.isEmpty()) {
		// do not retry immediately, next lastIdChng signal or reactivation will try again
		qfWarning() << error;
		m_service->setStatusMessage(tr("Event ID: %1, %2").arg(m_service->eventId()).arg(error), NecroLogLevel::Warning);
		m_isSyncPending = false;
		return;
	}
	if (m_isSyncPending) {
		// m_isSyncPending records that a lastIdChng signal came in while a sync was already running,
		// so another sync runs once the current one finishes.
		sync();
	}
}

QString LateEntriesFeed::applyUpdate(const LateEntryUpdate &update)
{
	const auto &change_id = update.change_id;
	const auto &late_entry = update.late_entry;
	auto *event_plugin = getPlugin<EventPlugin>();
	try {
		// checks are the same as qxeventd does in Master DB mode, see eventctlnode.rs check_late_entry_change()
		int stage = update.stage_id;
		if (change_id) {
			auto res = qxSql()->query(
					"SELECT user_id, status, stage_id, foreign_table, foreign_id, source, source_id FROM qxchanges WHERE id = :id AND data_type = :data_type",
					{{"id", *change_id}, {"data_type", DATA_TYPE_LATE_ENTRY}});
			if (res.rows.isEmpty()) {
				return QStringLiteral("Late entry %1 does not exist").arg(*change_id);
			}
			const auto &row = res.rows.first();
			if (row.value(5).toString() == QLatin1String(SOURCE) && row.value(6).toLongLong() >= update.id) {
				qfInfo() << "Late entries feed record ID:" << update.id << "is applied already to qxchanges ID:" << *change_id;
				return {};
			}
			if (row.value(0).toString() != update.user_id && !m_eventRoles.isOrganizer(update.user_id)) {
				return QStringLiteral("Only the author or an event organizer can change a late entry");
			}
			if (qxChangeStatusFromString(row.value(1).toString()) != QxChangeStatus::Pending) {
				return QStringLiteral("Only a pending late entry can be changed");
			}
			if (late_entry) {
				auto [table, id] = lateEntryTarget(*late_entry);
				if (row.value(3).toString() != table || row.value(4).toInt() != id) {
					return QStringLiteral("A late entry cannot be changed to another run or class");
				}
			}
			stage = row.value(2).toInt();
		}
		else if (!late_entry) {
			return QStringLiteral("Run or Class ID is required");
		}
		if (stage < 1 || stage > event_plugin->stageCount()) {
			return QStringLiteral("Stage %1 does not exist").arg(stage);
		}
		if (stage < event_plugin->currentStageId()) {
			return QStringLiteral("Late entries of stage %1 cannot be changed, stage %2 is running").arg(stage).arg(event_plugin->currentStageId());
		}

		QString data;
		if (late_entry) {
			auto doc = QJsonDocument(QJsonObject::fromVariantMap({{DATA_TYPE_LATE_ENTRY, update.late_entry_data}}));
			data = QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
		}

		if (change_id) {
			if (!late_entry) {
				qxSql()->deleteRecord(QXCHANGES, *change_id, this);
				return {};
			}
			qxSql()->updateRecord(QXCHANGES, *change_id, {
					{"data", data},
					{"source", SOURCE},
					{"source_id", update.id},
				}, this);
			return {};
		}

		auto applied = qxSql()->query("SELECT id FROM qxchanges WHERE source = :source AND source_id = :source_id",
				{{"source", SOURCE}, {"source_id", update.id}});
		if (!applied.rows.isEmpty()) {
			qfInfo() << "Late entries feed record ID:" << update.id << "is applied already as qxchanges ID:" << applied.rows.first().value(0).toInt();
			return {};
		}
		auto [foreign_table, foreign_id] = lateEntryTarget(*late_entry);
		QVariantMap rec {
			{"stage_id", update.stage_id},
			{"foreign_table", foreign_table},
			{"foreign_id", foreign_id},
			{"data_type", DATA_TYPE_LATE_ENTRY},
			{"data", data},
			{"user_id", update.user_id},
			{"status", "Pending"},
			{"paid", false},
			{"created", update.created},
			{"source", SOURCE},
			{"source_id", update.id},
		};
		auto id = qxSql()->createRecord(QXCHANGES, rec, this);
		qfInfo() << "Late entries feed record ID:" << update.id << "inserted as qxchanges ID:" << id.toString();
		return {};
	}
	catch (const std::exception &e) {
		return QString::fromUtf8(e.what());
	}
}

}
