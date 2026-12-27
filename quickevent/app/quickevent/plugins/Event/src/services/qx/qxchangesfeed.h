#pragma once

#include "runchange.h"

#include <QDateTime>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantMap>

#include <optional>

namespace shv::chainpack { class RpcValue; }
namespace siut { struct SICard; struct SIPunch; }

namespace Event::services::qx {

class QxEventService;

// Late entry record of the qxChangesFeed, must match qxeventd qefeed::QxChangeFeedRecord with data_type LateEntry
struct LateEntryUpdate
{
	qint64 id = 0;
	QDateTime created;
	QString user_id;
	int stage_id = 0;
	// qxchanges ID of the late entry being changed, nullopt for a new one
	std::optional<int> change_id;
	// nullopt drops the late entry change_id
	std::optional<LateEntry> late_entry;
	// late entry data as received, it is stored to qxchanges.data
	QVariantMap late_entry_data;

	// throws qf::core::Exception if the record is not valid
	static LateEntryUpdate fromRpcValue(const shv::chainpack::RpcValue &update);
};

// In Replica event DB mode the master event DB is here in QuickEvent, the server cannot write into it.
// The server queues changes for QuickEvent in the event's qxChangesFeed instead, a record log available on the
// eventctl/<id>/qxChangesFeed node (lastId, count, read, trim methods, lastIdChng signal).
// Record IDs are increasing and never reused, records are read by IDs above the last seen one
// and trimmed up to the last applied one.
//
// The feed is read while the event is in Replica mode, every record is applied according to its data_type:
// - LateEntry: the update is checked and applied to the qxchanges table as the server would do it in Master mode.
//   Inserted and changed qxchanges rows are marked with source=SOURCE and source_id=<feed record ID>,
//   records already applied are skipped when the feed is read again after a failed trim.
// - ReadCard: card readout pushed by eventctl:pushReadCard (e.g. by a mobile SI reader), it is added to the cards
//   table by the card reader as if it was read by a station. Every processed card is logged to qxchanges
//   with source=SOURCE, source_id=<feed record ID>, user_id=<sender> and data={"ReadCard": <card data>},
//   status is Accepted with foreign_table='cards' and foreign_id=<cards.id> if the card was saved, Rejected otherwise.
//   Records already logged are skipped when the feed is read again after a failed trim.
// - LivePunch: punch of a station in autosend mode pushed by eventctl:pushLivePunch (e.g. by a mobile SI reader
//   connected to a radio control), it is processed by the card reader like a punch of an SI LTE modem or other
//   radio punch source. Punches applied again after a failed trim are skipped by the punch duplicity check.
// Applied and refused records are trimmed from the feed, records of an unknown data_type are refused.
// Trimmed records are not deleted by qxeventd, they are marked as trimmed and are not read anymore.
class QxChangesFeed : public QObject
{
	Q_OBJECT
public:
	static constexpr auto SOURCE = "qxeventd";
	static constexpr auto SIG_LAST_ID_CHNG = "lastIdChng";

	explicit QxChangesFeed(QxEventService *service);

	static QString shvPath(int event_id);

	// The feed is synced only while active, it is active when the service is connected and the event DB mode is Replica.
	void setActive(bool is_active);
	bool isActive() const { return m_isActive; }

	// Reads and applies all feed records, it is called on activation and on lastIdChng signal.
	void sync();
	// Updates cached event roles from the event record, it is called on eventRecordChng signal.
	void setEventRecord(const shv::chainpack::RpcValue &record);
private:
	struct EventRoles
	{
		QString owner;
		QSet<QString> organizers;

		bool isOrganizer(const QString &user_id) const { return user_id == owner || organizers.contains(user_id); }
		// qxeventd EventRecord
		static EventRoles fromEventRecord(const shv::chainpack::RpcValue &record);
	};
	void loadEventRoles();
	void readRecords();
	void trimRecords(qint64 up_to_id);
	void finishSync(const QString &error = {});

	// applies the feed record according to its data_type, returns error message if it was not applied
	QString applyRecord(const shv::chainpack::RpcValue &record);
	// returns error message if the update was not applied
	QString applyLateEntry(const LateEntryUpdate &update);
	// returns error message if the card was not imported, throws on invalid record
	QString applyReadCard(const shv::chainpack::RpcValue &record);
	// throws qf::core::Exception if the qxeventd ReadCard data is not valid
	static siut::SICard readCardFromRpcValue(const shv::chainpack::RpcValue &data);
	// returns error message if the punch was not imported, throws on invalid record
	QString applyLivePunch(const shv::chainpack::RpcValue &record);
	// throws qf::core::Exception if the qxeventd LivePunch data is not valid
	static siut::SIPunch livePunchFromRpcValue(const shv::chainpack::RpcValue &data);
private:
	QxEventService *m_service;
	bool m_isActive = false;
	bool m_isSyncRunning = false;
	bool m_isSyncPending = false;
	// session counter to ignore results of calls issued before deactivation
	int m_session = 0;
	// ID of the last applied feed record, records up to it are applied, but they need not to be trimmed yet
	qint64 m_lastAppliedId = 0;
	// Event roles are needed to check who can change a late entry, the feed contains user IDs only.
	// They change rarely, they are loaded by eventctl:eventRecord on the first sync after activation and then
	// updated by the eventRecordChng signal, signals missed while inactive are covered by the load after activation.
	std::optional<EventRoles> m_eventRoles;
};

}
