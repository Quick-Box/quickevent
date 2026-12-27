#include "qxchangesfeed.h"
#include "qxeventservice.h"
#include "runchange.h"

#include "../../eventplugin.h"

#include <plugins/CardReader/src/cardreaderplugin.h>

#include <siut/sicard.h>
#include <siut/sipunch.h>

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
constexpr auto METH_EVENT_RECORD = "eventRecord";
// must match qxeventd qefeed::MAX_READ_RECORDS, a shorter result means the end of the feed
constexpr int READ_COUNT = 1000;

constexpr auto QXCHANGES = "qxchanges";
// must match qxeventd qefeed::MAX_DAY_TIME_MS
constexpr qint64 MAX_DAY_TIME_MS = 24 * 60 * 60 * 1000;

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
	if (auto data_type = m.value("data_type").to<std::string>(); data_type != DATA_TYPE_LATE_ENTRY) {
		QF_EXCEPTION(QStringLiteral("Late entry update expected, got data type: %1").arg(QString::fromStdString(data_type)));
	}
	LateEntryUpdate ret;
	ret.id = m.value("id").toInt64();
	ret.created = shv::coreqt::rpc::rpcValueToQVariant(m.value("created")).toDateTime();
	ret.user_id = QString::fromStdString(m.value("user_id").to<std::string>());
	ret.stage_id = m.value("stage_id").toInt();
	if (const auto &v = m.valref("change_id"); v.isValid() && !v.isNull()) {
		ret.change_id = v.toInt();
	}
	if (const auto &v = m.valref("data"); v.isValid() && !v.isNull()) {
		ret.late_entry_data = shv::coreqt::rpc::rpcValueToQVariant(v).toMap();
		ret.late_entry = LateEntry::fromVariantMap(ret.late_entry_data);
		if (!ret.late_entry) {
			QF_EXCEPTION("Invalid late entry");
		}
	}
	return ret;
}

QxChangesFeed::QxChangesFeed(QxEventService *service)
	: QObject(service)
	, m_service(service)
{
}

QString QxChangesFeed::shvPath(int event_id)
{
	return QxEventService::eventApiShvPath(event_id) + "/qxChangesFeed";
}

void QxChangesFeed::setActive(bool is_active)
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
	// roles might be changed while inactive
	m_eventRoles.reset();
	qfInfo() << "QxChanges feed" << (is_active? "activated": "deactivated");
	if (is_active) {
		sync();
	}
}

void QxChangesFeed::sync()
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
	if (m_eventRoles) {
		readRecords();
	}
	else {
		loadEventRoles();
	}
}

QxChangesFeed::EventRoles QxChangesFeed::EventRoles::fromEventRecord(const RpcValue &record)
{
	const auto &rec = record.asMap();
	EventRoles roles;
	roles.owner = QString::fromStdString(rec.value("owner").to<std::string>());
	for (const auto &[user_id, role] : rec.valref("config").asMap().valref("members").asMap()) {
		if (role.asString() == "Organizer") {
			roles.organizers << QString::fromStdString(user_id);
		}
	}
	return roles;
}

void QxChangesFeed::setEventRecord(const RpcValue &record)
{
	qfInfo() << "QxChanges feed event roles updated";
	m_eventRoles = EventRoles::fromEventRecord(record);
}

void QxChangesFeed::loadEventRoles()
{
	// the feed contains user IDs only, event roles are needed to check who can change a late entry
	auto *rpc_call = m_service->createEventApiRpcCall(QxEventService::eventctlShvPath(), METH_EVENT_RECORD,
			RpcValue::Map{{"event_id", m_service->eventId()}});
	connect(rpc_call, &shv::iotqt::rpc::RpcCall::maybeResult, this, [this, session = m_session](const RpcValue &result, const RpcError &error) {
		if (session != m_session) {
			return;
		}
		if (error.isValid()) {
			finishSync(tr("Read event record error: %1").arg(QString::fromStdString(error.message())));
			return;
		}
		if (!m_eventRoles) {
			// roles set by eventRecordChng in the meantime are newer
			m_eventRoles = EventRoles::fromEventRecord(result);
		}
		readRecords();
	});
	rpc_call->start();
}

void QxChangesFeed::readRecords()
{
	auto *rpc_call = m_service->createEventApiRpcCall(shvPath(m_service->eventId()), METH_READ,
			RpcValue::List{m_lastAppliedId, READ_COUNT}); // [ids_above, count]
	connect(rpc_call, &shv::iotqt::rpc::RpcCall::maybeResult, this, [this, session = m_session](const RpcValue &result, const RpcError &error) {
		if (session != m_session) {
			return;
		}
		if (error.isValid()) {
			finishSync(tr("Read qxChanges feed error: %1").arg(QString::fromStdString(error.message())));
			return;
		}
		if (!getPlugin<EventPlugin>()->isEventOpen()) {
			// do not refuse the records, they would be trimmed and lost
			finishSync(tr("QxChanges feed records cannot be applied, event is not open"));
			return;
		}
		const auto &updates = result.asList();
		for (const auto &update : updates) {
			auto id = update.asMap().value("id").toInt64();
			if (id <= m_lastAppliedId) {
				qfWarning() << "QxChanges feed record ID:" << id << "is not above last applied ID:" << m_lastAppliedId << ", skipping it";
				continue;
			}
			auto err = applyRecord(update);
			if (!err.isEmpty()) {
				// a refused record cannot be applied later either, it is trimmed as well
				qfWarning() << "QxChanges feed record ID:" << id << "refused:" << err << "record:" << update.toCpon();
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

void QxChangesFeed::trimRecords(qint64 up_to_id)
{
	auto *rpc_call = m_service->createEventApiRpcCall(shvPath(m_service->eventId()), METH_TRIM, RpcValue(up_to_id));
	connect(rpc_call, &shv::iotqt::rpc::RpcCall::maybeResult, this, [up_to_id](const RpcValue &result, const RpcError &error) {
		if (error.isValid()) {
			// records are trimmed next time, applied ones are skipped
			qfWarning() << "Trim qxChanges feed up to ID:" << up_to_id << "error:" << error.toString();
			return;
		}
		qfInfo() << "QxChanges feed trimmed up to ID:" << up_to_id << "trimmed records:" << result.toInt64();
	});
	rpc_call->start();
}

void QxChangesFeed::finishSync(const QString &error)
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

QString QxChangesFeed::applyRecord(const RpcValue &record)
{
	try {
		auto data_type = record.asMap().value("data_type").to<std::string>();
		if (data_type == DATA_TYPE_LATE_ENTRY) {
			return applyLateEntry(LateEntryUpdate::fromRpcValue(record));
		}
		if (data_type == DATA_TYPE_READ_CARD) {
			return applyReadCard(record);
		}
		if (data_type == DATA_TYPE_LIVE_PUNCH) {
			return applyLivePunch(record);
		}
		return QStringLiteral("Unsupported data type: %1").arg(QString::fromStdString(data_type));
	}
	catch (const std::exception &e) {
		return QString::fromUtf8(e.what());
	}
}

siut::SICard QxChangesFeed::readCardFromRpcValue(const RpcValue &data)
{
	if (!data.isMap()) {
		QF_EXCEPTION("Read card map expected, got: " + QString::fromStdString(data.toCpon()));
	}
	const auto &m = data.asMap();
	// feed times are msec since midnight or null, card times are SI seconds
	auto check_time = [](const RpcValue &v, const char *name) -> std::optional<qint64> {
		if (!v.isValid() || v.isNull()) {
			return {};
		}
		auto msec = v.toInt64();
		if (msec < 0 || msec >= MAX_DAY_TIME_MS) {
			QF_EXCEPTION(QStringLiteral("Read card %1 %2 is not in range 0 - %3 msec").arg(name).arg(msec).arg(MAX_DAY_TIME_MS));
		}
		return msec;
	};
	auto si_time = [](std::optional<qint64> msec) {
		return msec? static_cast<int>(*msec / 1000): siut::SICard::INVALID_SI_TIME;
	};
	siut::SICard card;
	card.cardNumber = m.value("cardNumber").toInt();
	if (card.cardNumber <= 0) {
		QF_EXCEPTION(QStringLiteral("Read card has invalid card number: %1").arg(card.cardNumber));
	}
	card.checkTime = si_time(check_time(m.value("checkTime"), "checkTime"));
	card.startTime = si_time(check_time(m.value("startTime"), "startTime"));
	auto finish_time = check_time(m.value("finishTime"), "finishTime");
	card.finishTime = si_time(finish_time);
	card.finishTimeMs = finish_time? static_cast<int>(*finish_time % 1000): 0;
	for (const auto &v : m.valref("punches").asList()) {
		const auto &pm = v.asMap();
		auto msec = check_time(pm.value("time"), "punch time");
		if (!msec) {
			QF_EXCEPTION("Read card punch time is missing");
		}
		siut::SIPunch punch(pm.value("code").toInt(), static_cast<int>(*msec / 1000));
		punch.cardNumber = card.cardNumber;
		punch.msec = static_cast<int>(*msec % 1000);
		card.punches << punch;
	}
	return card;
}

QString QxChangesFeed::applyReadCard(const RpcValue &record)
{
	const auto &m = record.asMap();
	auto id = static_cast<qint64>(m.value("id").toInt64());
	const auto &data = m.valref("data");
	auto card = readCardFromRpcValue(data);
	// optional sender given to eventctl:pushReadCard, it is not a part of the card data
	auto sender = QString::fromStdString(m.value("sender").to<std::string>());

	auto applied = qxSql()->query("SELECT id FROM qxchanges WHERE source = :source AND source_id = :source_id",
			{{"source", SOURCE}, {"source_id", id}});
	if (!applied.rows.isEmpty()) {
		qfWarning() << "QxChanges feed record ID:" << id << "is imported already as qxchanges ID:" << applied.rows.first().value(0).toInt();
		return {};
	}

	qfMessage() << "QxChanges feed record ID:" << id << "importing read card:" << card.cardNumber << "sender:" << sender;
	// processed by the card reader like a card read by a station, the run is assigned, receipt printed, etc.
	int card_id = getPlugin<CardReader::CardReaderPlugin>()->processSICard(card);

	// log of the external data processed by QE, the card is processed even if the log cannot be written
	QVariantMap rec {
		{"stage_id", getPlugin<EventPlugin>()->currentStageId()},
		{"data_type", DATA_TYPE_READ_CARD},
		{"data", QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap({
				{DATA_TYPE_READ_CARD, shv::coreqt::rpc::rpcValueToQVariant(data)},
		})).toJson(QJsonDocument::Compact))},
		{"user_id", sender},
		{"status", card_id > 0? "Accepted": "Rejected"},
		{"source", SOURCE},
		{"source_id", id},
	};
	if (card_id > 0) {
		rec["foreign_table"] = "cards";
		rec["foreign_id"] = card_id;
	}
	if (auto created = shv::coreqt::rpc::rpcValueToQVariant(m.value("created")).toDateTime(); created.isValid()) {
		rec["created"] = created;
	}
	try {
		auto qxchange_id = qxSql()->createRecord(QXCHANGES, rec, this);
		qfInfo() << "QxChanges feed record ID:" << id << "card ID:" << card_id << "logged as qxchanges ID:" << qxchange_id.toString();
	}
	catch (const std::exception &e) {
		qfError() << "QxChanges feed record ID:" << id << "cannot log read card:" << e.what();
	}
	return {};
}

siut::SIPunch QxChangesFeed::livePunchFromRpcValue(const RpcValue &data)
{
	if (!data.isMap()) {
		QF_EXCEPTION("Live punch map expected, got: " + QString::fromStdString(data.toCpon()));
	}
	const auto &m = data.asMap();
	siut::SIPunch punch;
	punch.cardNumber = m.value("cardNumber").toInt();
	if (punch.cardNumber <= 0) {
		QF_EXCEPTION(QStringLiteral("Live punch has invalid card number: %1").arg(punch.cardNumber));
	}
	punch.code = m.value("code").toInt();
	if (punch.code <= 0) {
		QF_EXCEPTION(QStringLiteral("Live punch of card %1 has invalid code: %2").arg(punch.cardNumber).arg(punch.code));
	}
	// msec since midnight
	const auto &time = m.value("time");
	if (!time.isValid() || time.isNull()) {
		QF_EXCEPTION(QStringLiteral("Live punch of card %1 has no time").arg(punch.cardNumber));
	}
	auto msec = time.toInt64();
	if (msec < 0 || msec >= MAX_DAY_TIME_MS) {
		QF_EXCEPTION(QStringLiteral("Live punch of card %1 time %2 is not in range 0 - %3 msec").arg(punch.cardNumber).arg(msec).arg(MAX_DAY_TIME_MS));
	}
	punch.time = static_cast<int>(msec / 1000);
	punch.msec = static_cast<int>(msec % 1000);
	return punch;
}

QString QxChangesFeed::applyLivePunch(const RpcValue &record)
{
	const auto &m = record.asMap();
	auto id = static_cast<qint64>(m.value("id").toInt64());
	auto punch = livePunchFromRpcValue(m.valref("data"));
	qfMessage() << "QxChanges feed record ID:" << id << "importing live punch, card:" << punch.cardNumber << "code:" << punch.code
				<< "sender:" << QString::fromStdString(m.value("sender").to<std::string>());
	// processed by the card reader like a radio punch, the same as punches of SiLteModemService
	int punch_id = getPlugin<CardReader::CardReaderPlugin>()->processSIPunch(punch);
	qfInfo() << "QxChanges feed record ID:" << id << "punch ID:" << punch_id;
	return {};
}

QString QxChangesFeed::applyLateEntry(const LateEntryUpdate &update)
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
				qfInfo() << "QxChanges feed record ID:" << update.id << "is applied already to qxchanges ID:" << *change_id;
				return {};
			}
			if (row.value(0).toString() != update.user_id && !m_eventRoles->isOrganizer(update.user_id)) {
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
			qfInfo() << "QxChanges feed record ID:" << update.id << "is applied already as qxchanges ID:" << applied.rows.first().value(0).toInt();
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
		qfInfo() << "QxChanges feed record ID:" << update.id << "inserted as qxchanges ID:" << id.toString();
		return {};
	}
	catch (const std::exception &e) {
		return QString::fromUtf8(e.what());
	}
}

}
