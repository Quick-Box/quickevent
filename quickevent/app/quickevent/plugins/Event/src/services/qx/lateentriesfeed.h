#pragma once

#include "runchange.h"

#include <QDateTime>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantMap>

#include <optional>

namespace shv::chainpack { class RpcValue; }

namespace Event::services::qx {

class QxEventService;

// Late entries feed record, must match qxeventd qefeed::LateEntryUpdate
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
	// late_entry as received, it is stored to qxchanges.data
	QVariantMap late_entry_data;

	// throws qf::core::Exception if the record is not valid
	static LateEntryUpdate fromRpcValue(const shv::chainpack::RpcValue &update);
};

// In Replica event DB mode the master event DB is here in QuickEvent, the server cannot write late entries into it.
// The server queues them in the event's late entries feed instead, a record log available on the
// eventctl/<id>/lateEntries node (lastId, count, read, trim methods, lastIdChng signal).
// Record IDs are increasing and never reused, records are read by IDs above the last seen one
// and trimmed up to the last applied one.
//
// The feed is read while the event is in Replica mode, every update is checked and applied to the qxchanges table
// as the server would do it in Master mode. Applied records are trimmed from the feed.
//
// Inserted and changed qxchanges rows are marked with source=SOURCE and source_id=<feed record ID>,
// records already applied are skipped when the feed is read again after a failed trim.
class LateEntriesFeed : public QObject
{
	Q_OBJECT
public:
	static constexpr auto SOURCE = "qxeventd";
	static constexpr auto SIG_LAST_ID_CHNG = "lastIdChng";

	explicit LateEntriesFeed(QxEventService *service);

	static QString shvPath(int event_id);

	// The feed is synced only while active, it is active when the service is connected and the event DB mode is Replica.
	void setActive(bool is_active);
	bool isActive() const { return m_isActive; }

	// Reads and applies all feed records, it is called on activation and on lastIdChng signal.
	void sync();
private:
	struct EventRoles
	{
		QString owner;
		QSet<QString> organizers;

		bool isOrganizer(const QString &user_id) const { return user_id == owner || organizers.contains(user_id); }
	};
	void loadEventRoles();
	void readRecords();
	void trimRecords(qint64 up_to_id);
	void finishSync(const QString &error = {});

	// returns error message if the update was not applied
	QString applyUpdate(const LateEntryUpdate &update);
private:
	QxEventService *m_service;
	bool m_isActive = false;
	bool m_isSyncRunning = false;
	bool m_isSyncPending = false;
	// session counter to ignore results of calls issued before deactivation
	int m_session = 0;
	// ID of the last applied feed record, records up to it are applied, but they need not to be trimmed yet
	qint64 m_lastAppliedId = 0;
	EventRoles m_eventRoles;
};

}
