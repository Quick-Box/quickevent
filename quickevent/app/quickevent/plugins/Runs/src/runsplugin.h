#ifndef RUNS_RUNSPLUGIN_H
#define RUNS_RUNSPLUGIN_H

#include <quickevent/core/og/timems.h>
#include <quickevent/core/coursedef.h>
#include <quickevent/gui/reportoptionsdialog.h>

#include <qf/gui/framework/plugin.h>

#include <optional>

#include <qf/core/utils.h>
#include <qf/core/utils/table.h>
#include <qf/core/utils/treetable.h>

namespace qf {
	namespace core::utils {
		class Table;
		class TreeTable;
		class TreeTableRow;
	}

	namespace gui {
		class Action;
		namespace framework {
			class PartWidget;
			class DockWidget;
		}
	}
}

namespace qf::core::sql { class QueryBuilder; }

class RunsWidget;

namespace quickevent::core::exporters { class IofResultsDelta; }

namespace Runs {

class RunsPlugin : public qf::gui::framework::Plugin
{
	Q_OBJECT
	//Q_PROPERTY(qf::gui::framework::PartWidget* partWidget READ partWidget FINAL)
	Q_PROPERTY(int selectedStageId READ selectedStageId WRITE setSelectedStageId NOTIFY selectedStageIdChanged)
private:
	typedef qf::gui::framework::Plugin Super;
public:
	static constexpr int UNREAL_TIME_MSEC = quickevent::core::og::TimeMs::UNREAL_TIME_MSEC;
	/// SQL condition (in parentheses) for runs counted as finished, shared by statistics
	static QString finishedSqlCondition() { return QStringLiteral("(runs.finishTimeMs > 0 OR (runs.disqualified AND NOT runs.notCompeting))"); }
	/// Planned start time of a run (SQL expression, needs joined classdefs). Classes without start interval (start by punching the start unit) have the same start time for everybody, so it is NULL for them.
	static QString plannedStartMsSqlExpression() { return QStringLiteral("CASE WHEN NOT (runs.relayId IS NULL AND COALESCE(classdefs.startIntervalMin, 0)=0) THEN runs.startTimeMs END"); }
	/// SQL condition for started runs. A finished runner has started, even without a start time or a corridor entry.
	static QString startedSqlCondition(qint64 started_until_ms) { return QStringLiteral("(%1 OR runs.notStart OR runs.corridorTime IS NOT NULL OR %2<=%3)").arg(finishedSqlCondition(), plannedStartMsSqlExpression()).arg(started_until_ms); }
	/// NULL safe SQL condition for runs without final status yet (not started or on track)
	static QString notFinishedSqlCondition() { return QStringLiteral("(CASE WHEN %1 THEN 1 ELSE 0 END)=0").arg(finishedSqlCondition()); }
	/// NULL safe SQL condition for runs started and not finished yet
	static QString onTrackSqlCondition(qint64 started_until_ms) { return QStringLiteral("(CASE WHEN %1 THEN 1 ELSE 0 END)=1 AND %2").arg(startedSqlCondition(started_until_ms), notFinishedSqlCondition()); }
	/// FROM clause for stage runs statistics, joins competitors, relays, classes and classdefs
	static QString statisticsFromSql() { return QStringLiteral(" FROM runs"
		" LEFT JOIN competitors ON competitors.id=runs.competitorId"
		" LEFT JOIN relays ON relays.id=runs.relayId"
		" LEFT JOIN classes ON classes.id=COALESCE(relays.classId, competitors.classId)"
		" LEFT JOIN classdefs ON classdefs.classId=classes.id AND classdefs.stageId=runs.stageId"); }
	/// runs counted in stage statistics, vacants have no competitor, relay legs have only relayId
	static QString statisticsRunsSqlCondition(int stage_id) { return QStringLiteral("runs.stageId=%1 AND runs.isRunning AND (runs.competitorId IS NOT NULL OR runs.relayId IS NOT NULL)").arg(stage_id); }
	/// IOF XML 3.0 ResultList status: "Snapshot" until every runner is finished (finish time, DNS, DSQ, ...), "Complete" then
	static QString iofResultListStatus(int stage_id);
public:
	RunsPlugin(QObject *parent = nullptr);
	~RunsPlugin() Q_DECL_OVERRIDE;

	QF_PROPERTY_IMPL2(int, s, S, electedStageId, 1)

	RunsWidget *runsWidget() {return m_runsWidget;}

	const qf::core::utils::Table& runnersTable(int stage_id);
	Q_SLOT void clearRunnersTableCache();
	void setCompetitorRunsSiId(int competitor_id, int stage_id, int si_id, bool use_in_next_stages, QObject *source);
	/// appends the note to the competitor note, separated by a comma
	bool appendCompetitorNote(int competitor_id, const QString &note, QObject *source);
	/// sets the corridor time when it is not set yet or the new one is earlier
	bool setRunCorridorTimeIfEarlier(int run_id, const QDateTime &corridor_time, QObject *source);
	/// @param start_time ISO date time, empty clears the start time
	/// @return false when the start time is not valid and nothing was changed
	bool setRunStartTime(int run_id, const QString &start_time, QObject *source);

	struct NotStartedRun
	{
		enum class SharedCard {
			No, ///< card is not shared with another runner in the stage
			TimeMatched, ///< records of the shared card were matched by time to the other runners
			ManualCheck, ///< records of the shared card cannot be matched to runners reliably
		};
		int runId = 0;
		int siId = 0;
		QString className;
		QString competitorName;
		QString registration;
		QVariant startTimeMs;
		SharedCard sharedCard = SharedCard::No;
	};
	/// Which records count as a sign that the runner started
	struct StartEvidence
	{
		bool checkTime = true; ///< runs.checkTimeMs
		bool clearTime = true; ///< runs.clearTimeMs
		bool finishTime = true; ///< runs.finishTimeMs
		bool cardReadout = true; ///< cards
		bool radioPunches = true; ///< punches
		bool backupCheck = true; ///< stationsbackup of check stations
		bool backupClear = true; ///< stationsbackup of clear stations
		bool backupStart = true; ///< stationsbackup of start stations
		bool backupOther = true; ///< stationsbackup of other stations: finish, control or unknown mode

		bool isAnyBackup() const { return backupCheck || backupClear || backupStart || backupOther; }
		bool isAny() const { return checkTime || clearTime || finishTime || cardReadout || radioPunches || isAnyBackup(); }
	};
	/// Running runs in the stage without any of the enabled signs that they started.
	/// Empty class_ids means all classes, class id 0 selects competitors without class.
	/// When more runners share the SI card, records found only by card number are matched to them by start time,
	/// check_before_start_ms is the longest expected time between check and start.
	QList<NotStartedRun> runsWithoutStartEvidence(int stage_id, const QList<int> &class_ids, const StartEvidence &evidence, qint64 check_before_start_ms);
	/// Sets the DNS flag on the runs, returns the number of updated runs.
	int markRunsNotStarted(const QList<int> &run_ids, QObject *source);
private:
	/// Matches records of a shared SI card to runners by time. Returns nullopt when a record belongs to run_id (it started).
	std::optional<NotStartedRun::SharedCard> matchSharedCardRecords(int stage_id, int run_id, int si_id, const StartEvidence &evidence, qint64 check_before_start_ms);
	/// SQL condition on stationsbackup.stationMode selecting the enabled station kinds, empty when all are enabled
	static QString stationBackupModeCondition(const StartEvidence &evidence);
public:

	Q_INVOKABLE int courseForRun(int run_id);
	int courseForRelay(int relay_number, int leg);
	quickevent::core::CourseDef courseCodesForRunId(int run_id);
	quickevent::core::CourseDef courseForCourseId(int course_id);
	static int latlng_distance(double lat1, double lng1, double lat2, double lng2);

	Q_INVOKABLE int cardForRun(int run_id);
	qf::core::utils::TreeTable currentStageResultsTable(const QString &class_filter = QString(), int max_competitors_in_class = 0, bool exclude_disq = false, int max_points = 0);
	Q_INVOKABLE QVariant currentStageResultsTableData(const QString &class_filter, int max_competitors_in_class = 0, bool exclude_disq = false);

	Q_INVOKABLE QVariant stageResultsTableData(int stage_id, const QString &class_filter, int max_competitors_in_class = 0, bool exclude_disq = false);
	qf::core::utils::TreeTable stageResultsTable(int stage_id, const QString &class_filter = QString(), int max_competitors_in_class = 0, bool exclude_disq = false, bool add_laps = false, int max_points = 0, bool apply_result_list_mode = true);

	qf::core::utils::Table nstagesClassResultsTable(int stages_count, int class_id, int places = -1, bool exclude_disq = true, int max_points = 0, int best_results_count = 0);
	qf::core::utils::TreeTable nstagesResultsTable(const QString &class_filter, int stages_count, int places = -1, bool exclude_disq = true);
	qf::core::utils::TreeTable nstagesPointResultsTable(const QString &class_filter, int stages_count, int max_points, int places = -1, bool exclude_disq = true, int best_results_count = 0);
	//Q_INVOKABLE QVariant nstagesResultsTableData(int stages_count, int places = -1, bool exclude_disq = true);
	Q_INVOKABLE void showRunsTable(int stage_id, int class_id, bool show_offrace, const QString &sort_column = QString(), int select_competitor_id = 0);

	Q_INVOKABLE QWidget* createReportOptionsDialog(QWidget *parent = nullptr);

	Q_INVOKABLE bool reloadTimesFromCard(int run_id);

	Q_INVOKABLE QVariantMap editPrintAwardsOptionsInDialog(const QVariantMap &opts);

	bool exportStartListStageIofXml30(int stage_id, const QString &file_name, quickevent::gui::ReportOptionsDialog::VacantsOption vacants_option);
	bool exportStartListCurrentStageCsvSime(const QString &file_name, bool bibs, QString sql_where);
	bool exportStartListCurrentStageTvGraphics(const QString &file_name);

	QVariantList qxExportRunsCsvJson(int stage_id);
	// QString qxExportRunsCsv(int stage_id);

	//bool exportResultsHtmlStage(int stage_id, const QString &file_name);
	Q_INVOKABLE bool exportResultsIofXml30Stage(int stage_id, const QString &file_name);
	Q_INVOKABLE bool exportResultsCsosStage(int stage_id, const QString &file_name);
	Q_INVOKABLE bool exportResultsCsosOverall(int stage_count, const QString &file_name);

	qf::core::sql::QueryBuilder runsQuery(int stage_id, int class_id = 0, bool show_offrace = false, bool only_on_track = false);
	QVariantMap runsRecord(int run_id);

	void computeStageTime(int run_id);
	void setRunsRecord(int run_id, const QVariant &rec);

	qf::core::sql::QueryBuilder startListQuery();
	QVariantMap startListRecord(int run_id);

	/// classes with competitors having rented card in stage
	qf::core::utils::TreeTable competitorsWithCardRentTable(int stage_id);
	qf::core::utils::TreeTable startListClassesTable(int stage_id, const QString &where_expr, const quickevent::gui::ReportOptionsDialog::VacantsOption vacants_option, const quickevent::gui::ReportOptionsDialog::StartTimeFormat start_time_format);
	qf::core::utils::TreeTable startListClubsTable(int stage_id, const quickevent::gui::ReportOptionsDialog::StartTimeFormat start_time_format, const quickevent::gui::ReportOptionsDialog::StartlistOrderFirstBy order_first_by, const QString &where_expr = QString());
	qf::core::utils::TreeTable startListStartersTable(int stage_id, const QString &where_expr, quickevent::gui::ReportOptionsDialog::VacantsOption vacants_option);
	qf::core::utils::TreeTable startListClassesNStagesTable(const int stages_count, const QString &where_expr, const quickevent::gui::ReportOptionsDialog::StartTimeFormat start_time_format);
	qf::core::utils::TreeTable startListClubsNStagesTable(const int stages_count, const quickevent::gui::ReportOptionsDialog::StartTimeFormat start_time_format);

	void editCompetitorOnPunch(int siid) { emit editCompetitorOnPunchRequest(siid); }
	Q_SIGNAL void editCompetitorOnPunchRequest(int siid);
public:
	void report_startListClasses();
	void report_startListClubs();
	void report_startListStarters();
	void report_startListClassesNStages();
	void report_startListClubsNStages();

	void report_resultsClasses();
	void report_resultsForSpeaker();
	void report_resultsAwards();
	void report_resultsNStages();
	void report_resultsNStagesSpeaker();
	void report_nStagesAwards();
	void report_resultsPointsNStagesCondensed();
	void report_resultsPointsNStages();

	void export_startListClassesHtml();
	void export_startListClubsHtml();

	QString export_resultsHtmlStage(bool with_laps = false);
	void export_resultsHtmlStageWithLaps();
	void export_resultsHtmlNStages();
    QString startListStageIofXml30(int stage_id, quickevent::gui::ReportOptionsDialog::VacantsOption vacants_option);
	/// @param delta when set, only results changed since the last committed export are exported (status="Delta"),
	/// empty string is returned when nothing changed
	QString resultsIofXml30Stage(int stage_id, quickevent::core::exporters::IofResultsDelta *delta = nullptr);
	int competitorForRun(int run_id);
	int runForCompetitorStage(int competitor_id, int stage_id);

	static QStringList loadRunsTableHiddenColumns();
	static void saveRunsTableHiddenColumns(const QStringList &hidden_columns);
	static QStringList loadRunsTableColumnOrder();
	static void saveRunsTableColumnOrder(const QStringList &ordered_columns);
private:
	Q_SLOT void onInstalled();

	qf::core::utils::TreeTable addLapsToStageResultsTable(int course_id, const qf::core::utils::TreeTable &class_results);
	void exportResultsHtmlStageWithLaps(const QString &laps_file_name, const qf::core::utils::TreeTable &tt, int stage_id);

	int courseForRun_Classic(int run_id);
	int courseForRun_Relays(int run_id);
	QString getClubAbbrFromName(QString name);

	void writeCSOSHeader(QTextStream &ts) const;
	// adds condition on effective classdefs start mode, classes with Auto mode are filtered by the derived one
	QString addStartModeCondition(const QString &where_expr, const QString &start_mode) const;

	void addStartTimeTextToClass(qf::core::utils::TreeTable &tt2, const qint64 start00_epoch_sec, const quickevent::gui::ReportOptionsDialog::StartTimeFormat start_time_format);
	void addStartTimeTextToClass(qf::core::utils::TreeTable &tt2, const int stages_count, const QVector<qint64> &start00_epoch_sec, const quickevent::gui::ReportOptionsDialog::StartTimeFormat start_time_format);
private:
	qf::gui::framework::PartWidget *m_partWidget = nullptr;
	RunsWidget *m_runsWidget = nullptr;
	qf::core::utils::Table m_runnersTableCache;
	int m_runnersTableCacheStageId = 0;
	qf::gui::framework::DockWidget *m_eventStatisticsDockWidget = nullptr;
	qf::gui::framework::DockWidget *m_qxLateRegistrationsDockWidget = nullptr;
};

}

#endif // RUNS_RUNSPLUGIN_H
