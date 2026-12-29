#ifndef EVENTPLUGIN_H
#define EVENTPLUGIN_H

#include "appdbconfig.h"
#include "plugins/Event/src/stageconfig.h"

#include <qf/gui/framework/plugin.h>

#include <qf/core/utils.h>
#include <qf/core/utils/table.h>

#include <QVariantMap>
#include <QSqlDriver>

#include <functional>

namespace qf::core::sql { class Query; class Connection; struct QxRecChng; }
namespace qf::gui { class Action; }
namespace qf::gui::framework { class DockWidget; }
namespace qf::gui::model { class SqlTableModel; }

class DbSchema;
class QTimer;

namespace Event {

static constexpr auto START_LIST_IOFXML3_FILE = "startlist-iof3.xml";
static constexpr auto RESULTS_IOFXML3_FILE = "results-iof3.xml";

class EventPlugin : public qf::gui::framework::Plugin
{
	Q_OBJECT

	Q_PROPERTY(int currentStageId READ currentStageId NOTIFY currentStageIdChanged)
	Q_PROPERTY(int stageCount READ stageCount)
	Q_PROPERTY(QString eventDbName READ eventDbName WRITE setEventDbName NOTIFY eventDbNameChanged)
	Q_PROPERTY(bool eventOpen READ isEventOpen WRITE setEventOpen NOTIFY eventOpenChanged)
	Q_PROPERTY(bool sqlServerConnected READ isSqlServerConnected NOTIFY sqlServerConnectedChanged)
private:
	using Super = qf::gui::framework::Plugin;
public:
	enum class ConnectionType : int {SqlServer = 0, SingleFile};
public:
	EventPlugin(QObject *parent = nullptr);
	~EventPlugin() override;

	QF_PROPERTY_BOOL_IMPL(e, E, ventOpen)
	QF_PROPERTY_IMPL(QString, e, E, ventDbName)

	/// strange is that 'quickboxDbEvent' just doesn't work without any error
	/// from psql doc: Commonly, the channel name is the same as the name of some table in the database
	/// I guess that channel name cannot contain capital letters to work
	static constexpr auto DBEVENT_NOTIFY_NAME = "quickbox_db_event";

	static constexpr auto DBEVENT_COMPETITOR_COUNTS_CHANGED = "competitorCountsChanged";
	static constexpr auto DBEVENT_CARD_READ = "cardRead";
	static constexpr auto DBEVENT_COMPETITOR_EDITED = "competitorEdited";
	static constexpr auto DBEVENT_COMPETITOR_ADDED = "competitorAdded";
	static constexpr auto DBEVENT_COMPETITOR_DELETED = "competitorDeleted";
	static constexpr auto DBEVENT_RUN_CHANGED = "runChanged";
	static constexpr auto DBEVENT_CARD_PROCESSED_AND_ASSIGNED = "cardProcessedAndAssigned";
	static constexpr auto DBEVENT_PUNCH_RECEIVED = "punchReceived";
	static constexpr auto DBEVENT_REGISTRATIONS_IMPORTED = "registrationsImported";
	static constexpr auto DBEVENT_STAGE_START_CHANGED = "stageStartChanged";
	static constexpr auto DBEVENT_QX_RECCHNG = "qxRecChng";

	Event::AppDbConfig& appDbConfig();
	const Event::AppDbConfig& appDbConfig() const;
	const Event::EventConfig& eventConfig() const;
	int stageCount() const;
	const Event::StageConfig& stageConfig(int stage_id) const;

	Q_SLOT void setCurrentStageId(int stage_id);
	int currentStageId() const;
	Q_SIGNAL void currentStageIdChanged(int current_stage);

	Q_INVOKABLE int stageIdForRun(int run_id) const;

	int stageStartMsec(int stage_id) const;
	QDateTime stageStartDateTime(int stage_id) const;
	//Q_INVOKABLE int currentStageStartMsec();
	int msecToStageStartAM(int si_am_time_sec, int msec = 0, int stage_id = 0) const;

	bool createEvent(const QString &event_name, const EventConfig &event_params);
	void editEvent();
	bool closeEvent();
	bool openEvent(const QString &event_name = QString());
	using ProgressCallback = std::function<void(const QString &msg, int completed, int total)>;
	/// Exports the currently open event to a SQLite database and returns the file content.
	/// Returns empty array on failure, the reason is stored to \a error if it is not null.
	/// \a progress is called before each export step, it is up to the caller to display it.
	/// If \a consistent_snapshot is set, the tables cannot change while they are copied one by one.
	/// On SQL server they are read in a REPEATABLE READ transaction, in single file mode the DB cannot change
	/// while the app does not process events, so \a progress is not called then.
	QByteArray eventQbeData(QString *error = nullptr, const ProgressCallback &progress = {}, bool consistent_snapshot = false);
	void exportEvent_qbe();
	void importEvent_qbe();
	/// Replaces data of the currently open event with event data from SQLite file \a src_file and reopens the event.
	/// Data is imported to a temporary event first, the open event is kept if the import fails.
	bool replaceOpenEventData(const QString &src_file);

	void emitReloadDataRequest() { emit reloadDataRequest(); }
	Q_SIGNAL void reloadDataRequest();

	bool isSqlServerConnected() const { return m_sqlServerConnected; }
	Q_SIGNAL void sqlServerConnectedChanged(bool is_open);

	qf::gui::Action* connectDbAction() const { return m_actConnectDb; }
	qf::gui::Action* createEventAction() const { return m_actCreateEvent; }
	qf::gui::Action* openEventAction() const { return m_actOpenEvent; }

	Q_INVOKABLE void emitDbEvent(const QString &domain, const QVariant &data = QVariant(), bool loopback = true);
	/// emitted only if loopback is not set
	Q_SIGNAL void dbEventNotify(const QString &domain, int connection_id, const QVariant &payload);

	Q_INVOKABLE QString sqlDriverName();

	Q_INVOKABLE QString classNameById(int class_id);

	QString shvApiEventId() const;
	static QString createApiKey(int length);

	QString startListIofXml3FileName(std::optional<int> stage_id = std::nullopt) const;
	QString resultsIofXml3FileName(std::optional<int> stage_id = std::nullopt) const;
	QString fileNameWithStageAndEventName(const QString &fn, std::optional<int> stage_id) const;

	DbSchema* dbSchema();
	static int dbVersion();
	static QString dbVersionString();
	// SQL expression of the classdefs start mode, start mode not set is derived from event discipline and start interval
	QString startModeSqlExpression() const;
	// SQL condition for classdefs of classes with free start, that is without drawn start times
	QString freeStartSqlCondition() const;

	Q_SLOT void onInstalled();

	qf::gui::model::SqlTableModel* registrationsModel();
	const qf::core::utils::Table& registrationsTable();

public:
	ConnectionType connectionType() const;
	bool isSingleUser() const;
private:
	void setSqlServerConnected(bool ok);

	QStringList existingSqlEventNames() const;
	QStringList existingFileEventNames(const QString &dir = QString()) const;

	void connectToSqlServer();
	void saveCurrentStageId(int current_stage);
	void setCurrentStage();
	void onDbEvent(const QString & name, QSqlDriver::NotificationSource source, const QVariant & payload);

	void onDbEventNotify(const QString &domain, int connection_id, const QVariant &data);

	void onRecChng(const qf::core::sql::QxRecChng &recchng, QObject *source);
	void reloadAppDbConfig();

	void onRegistrationsDockVisibleChanged(bool on = true);

	void updateWindowTitle() const;
	void reloadRegistrationsModel();

	//bool runSqlScript(qf::core::sql::Query &q, const QStringList &sql_lines);
	void repairStageStarts(const qf::core::sql::Connection &from_conn, const qf::core::sql::Connection &to_conn);
	bool importEventFromFile(const QString &src_file, const QString &dest_event_name);
	bool convertSqlEvent(const QString &from_event, const QString &to_event);
	void deleteEvent(const QString &event_name);
	QString copyEventSchema(qf::core::sql::Connection &imp_conn, qf::core::sql::Connection &exp_conn, const QString &dest_schema_name);

	void onServiceDockVisibleChanged(bool on = true);
private:
	qf::gui::Action *m_actConnectDb = nullptr;
	qf::gui::Action *m_actEvent = nullptr;
	qf::gui::Action *m_actImport = nullptr;
	qf::gui::Action *m_actExport = nullptr;
	qf::gui::Action *m_actCreateEvent = nullptr;
	qf::gui::Action *m_actOpenEvent = nullptr;
	qf::gui::Action *m_actEditEvent = nullptr;
	qf::gui::Action *m_actSetCurrentStage = nullptr;
	qf::gui::Action *m_actExportEvent_qbe = nullptr;
	qf::gui::Action *m_actImportEvent_qbe = nullptr;
	Event::AppDbConfig m_appDbConfig;
	QTimer *m_reloadAppDbConfigTimer = nullptr;
	bool m_sqlServerConnected = false;
	QMap<int, QString> m_classNameCache;

	qf::gui::framework::DockWidget *m_servicesDockWidget = nullptr;
	qf::gui::framework::DockWidget *m_registrationsDockWidget = nullptr;

	qf::gui::model::SqlTableModel *m_registrationsModel = nullptr;
	qf::core::utils::Table m_registrationsTable;

	DbSchema *m_dbSchema = nullptr;
};

}

#endif // EVENTPLUGIN_H
