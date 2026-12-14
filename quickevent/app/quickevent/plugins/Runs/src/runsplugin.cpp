#include "runsplugin.h"
#include "shortcuts.h"

#include "runstablemodel.h"
#include "runssettingspage.h"
#include "runswidget.h"
#include "runstabledialogwidget.h"
#include "eventstatisticswidget.h"
#include "printawardsoptionsdialogwidget.h"
#include "services/resultsexporter.h"
#include "partwidget.h"
// #include "../../Competitors/src/competitorwidget.h"
#include "../../CardReader/src/cardreaderplugin.h"
#include "../../Core/src/coreplugin.h"
#include "../../Core/src/widgets/settingsdialog.h"
#include "../../Event/src/eventplugin.h"
#include "../../Event/src/services/qx/qxlateentrieswidget.h"

#include <awarddesigner/awarddesign.h>
#include <awarddesigner/awardtypstrenderer.h>
#include <awarddesigner/awardreportviewwidget.h>

#include <quickevent/core/codedef.h>
#include <quickevent/core/utils.h>
#include <quickevent/core/si/punchrecord.h>
#include <siut/sitask.h>
#include <quickevent/core/runstatus.h>
#include <quickevent/core/classdef.h>
#include <quickevent/core/exporters/iofresultsdelta.h>

#include <qf/gui/framework/application.h>
#include <qf/gui/framework/mainwindow.h>
#include <qf/gui/framework/dockwidget.h>
#include <qf/gui/framework/reportfilecache.h>
#include <qf/gui/action.h>
#include <qf/gui/menubar.h>
#include <qf/gui/dialogs/dialog.h>
#include <qf/gui/dialogs/messagebox.h>
#include <qf/gui/reports/widgets/reportviewwidget.h>

#include <qf/core/log.h>
#include <qf/core/assert.h>
#include <qf/core/sql/query.h>
#include <qf/core/sql/qxsql.h>
#include <qf/core/sql/querybuilder.h>
#include <qf/core/utils/htmlutils.h>
#include <qf/core/utils/table.h>
#include <qf/core/utils/treetable.h>
#include <qf/gui/model/sqltablemodel.h>

#include <QDesktopServices>
#include <QFile>
#include <QInputDialog>
#include <QDir>
#include <QUrl>
#include <QTextStream>
#include <QSqlField>

#include <algorithm>
#include <numbers>
#include <cmath>

namespace qff = qf::gui::framework;
namespace qfu = qf::core::utils;
namespace qfs = qf::core::sql;
using ::PartWidget;
using qff::getPlugin;
using Event::EventPlugin;
// using Competitors::CompetitorsPlugin;
using CardReader::CardReaderPlugin;

namespace Runs {
namespace {
QString datetime_to_string(const QDateTime &dt)
{
	return dt.toTimeZone(QTimeZone::systemTimeZone()).toString(Qt::ISODateWithMs);
}
using quickevent::core::og::quantizeDatetimeMsec;
using quickevent::core::og::quantizeTimeMsec;
using quickevent::core::ClassDef;
using quickevent::core::SharedPosition;
const auto vacant_name_sentinel = QStringLiteral("---");
}
RunsPlugin::RunsPlugin(QObject *parent)
	: Super("Runs", parent)
{
	connect(this, &RunsPlugin::installed, this, &RunsPlugin::onInstalled);
}

RunsPlugin::~RunsPlugin() = default;

const qf::core::utils::Table &RunsPlugin::runnersTable(int stage_id)
{
	if(m_runnersTableCacheStageId != stage_id) {
		bool is_relays = getPlugin<EventPlugin>()->eventConfig().isRelays();
		qfs::QueryBuilder qb;
		qb.select2("competitors", "registration")
				.select("COALESCE(lastName, '') || ' ' || COALESCE(firstName, '') AS competitorName")
				.select2("runs", "id, siId, competitorId, leg")
				.select("runs.id AS runId")
				.select2("classes", "name")
				.from("competitors")
				.joinRestricted("competitors.id", "runs.competitorId", "runs.stageId=" QF_IARG(stage_id), "JOIN")
				.orderBy("classes.name, lastName, firstName");
		if(is_relays) {
			qb.select("relays.number AS startNumber")
					.join("runs.relayId", "relays.id")
					.join("relays.classId", "classes.id");
		}
		else {
			qb.select("competitors.startNumber AS startNumber")
					.join("competitors.classId", "classes.id");
		}
		qf::gui::model::SqlTableModel m;
		m.setQueryBuilder(qb, false);
		m.reload();
		m_runnersTableCache = m.table();

		auto c_nsk = QStringLiteral("competitorNameAscii7");
		m_runnersTableCache.appendColumn(c_nsk, QMetaType::QString);
		int ix_nsk = m_runnersTableCache.fields().fieldIndex(c_nsk);
		int ix_cname = m_runnersTableCache.fields().fieldIndex(QStringLiteral("competitorName"));
		for (int i = 0; i < m_runnersTableCache.rowCount(); ++i) {
			qf::core::utils::TableRow &row_ref = m_runnersTableCache.rowRef(i);
			QString nsk = row_ref.value(ix_cname).toString();
			nsk = QString::fromLatin1(qf::core::Collator::toAscii7(QLocale::Czech, nsk, true));
			row_ref.setValue(ix_nsk, nsk);
		}
		m_runnersTableCacheStageId = stage_id;
	}
	return m_runnersTableCache;
}

void RunsPlugin::clearRunnersTableCache()
{
	//qfInfo() << QF_FUNC_NAME;
	m_runnersTableCacheStageId = 0;
}

void RunsPlugin::setCompetitorRunsSiId(int competitor_id, int stage_id, int si_id, bool use_in_next_stages, QObject *source)
{
	qfs::Query q;
	q.execThrow("SELECT id FROM runs WHERE competitorId=" QF_IARG(competitor_id)
				" AND stageId>=" QF_IARG(stage_id)
				" ORDER BY stageId");
	auto *app = qf::gui::framework::Application::instance();
	QVariantMap rec { {"siId", si_id > 0? QVariant(si_id): QVariant()}, };
	int n = 0;
	while (q.next()) {
		if (n++ == 0 || use_in_next_stages) {
			app->qxSql()->updateRecord("runs", q.value(0).toInt(), rec, source);
		}
	}
}

bool RunsPlugin::appendCompetitorNote(int competitor_id, const QString &note, QObject *source)
{
	auto *qxsql = qf::gui::framework::Application::instance()->qxSql();
	auto rec = qxsql->readRecord("competitors", competitor_id, QStringList{"note"});
	if (!rec.has_value()) {
		qfWarning() << "Cannot append note, competitor not found, id:" << competitor_id;
		return false;
	}
	// readRecord returns lower case field names
	const QString old_note = rec->value("note").toString();
	return qxsql->updateRecord("competitors", competitor_id, QVariantMap{{"note", old_note.isEmpty()? note: old_note + ", " + note}}, source);
}

bool RunsPlugin::setRunCorridorTimeIfEarlier(int run_id, const QDateTime &corridor_time, QObject *source)
{
	// conditional update in SQL, the stored corridorTime format differs between the DB drivers
	qfs::Query q;
	q.prepare("UPDATE runs SET corridorTime=:corridorTime WHERE id=:runId AND (corridorTime IS NULL OR corridorTime > :corridorTime2)", qf::core::Exception::Throw);
	q.bindValue(":runId", run_id);
	q.bindValue(":corridorTime", corridor_time);
	q.bindValue(":corridorTime2", corridor_time);
	q.exec(qf::core::Exception::Throw);
	if (q.numRowsAffected() == 0) {
		return false;
	}
	qf::gui::framework::Application::instance()->qxSql()->emitRecUpdated("runs", run_id, QVariantMap{{"corridorTime", corridor_time}}, source);
	return true;
}

bool RunsPlugin::setRunStartTime(int run_id, const QString &start_time, QObject *source)
{
	QVariant start_time_ms; // NULL
	if (!start_time.isEmpty()) {
		const QDateTime dt = QDateTime::fromString(start_time, Qt::ISODate);
		if (!dt.isValid()) {
			qfWarning() << tr("Start time of the run %1 is not valid, not set: %2").arg(run_id).arg(start_time);
			return false;
		}
		const int stage_id = getPlugin<EventPlugin>()->stageIdForRun(run_id);
		start_time_ms = static_cast<int>(getPlugin<EventPlugin>()->stageStartDateTime(stage_id).msecsTo(dt));
	}
	qf::gui::framework::Application::instance()->qxSql()->updateRecord("runs", run_id, QVariantMap{{"startTimeMs", start_time_ms}}, source);
	return true;
}

void RunsPlugin::onInstalled()
{
	qfLogFuncFrame();
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	auto [part_widget, runs_widget] = qff::initPluginWidget<RunsWidget, PartWidget>(tr("&Runs"), featureId(), Shortcuts::ModuleRuns);
	m_partWidget = part_widget;
	m_runsWidget = runs_widget;
	getPlugin<Core::CorePlugin>()->settingsDialog()->addPage(new RunsSettingsPage());

	//connect(getPlugin<CompetitorsPlugin>(), &CompetitorsPlugin::competitorEdited, this, &RunsPlugin::clearRunnersTableCache);
	connect(getPlugin<EventPlugin>(), &Event::EventPlugin::dbEventNotify, this, [this](const QString &domain, const QVariant &payload) {
		Q_UNUSED(payload)
		if(domain == QLatin1String(Event::EventPlugin::DBEVENT_COMPETITOR_EDITED)) {
			clearRunnersTableCache();
		}
	}, Qt::QueuedConnection);

	{
		auto *dw = new qff::DockWidget(nullptr);
		dw->setObjectName("eventStatisticsDockWidget");
		dw->setPersistentSettingsId("Runs/eventStatistics");
		dw->setWindowTitle(tr("Event statistics"));
		auto *ew = new EventStatisticsWidget();
		dw->setWidget(ew);
		fwk->addDockWidget(Qt::RightDockWidgetArea, dw);
		dw->hide();

		connect(dw, &qff::DockWidget::visibilityChanged, ew, &EventStatisticsWidget::onVisibleChanged);

		auto *a = dw->toggleViewAction();
		a->setShortcut(Shortcuts::EventStatistics);
		fwk->menuBar()->actionForPath("view")->addActionInto(a);

		m_eventStatisticsDockWidget = dw;
	}
	{
		auto *dw = new qff::DockWidget(nullptr);
		dw->setObjectName("qxLateEntriesDockWidget");
		dw->setPersistentSettingsId("Runs/qxLateEntries");
		dw->setWindowTitle(tr("Late entries"));
		auto *ew = new Event::services::qx::QxLateEntriesWidget();
		dw->setWidget(ew);
		fwk->addDockWidget(Qt::RightDockWidgetArea, dw);
		dw->hide();

		connect(dw, &qff::DockWidget::visibilityChanged, ew, &Event::services::qx::QxLateEntriesWidget::onVisibleChanged);

		auto *a = dw->toggleViewAction();
		a->setShortcut(Shortcuts::LateEntries);
		fwk->menuBar()->actionForPath("view")->addActionInto(a);

		m_qxLateRegistrationsDockWidget = dw;
	}

	auto *results_exporter = new services::ResultsExporter(this);
	Event::services::Service::addService(results_exporter);
}

QString RunsPlugin::stationBackupModeCondition(const StartEvidence &evidence)
{
	using M = siut::SiStationMode;
	auto codes = [](std::initializer_list<int> modes) {
		QStringList ret;
		for(int m : modes)
			ret << QString::number(m);
		return ret;
	};
	const QStringList check_modes = codes({M::Check});
	const QStringList clear_modes = codes({M::Clear, M::ClearOld});
	const QStringList start_modes = codes({M::Start, M::StartTrigger, M::BeaconStart});
	if(evidence.backupCheck && evidence.backupClear && evidence.backupStart && evidence.backupOther)
		return {};
	QStringList conds;
	if(evidence.backupCheck)
		conds << "stationsbackup.stationMode IN (" + check_modes.join(',') + ")";
	if(evidence.backupClear)
		conds << "stationsbackup.stationMode IN (" + clear_modes.join(',') + ")";
	if(evidence.backupStart)
		conds << "stationsbackup.stationMode IN (" + start_modes.join(',') + ")";
	if(evidence.backupOther) {
		// finish, control and records saved before the station mode was known
		conds << "stationsbackup.stationMode IS NULL OR stationsbackup.stationMode NOT IN ("
				 + (check_modes + clear_modes + start_modes).join(',') + ")";
	}
	if(conds.isEmpty())
		return QStringLiteral("0=1");
	return "(" + conds.join(" OR ") + ")";
}

QList<RunsPlugin::NotStartedRun> RunsPlugin::runsWithoutStartEvidence(int stage_id, const QList<int> &class_ids, const StartEvidence &evidence, qint64 check_before_start_ms)
{
	// Each condition below is a sign that the runner started.
	// Cards and punches without assigned run are matched by SI card number.
	auto record_exists_for_run = [](const QString &table) {
		qfs::QueryBuilder sub;
		sub.select("1").from(table)
				.where(table + ".stageId=runs.stageId")
				.where(QStringLiteral("(%1.runId=runs.id OR (COALESCE(%1.runId, 0)=0 AND %1.siId=runs.siId))").arg(table));
		return "EXISTS (" + sub.toString() + ")";
	};
	const QString has_check = QStringLiteral("runs.checkTimeMs IS NOT NULL");
	const QString has_clear = QStringLiteral("runs.clearTimeMs IS NOT NULL");
	const QString has_finish = QStringLiteral("COALESCE(runs.finishTimeMs, 0)<>0");
	// statuses given at or after the finish, notCompeting is set before the race and says nothing about the start
	const QString has_status_not_ok = QStringLiteral("(runs.misPunch OR runs.badCheck OR runs.notFinish OR runs.overTime OR runs.disqualifiedByOrganizer)");
	const QString has_assigned_card_readout = QStringLiteral("EXISTS (SELECT 1 FROM cards WHERE cards.runId=runs.id)");
	const QString has_card_readout = record_exists_for_run(QStringLiteral("cards"));
	const QString has_punch = record_exists_for_run(QStringLiteral("punches"));
	const QString has_station_backup = [&evidence] {
		qfs::QueryBuilder sub;
		sub.select("1").from("stationsbackup")
				.where("stationsbackup.stageId=runs.stageId")
				.where("stationsbackup.siId=runs.siId");
		const QString mode_cond = stationBackupModeCondition(evidence);
		if(!mode_cond.isEmpty())
			sub.where(mode_cond);
		return "EXISTS (" + sub.toString() + ")";
	}();
	// Another running runner has the same SI card in this stage.
	// Records found by card number cannot be trusted then, they are matched by time later.
	const QString is_card_shared = QStringLiteral("(runs.siId>0 AND EXISTS (SELECT 1 FROM runs AS sharers"
		" WHERE sharers.stageId=runs.stageId AND sharers.siId=runs.siId AND sharers.id<>runs.id AND sharers.isRunning))");

	auto not_ = [](const QString &cond) { return "NOT (" + cond + ")"; };

	// signs which belong to the run for sure
	QStringList trusted_signs;
	if(evidence.finishTime)
		trusted_signs << has_finish;
	if(evidence.statusNotOk)
		trusted_signs << has_status_not_ok;
	if(evidence.cardReadout)
		trusted_signs << has_assigned_card_readout;
	// signs found by SI card number, or copied by card number from station backup
	QStringList card_signs;
	if(evidence.checkTime)
		card_signs << has_check;
	if(evidence.clearTime)
		card_signs << has_clear;
	if(evidence.cardReadout)
		card_signs << has_card_readout;
	if(evidence.radioPunches)
		card_signs << has_punch;
	if(evidence.isAnyBackup())
		card_signs << has_station_backup;

	qfs::QueryBuilder qb;
	qb.select2("runs", "id, siId, startTimeMs")
			.select2("competitors", "lastName, firstName, registration")
			.select2("classes", "name")
			.select("CASE WHEN " + is_card_shared + " THEN 1 ELSE 0 END AS cardShared")
			.from("runs")
			.join("runs.competitorId", "competitors.id", qfs::QueryBuilder::INNER_JOIN)
			.join("competitors.classId", "classes.id")
			.where("runs.stageId=" QF_IARG(stage_id))
			.where("runs.isRunning")
			.where("NOT runs.notStart")
			.orderBy("classes.name, competitors.lastName, competitors.firstName");
	for(const auto &sign : trusted_signs)
		qb.where(not_(sign));
	if(!card_signs.isEmpty()) {
		QStringList no_card_signs;
		for(const auto &sign : card_signs)
			no_card_signs << not_(sign);
		qb.where(is_card_shared + " OR (" + no_card_signs.join(" AND ") + ")");
	}
	if(!class_ids.isEmpty()) {
		QStringList ids;
		for(int id : class_ids)
			ids << QString::number(id);
		// class id 0 stands for competitors without class
		qb.where(QStringLiteral("COALESCE(competitors.classId, 0) IN (%1)").arg(ids.join(',')));
	}

	QList<NotStartedRun> ret;
	qfs::Query q;
	q.execThrow(qb.toString());
	while(q.next()) {
		NotStartedRun r;
		r.runId = q.value("runs.id").toInt();
		r.siId = q.value("runs.siId").toInt();
		r.startTimeMs = q.value("runs.startTimeMs");
		r.className = q.value("classes.name").toString();
		r.competitorName = q.value("competitors.lastName").toString() + ' ' + q.value("competitors.firstName").toString();
		r.registration = q.value("competitors.registration").toString();
		if(q.value("cardShared").toBool() && !card_signs.isEmpty()) {
			auto shared_card = matchSharedCardRecords(stage_id, r.runId, r.siId, evidence, check_before_start_ms);
			if(!shared_card)
				continue; // a record of the shared card belongs to this runner
			r.sharedCard = *shared_card;
		}
		ret << r;
	}
	return ret;
}

std::optional<RunsPlugin::NotStartedRun::SharedCard> RunsPlugin::matchSharedCardRecords(int stage_id, int run_id, int si_id, const StartEvidence &evidence, qint64 check_before_start_ms)
{
	using SharedCard = NotStartedRun::SharedCard;
	static constexpr int DOUBT = -1;

	// Runners sharing the card ordered by start. A record belongs to the runner with the latest start
	// such that the record is not more than check_before_start_ms before it:
	// runner i owns times in [start(i) - check_before_start_ms, start(i+1) - check_before_start_ms)
	struct Sharer { int runId; qint64 startMs; };
	QList<Sharer> sharers;
	bool all_starts_known = true;
	qfs::Query q;
	q.execThrow("SELECT id, startTimeMs FROM runs WHERE stageId=" QF_IARG(stage_id) " AND siId=" QF_IARG(si_id)
				" AND isRunning ORDER BY startTimeMs");
	while(q.next()) {
		if(q.value(1).isNull())
			all_starts_known = false;
		sharers << Sharer{q.value(0).toInt(), q.value(1).toLongLong()};
	}
	auto owner_of_time = [&](std::optional<qint64> time_ms) -> int {
		if(!time_ms || !all_starts_known || sharers.isEmpty())
			return DOUBT;
		qsizetype ix = -1;
		for(qsizetype i = 0; i < sharers.size(); i++) {
			if(sharers[i].startMs - check_before_start_ms <= *time_ms)
				ix = i;
		}
		if(ix < 0)
			return DOUBT; // too early for every runner
		// starts closer than the check window cannot be told apart
		if(ix + 1 < sharers.size() && sharers[ix + 1].startMs - sharers[ix].startMs < check_before_start_ms)
			return DOUBT;
		if(ix > 0 && sharers[ix].startMs - sharers[ix - 1].startMs < check_before_start_ms)
			return DOUBT;
		return sharers[ix].runId;
	};

	// Owner of each record found by card number, a record with more times must agree on one owner.
	QList<int> record_owners;
	auto add_record = [&](const QList<std::optional<qint64>> &times) {
		int owner = 0;
		for(const auto &t : times) {
			int o = owner_of_time(t);
			if(o == DOUBT || (owner != 0 && o != owner)) {
				owner = DOUBT;
				break;
			}
			owner = o;
		}
		record_owners << (owner == 0? DOUBT: owner);
	};
	auto *event_plugin = getPlugin<EventPlugin>();
	auto card_time_ms = [&](const QVariant &si_time_sec) -> std::optional<qint64> {
		if(si_time_sec.isNull() || si_time_sec.toInt() == 0xEEEE)
			return {};
		return event_plugin->msecToStageStartAM(si_time_sec.toInt(), 0, stage_id);
	};

	// check and clear times can be copied from another runner by station backup import
	for(const auto &[enabled, field] : {std::pair{evidence.checkTime, "checkTimeMs"}, std::pair{evidence.clearTime, "clearTimeMs"}}) {
		if(!enabled)
			continue;
		q.execThrow(QStringLiteral("SELECT %1 FROM runs WHERE id=%2 AND %1 IS NOT NULL").arg(field).arg(run_id));
		if(q.next())
			add_record({q.value(0).toLongLong()});
	}

	if(evidence.isAnyBackup()) {
		const QDateTime stage_start = event_plugin->stageStartDateTime(stage_id);
		QString qs = "SELECT punchDateTime FROM stationsbackup WHERE stageId=" QF_IARG(stage_id) " AND siId=" QF_IARG(si_id);
		const QString mode_cond = stationBackupModeCondition(evidence);
		if(!mode_cond.isEmpty())
			qs += " AND " + mode_cond;
		q.execThrow(qs);
		while(q.next()) {
			QDateTime dt = q.value(0).toDateTime();
			add_record({dt.isValid()? std::optional<qint64>(stage_start.msecsTo(dt)): std::nullopt});
		}
	}

	// readouts assigned to other runners are trusted, the card reader matches them by time already
	if(evidence.cardReadout) {
		q.execThrow("SELECT checkTime, startTime, finishTime FROM cards WHERE stageId=" QF_IARG(stage_id) " AND siId=" QF_IARG(si_id)
					" AND COALESCE(runId, 0)=0");
		while(q.next()) {
			QList<std::optional<qint64>> times;
			for(int i = 0; i < 3; i++) {
				if(auto t = card_time_ms(q.value(i)))
					times << t;
			}
			if(times.isEmpty())
				times << std::nullopt;
			add_record(times);
		}
	}

	// radio punches are assigned to the first runner with the card, so their run id is not trusted
	if(evidence.radioPunches) {
		q.execThrow("SELECT timeMs FROM punches WHERE stageId=" QF_IARG(stage_id) " AND siId=" QF_IARG(si_id));
		while(q.next())
			add_record({q.value(0).isNull()? std::nullopt: std::optional<qint64>(q.value(0).toLongLong())});
	}

	if(record_owners.contains(run_id))
		return std::nullopt;
	if(record_owners.contains(DOUBT))
		return SharedCard::ManualCheck;
	return SharedCard::TimeMatched;
}

int RunsPlugin::markRunsNotStarted(const QList<int> &run_ids, QObject *source)
{
	auto *app = qf::gui::framework::Application::instance();
	const QVariantMap rec { {"notStart", true}, };
	int n = 0;
	for(int run_id : run_ids) {
		if(app->qxSql()->updateRecord("runs", run_id, rec, source))
			n++;
	}
	return n;
}

int RunsPlugin::courseForRun(int run_id)
{
	// TODO: implementation should be dependend on event type and exposed to QML
	// see: CardCheck pattern
	bool is_relays = getPlugin<EventPlugin>()->eventConfig().isRelays();
	if(is_relays) {
		return courseForRun_Relays(run_id);
	}
	return courseForRun_Classic(run_id);
}
int RunsPlugin::latlng_distance(double lat1, double lng1, double lat2, double lng2)
{
	/// http://www.movable-type.co.uk/scripts/latlong.html
	if(qFuzzyIsNull(lng2 - lng1) && qFuzzyIsNull(lat2 - lat1))
		return 0;
	auto deg2rad = [](double deg) {
		static constexpr double PI = std::numbers::pi;
		return deg * PI / 180;
	};
	lat1 = deg2rad(lat1);
	lat2 = deg2rad(lat2);
	lng1 = deg2rad(lng1);
	lng2 = deg2rad(lng2);
	double x = (lng2 - lng1) * std::cos((lat1 + lat2) / 2);
	double y = (lat2 - lat1);
	static constexpr double R = 6371000;
	double d = std::sqrt(x*x + y*y) * R;
	return static_cast<int>(std::ceil(d));
}
quickevent::core::CourseDef RunsPlugin::courseCodesForRunId(int run_id)
{
	qfLogFuncFrame() << "run id:" << run_id;
	if(run_id <= 0) {
		qfError() << "Run ID == 0";
		return QVariantMap();
	}
	int course_id = courseForRun(run_id);
	return courseForCourseId(course_id);
}

quickevent::core::CourseDef RunsPlugin::courseForCourseId(int course_id)
{
	qfLogFuncFrame() << "course id:" << course_id;
	quickevent::core::CourseDef ret;
	if(course_id <= 0) {
		qfError() << "Course ID == 0";
		return ret;
	}
	{
		qfs::QueryBuilder qb;
		qb.select2("courses", "*")
				.from("courses")
				.where("courses.id=" QF_IARG(course_id));
		qfs::Query q;
		q.exec(qb.toString(), qf::core::Exception::Throw);
		if(!q.next()) {
			// dangling runs.courseId must not produce a course without controls checked as OK
			qfError() << "Course ID:" << course_id << "does not exist";
			return ret;
		}
		ret = q.values();
	}
	quickevent::core::CodeDef start_code;
	QVariantList codes;
	quickevent::core::CodeDef finish_code;
	{
		qfs::QueryBuilder qb;
		qb.select2("coursecodes", "position")
				.select2("codes", "*")
				.from("coursecodes")
				.join("coursecodes.codeId", "codes.id")
				.where("coursecodes.courseId=" QF_IARG(course_id))
				.orderBy("coursecodes.position");
		qfs::Query q;
		//qfWarning() << qb.toString();
		q.exec(qb.toString(), qf::core::Exception::Throw);
		while (q.next()) {
			quickevent::core::CodeDef cd(q.values());
			quickevent::core::CodeDef::Type control_type = cd.type();
			if(control_type == quickevent::core::CodeDef::Type::Start) {
				start_code = cd;
			}
			else if(control_type == quickevent::core::CodeDef::Type::Finish) {
				finish_code = cd;
			}
			else if(control_type == quickevent::core::CodeDef::Type::Control) {
				codes << cd;
			}
		}
	}

	if (finish_code.code() < quickevent::core::CodeDef::FINISH_PUNCH_CODE)
		finish_code.setCode(quickevent::core::CodeDef::FINISH_PUNCH_CODE);

	/*if(including_distance)*/
	{
		//int course_len = 0;
		quickevent::core::CodeDef prev_cd = start_code;
		for (int i = 0; i < codes.count(); ++i) {
			quickevent::core::CodeDef cd(codes[i].toMap());
			int d = latlng_distance(prev_cd.latitude(), prev_cd.longitude(), cd.latitude(), cd.longitude());
			//course_len += d;
			cd.setDistance(d);
			codes[i] = cd;
			qfDebug() << "pos:" << (i+1) << prev_cd.toString() << "-->" << cd.toString() << "distance:" << d;
			prev_cd = cd;
		}
		{
			int d = latlng_distance(prev_cd.latitude(), prev_cd.longitude(), finish_code.latitude(), finish_code.longitude());
			//course_len += d;
			qfDebug() << "finish distance:" << d;
			finish_code.setDistance(d);
		}
		//qfDebug() << "course len:" << course_len;
	}
	ret.setCodes(codes);
	ret.setStartCode(start_code);
	ret.setFinishCode(finish_code);
	return ret;
}

int RunsPlugin::courseForRun_Classic(int run_id)
{
	qfs::QueryBuilder qb;
	qb.select("classdefs.courseId AS implicitCourseId")
			.select("runs.courseId AS explicitCourseId")
			.from("runs")
			.join("runs.competitorId", "competitors.id")
			.joinRestricted("competitors.classId", "classdefs.classId", "classdefs.stageId=runs.stageId")
			.where("runs.id=" QF_IARG(run_id));
	qfs::Query q;
	q.exec(qb.toString(), qf::core::Exception::Throw);
	int cnt = 0;
	int ret = 0;
	while (q.next()) {
		if(cnt > 0) {
			qfError() << "more courses found for run_id:" << run_id;
			return 0;
		}
		auto implicit_course_id = q.value("implicitCourseId").toInt();
		auto explicit_course_id = q.value("explicitCourseId").toInt();
		ret = explicit_course_id > 0 ? explicit_course_id : implicit_course_id;
		cnt++;
	}
	return ret;
}

int RunsPlugin::courseForRun_Relays(int run_id)
{
	int ret = 0;
	qfs::QueryBuilder qb;
	qb.select2("relays", "number")
			.select2("runs", "leg")
			.from("runs")
			.join("runs.relayId", "relays.id")
			.where("runs.id=" QF_IARG(run_id));
	qfs::Query q;
	q.exec(qb.toString(), qf::core::Exception::Throw);
	if(q.next()) {
		int relay_num = q.value("number").toInt();
		int leg = q.value("leg").toInt();
		ret = courseForRelay(relay_num, leg);
	}
	else {
		qfError() << "Cannot find relays record for run id:" << run_id;
	}
	return ret;
}

int RunsPlugin::courseForRelay(int relay_number, int leg)
{
	int ret = 0;
	auto q = qfs::Query::fromExec(QStringLiteral("SELECT id FROM courses WHERE name='%1.%2'").arg(relay_number).arg(leg));
	int cnt = 0;
	while (q.next()) {
		if(cnt > 0) {
			qfError() << "more courses found for relay:" << relay_number << "leg:" << leg;
			return 0;
		}
		ret = q.value(0).toInt();
		cnt++;
	}
	if(!ret)
		qfWarning() << "Cannot find course for relay:" << relay_number << "leg:" << leg;
	return ret;
}

void RunsPlugin::showRunsTable(int stage_id, int class_id, bool show_offrace, const QString &sort_column, int select_competitor_id)
{
	auto *w = new RunsTableDialogWidget();
	w->reload(stage_id, class_id, show_offrace, sort_column, select_competitor_id);
	qf::gui::dialogs::Dialog dlg(this->m_partWidget);
	//dlg.setButtons(QDialogButtonBox::Cancel);
	dlg.setCentralWidget(w);
	dlg.exec();
}

QWidget* RunsPlugin::createReportOptionsDialog(QWidget *parent)
{
	if(!parent) {
		qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
		parent = fwk;
	}
	auto *ret = new quickevent::gui::ReportOptionsDialog(getPlugin<EventPlugin>()->stageCount(), parent);
	ret->loadPersistentSettings();
	return ret;
}

bool RunsPlugin::reloadTimesFromCard(int run_id)
{
	int card_id = cardForRun(run_id);
	return getPlugin<CardReaderPlugin>()->reloadTimesFromCard(card_id, run_id);
}

int RunsPlugin::cardForRun(int run_id)
{
	qfLogFuncFrame() << "run id:" << run_id;
	//QF_TIME_SCOPE("reloadTimesFromCard()");
	if(!run_id)
		return 0;
	int card_id = 0;
	{
		qf::core::sql::Query q;
		if(q.exec("SELECT id FROM cards WHERE runId=" QF_IARG(run_id) " ORDER BY runIdAssignTS DESC LIMIT 1")) {
			if(q.next()) {
				card_id = q.value(0).toInt();
			}
			else {
				qfWarning() << "Cannot find card record for run id:" << run_id;
			}
		}
	}
	return card_id;
}

int RunsPlugin::competitorForRun(int run_id)
{
	qfLogFuncFrame() << "run id:" << run_id;
	//QF_TIME_SCOPE("reloadTimesFromCard()");
	if(!run_id)
		return 0;
	int competitor_id = 0;
	{
		qf::core::sql::Query q;
		if(q.exec("SELECT competitorId FROM runs WHERE id=" QF_IARG(run_id))) {
			if(q.next()) {
				competitor_id = q.value(0).toInt();
			}
			else {
				qfWarning() << "Cannot find commpetitor record for run id:" << run_id;
			}
		}
	}
	return competitor_id;
}

int RunsPlugin::runForCompetitorStage(int competitor_id, int stage_id)
{
	qfLogFuncFrame() << "competitor id:" << competitor_id << "stage id:" << stage_id;
	if(!competitor_id)
		return 0;

	int run_id = 0;
	{
		qf::core::sql::Query q;
		if(q.exec("SELECT runs.id "
		   "FROM runs "
		   "INNER JOIN competitors ON competitors.id = runs.competitorId "
		   "WHERE competitors.id=" QF_IARG(competitor_id) " AND runs.stageId=" QF_IARG(stage_id))) {
			if(q.next()) {
				run_id = q.value(0).toInt();
			}
			else {
				qfWarning() << "Cannot find run id record for competitor id:" << competitor_id << "and stage id:" << stage_id;
			}
		}
	}
	return run_id;
}

QVariantList RunsPlugin::qxExportRunsCsvJson(int stage_id)
{
	QVariantList csv;
	auto append_list = [&csv](QVariantList lst) {
		csv.insert(csv.size(), lst);
	};
	enum Column {run_id = 0, class_name, registration, si_id, first_name, last_name, start_time, check_time, finish_time, status, COUNT};
	constexpr std::array<const char*, Column::COUNT> colNames = {
		"run_id", "class_name", "registration", "si_id", "first_name", "last_name", "start_time", "check_time", "finish_time", "status"
	};
	auto col_name = [&colNames](Column col) { return colNames.at(col); };
	{
		QVariantList cols;
		for (auto i = 0; i < COUNT; ++i) {
			cols << col_name(static_cast<Column>(i));
		}
		append_list(cols);
	}
	QDateTime start00 = getPlugin<EventPlugin>()->stageStartDateTime(stage_id);
	auto msec_to_date_time = [start00](const QVariant &msec) {
		if (msec.isNull()) {
			return QVariant();
		}
		auto dt = start00.addMSecs(msec.toInt());
		return QVariant::fromValue(dt);
	};
	qfs::QueryBuilder qb;
	qb.select2("runs", "*")
			.select2("competitors", "registration, licence, lastName, firstName")
			.select2("classes", "name")
			.from("runs")
			.innerJoinRestricted("runs.competitorId", "competitors.id", "runs.stageId=" QF_IARG(stage_id) " AND runs.isRunning")
			.join("competitors.classId", "classes.id");
	qfs::Query q;
	q.execThrow(qb.toString());
	while (q.next()) {
		QVariantList rec(COUNT);
		rec[run_id] = q.value("runs.id");
		rec[class_name] = q.value("classes.name");
		rec[registration] = q.value("registration");
		rec[si_id] = q.value("runs.siId");
		rec[first_name] = q.value("firstName");
		rec[last_name] = q.value("lastName");
		rec[start_time] = msec_to_date_time(q.value("startTimeMs"));
		rec[check_time] = msec_to_date_time(q.value("checkTimeMs"));
		rec[finish_time] = msec_to_date_time(q.value("finishTimeMs"));
		auto run_status = quickevent::core::RunStatus::fromQuery(q);
		rec[status] = run_status.toHtmlExportString();
		append_list(rec);
	}
	return csv;
}
/*
QString RunsPlugin::qxExportRunsCsv(int stage_id)
{
	QString csv;
	auto append_list = [&csv](QVariantList lst) {
		auto enc_csv = [](const QVariant &val) {
			if (val.userType() == qMetaTypeId<QString>()) {
				auto s = val.toString();
				s.replace('"', "\"\"");
				if (s.contains(',')) {
					s = '"' + s + '"';
				}
				return s;
			}
			return val.toString();
		};
		QStringList rowstr;
		for (const auto &cell : lst) {
			rowstr << enc_csv(cell);
		}
		csv += rowstr.join(',') + '\n';
	};
	enum Column {run_id = 0, class_name, registration, si_id, first_name, last_name, start_time, check_time, finish_time, status, COUNT};
	constexpr std::array<const char*, Column::COUNT> colNames = {
		"run_id", "class_name", "registration", "si_id", "first_name", "last_name", "start_time", "check_time", "finish_time", "status"
	};
	auto col_name = [&colNames](Column col) { return colNames.at(col); };
	{
		QVariantList cols;
		for (auto i = 0; i < COUNT; ++i) {
			cols << col_name(static_cast<Column>(i));
		}
		append_list(cols);
	}
	QDateTime start00 = getPlugin<EventPlugin>()->stageStartDateTime(stage_id);
	auto msec_to_date_time = [start00](const QVariant &msec) {
		if (msec.isNull()) {
			return msec;
		}
		auto dt = start00.addMSecs(msec.toInt());
		return QVariant::fromValue(dt);
	};
	qfs::QueryBuilder qb;
	qb.select2("runs", "*")
			.select2("competitors", "registration, licence, lastName, firstName")
			.select2("classes", "name")
			.from("runs")
			.innerJoinRestricted("runs.competitorId", "competitors.id", "runs.stageId=" QF_IARG(stage_id) " AND runs.isRunning")
			.join("competitors.classId", "classes.id");
	qfs::Query q;
	q.execThrow(qb.toString());
	while (q.next()) {
		QVariantList rec(COUNT);
		rec[run_id] = q.value("runs.id");
		rec[class_name] = q.value("classes.name");
		rec[registration] = q.value("registration");
		rec[si_id] = q.value("runs.siId");
		rec[first_name] = q.value("firstName");
		rec[last_name] = q.value("lastName");
		rec[start_time] = msec_to_date_time(q.value("startTimeMs"));
		rec[check_time] = msec_to_date_time(q.value("checkTimeMs"));
		rec[finish_time] = msec_to_date_time(q.value("finishTimeMs"));
		auto run_status = quickevent::core::RunStatus::fromQuery(q);
		rec[status] = run_status.toHtmlExportString();
		append_list(rec);
	}

	return csv;
}
*/
qf::core::utils::Table RunsPlugin::nstagesClassResultsTable(
		int stages_count,
		int class_id,
		int places,
		bool exclude_disq,
		int max_points,
		int best_results_count
)
{
	qfs::QueryBuilder qb;
	qb.select2("competitors", "id, registration, licence")
			.select2("clubs","name, abbr")
			.select("COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '') AS competitorName")
			.from("competitors")
			.join("LEFT JOIN clubs ON substr(competitors.registration, 1, 3) = clubs.abbr")
			.where("competitors.classId=" QF_IARG(class_id));
	for (int stage_id = 1; stage_id <= stages_count; ++stage_id) {
		//qb.select("0 AS runId" QF_IARG(stage_id));
		qb.select(QF_IARG(UNREAL_TIME_MSEC) " AS timeMs" QF_IARG(stage_id));
		qb.select("'' AS pos" QF_IARG(stage_id));
		qb.select("0 AS points" QF_IARG(stage_id));
		qb.select("false AS dropped" QF_IARG(stage_id));
	}
	qb.select(QF_IARG(UNREAL_TIME_MSEC) " AS timeMs");
	qb.select(QF_IARG(UNREAL_TIME_MSEC) " AS timeLossMs");
	qb.select("'' AS pos");
	qb.select("0 AS points");
	qb.select("0 AS pointsLoss");
	qf::gui::model::SqlTableModel mod;
	mod.setQueryBuilder(qb, false);
	mod.reload();
	QMap<int, int> competitor_id_to_row;
	for (int j = 0; j < mod.rowCount(); ++j) {
		competitor_id_to_row[mod.value(j, "competitors.id").toInt()] = j;
	}
	QMap<int, int> stage_to_best_time;
	const auto time_precision = quickevent::core::og::TimeMs::defaultTimeMeasurementPrecision();
	for (int stage_id = 1; stage_id <= stages_count; ++stage_id) {
		qfs::QueryBuilder qb;
		qb.select2("runs", "competitorId, timeMs, notCompeting, disqualified")
				.from("competitors")
				.joinRestricted("competitors.id", "runs.competitorId", "runs.stageId=" QF_IARG(stage_id) " AND runs.isRunning AND runs.finishTimeMs>0 AND (runs.timeMs>0 OR runs.disqualified)", "JOIN")
				.where("competitors.classId=" QF_IARG(class_id))
				.orderBy("runs.notCompeting, runs.disqualified, runs.timeMs");
		qfs::Query q;
		q.exec(qb.toString());
		int pos = 0;
		SharedPosition shared_pos;
		int best_time = UNREAL_TIME_MSEC;
		while (q.next()) {
			++pos;
			int competitor_id = q.value("competitorId").toInt();
			int row_ix = competitor_id_to_row.value(competitor_id, -1);
			QF_ASSERT(row_ix >= 0, "Bad row index!", continue);
			auto not_competing = q.value("notCompeting").toBool();
			auto disqualified = q.value("disqualified").toBool();
			int time_ms = quantizeTimeMsec(q.value("timeMs").toInt(), time_precision);
			QString p = QString::number(shared_pos.next(pos, time_ms));
			if(not_competing)
				p = "N";
			else if(disqualified)
				p = "D";
			if (!not_competing && !disqualified && time_ms > 0) {
				best_time = std::min(best_time, time_ms);
			}
			mod.setValue(row_ix, QString("pos%1").arg(stage_id), p);
			mod.setValue(row_ix, QString("timeMs%1").arg(stage_id), time_ms);
		}
		stage_to_best_time[stage_id] = best_time;
	}
	for (int j = 0; j < mod.rowCount(); ++j) {
		int sum_time_ms = 0;
		int sum_points = 0;
		QVector<std::pair<int, int>> stage_points_list; // (points, 1-based stage_id)
		for (int stage_id = 1; stage_id <= stages_count; ++stage_id) {
			int stage_time_ms = mod.value(j, QString("timeMs%1").arg(stage_id)).toInt();
			QString pos_str = mod.value(j, QString("pos%1").arg(stage_id)).toString();
			int pos = pos_str.toInt();
			if(pos > 0 && stage_time_ms < UNREAL_TIME_MSEC && sum_time_ms < UNREAL_TIME_MSEC) {
				sum_time_ms += stage_time_ms;
			} else {
				sum_time_ms = UNREAL_TIME_MSEC;
			}
			if (max_points > 0) {
				int stage_pts = 0;
				if (pos > 0 && stage_time_ms > 0 && stage_time_ms < UNREAL_TIME_MSEC) {
					auto stage_best_time = stage_to_best_time.value(stage_id, UNREAL_TIME_MSEC);
					if (stage_best_time < UNREAL_TIME_MSEC) {
						stage_pts = static_cast<int>(std::round(static_cast<double>(max_points) * stage_best_time / stage_time_ms));
						mod.setValue(j, QString("points%1").arg(stage_id), stage_pts);
					}
				} else {
					mod.setValue(j, QString("points%1").arg(stage_id), QVariant());
				}
				stage_points_list.append({stage_pts, stage_id});
			}
		}
		if (max_points > 0) {
			if (best_results_count > 0 && best_results_count < stages_count) {
				// Sort stages by points descending to find the best_results_count to keep.
				std::ranges::sort(stage_points_list, [](const auto &a, const auto &b) {
					return a.first > b.first;
				});
				for (int k = 0; k < stage_points_list.size(); ++k) {
					int stage_id = stage_points_list[k].second;
					if (k < best_results_count) {
						sum_points += stage_points_list[k].first;
					} else {
						mod.setValue(j, QString("dropped%1").arg(stage_id), true);
					}
				}
			} else {
				for (const auto &[pts, stage_id] : stage_points_list) {
					sum_points += pts;
				}
			}
		}
		mod.setValue(j, "timeMs", sum_time_ms);
		mod.setValue(j, "points", sum_points);
	}

	qfu::Table t = mod.table();
	if (max_points > 0) {
		t.sort("points DESC");
	} else {
		t.sort("timeMs");
	}
	int pos = 0;
	SharedPosition shared_pos;
	int time_ms1 = 0;
	int first_place_points = 0;
	int trim_at = -1;
	for (int j = 0; j < t.rowCount(); ++j) {
		++pos;
		int time_ms = t.row(j).value("timeMs").toInt();
		int points = t.row(j).value("points").toInt();
		QString p = QString::number(shared_pos.next(pos, (max_points > 0)? points: time_ms)) + '.';
		int time_loss_ms = UNREAL_TIME_MSEC;
		QVariant points_loss;
		if(time_ms < UNREAL_TIME_MSEC) {
			if(time_ms1 == 0) {
				time_ms1 = time_ms;
			}
			if (first_place_points == 0) {
				first_place_points = points;
			}
			time_loss_ms = time_ms - time_ms1;
			points_loss = first_place_points - points;
		}
		else {
			if(exclude_disq) {
				trim_at = j;
				break;
			}
			p = "";
		}
		t.rowRef(j).setValue("pos", p);
		t.rowRef(j).setValue("timeLossMs", time_loss_ms);
		t.rowRef(j).setValue("pointsLoss", points_loss);
	}
	if(trim_at < 0) {
		if(places > 0)
			trim_at = places;
	}
	else {
		if(places > 0 && trim_at > places)
			trim_at = places;
	}
	if(trim_at >= 0)
		while(t.rowCount() > trim_at)
			t.removeRow(trim_at);
	return t;
}

qf::core::utils::TreeTable RunsPlugin::nstagesResultsTable(const QString &class_filter, int stages_count, int places, bool exclude_disq)
{
	qfLogFuncFrame();
	//qf::core::utils::Table::FieldList cols;
	//cols << qf::core::utils::Table::Field("")
	qf::gui::model::SqlTableModel mod;
	{
		qfs::QueryBuilder qb;
		qb.select2("classes", "id, name")
				.from("classes")
				//.where("name NOT IN ('D21B', 'H40B', 'H35C', 'H55B')")
				.orderBy("name");//.limit(1);
		if(!class_filter.isEmpty())
			qb.where(class_filter);
		mod.setQueryBuilder(qb, false);
	}
	mod.reload();
	qf::core::utils::TreeTable tt = mod.toTreeTable();
	for(int i=0; i<tt.rowCount(); i++) {
		//qfInfo() << "Processing class:" << tt_row.value("name").toString();
		qf::core::utils::TreeTableRow tt_row = tt.row(i);
		int class_id = tt_row.value(QStringLiteral("id")).toInt();
		qf::core::utils::Table t = nstagesClassResultsTable(stages_count, class_id, places, exclude_disq);
		qf::core::utils::TreeTable tt2 = t.toTreeTable();
		tt_row.appendTable(tt2);
		tt.setRow(i, tt_row);
	}
	tt.setValue("stagesCount", stages_count);
	return tt;
}
/*
QVariant RunsPlugin::nstagesResultsTableData(int stages_count, int places, bool exclude_disq)
{
	return nstagesResultsTable(stages_count, places, exclude_disq).toVariant();
}
*/

qf::core::utils::TreeTable RunsPlugin::nstagesPointResultsTable(
		const QString &class_filter,
		int stages_count,
		int max_points,
		int places,
		bool exclude_disq,
		int best_results_count
)
{
	qfLogFuncFrame();
	qf::gui::model::SqlTableModel mod;
	{
		qfs::QueryBuilder qb;
		qb.select2("classes", "id, name")
			.from("classes")
			.orderBy("name");
		if (!class_filter.isEmpty())
			qb.where(class_filter);
		mod.setQueryBuilder(qb, false);
	}
	mod.reload();
	qfu::TreeTable tt = mod.toTreeTable();
	for (int i = 0; i < tt.rowCount(); i++) {
		qfu::TreeTableRow tt_row = tt.row(i);
		int class_id = tt_row.value(QStringLiteral("id")).toInt();
		qfu::Table t = nstagesClassResultsTable(stages_count, class_id, places, exclude_disq, max_points, best_results_count);
		qfu::TreeTable tt2 = t.toTreeTable();
		tt_row.appendTable(tt2);
		tt.setRow(i, tt_row);
	}
	tt.setValue("stagesCount", stages_count);
	tt.setValue("bestResultsCount", best_results_count);
	return tt;
}

QVariant RunsPlugin::currentStageResultsTableData(const QString &class_filter, int max_competitors_in_class, bool exclude_disq)
{
	int stage_id = selectedStageId();
	return stageResultsTableData(stage_id, class_filter, max_competitors_in_class, exclude_disq);
}

qf::core::utils::TreeTable RunsPlugin::currentStageResultsTable(const QString &class_filter, int max_competitors_in_class, bool exclude_disq, int max_points)
{
	int stage_id = selectedStageId();
	return stageResultsTable(stage_id, class_filter, max_competitors_in_class, exclude_disq, false, max_points);
}

qf::core::utils::TreeTable RunsPlugin::stageResultsTable(int stage_id, const QString &class_filter, int max_competitors_in_class, bool exclude_disq, bool add_laps, int max_points, bool apply_result_list_mode)
{
	qfLogFuncFrame();
	qf::gui::model::SqlTableModel model;
	{
		qf::core::sql::QueryBuilder qb;
		qb.select2("classes", "id, name")
			.select2("classdefs", "resultListMode")
			.select2("courses", "id, length, climb")
			.select("runnersFinished, runnersCount")
			.from("classes")
			//.where("classes.name NOT IN ('D21B', 'H40B', 'H35C', 'H55B')")
			.joinRestricted("classes.id", "classdefs.classId", "classdefs.stageId={{stage_id}}")
			.join("classdefs.courseId", "courses.id")
			.join("JOIN (SELECT COUNT(runs.competitorId) AS runnersCount, "
							   "COUNT(CASE WHEN (runs.finishTimeMs > 0 OR runs.checkTimeMs IS NOT NULL OR runs.disqualified) THEN 1 ELSE NULL END) AS runnersFinished, "
							   "competitors.classId "
						"FROM runs "
						"JOIN competitors ON runs.competitorId = competitors.id "
						"WHERE runs.stageId={{stage_id}} AND runs.isRunning "
						"GROUP BY competitors.classId) sub "
				  "ON sub.classId = classes.id")
			.orderBy("classes.name");//.limit(1);
		//if(add_laps)
		//	qb.where("classes.name='H40C'");
		if(!class_filter.isEmpty()) {
			qb.where(class_filter);
		}
		model.setQueryBuilder(qb, true);
	}
	{
		QVariantMap qm;
		qm["stage_id"] = stage_id;
		model.setQueryParameters(qm);
	}
	//console.info("currentStageTable query:", reportModel.effectiveQuery());
	model.reload();
	qf::core::utils::TreeTable tt = model.toTreeTable();
	tt.setValue("event", getPlugin<EventPlugin>()->eventConfig().toVariantMap());

	{
		qf::core::sql::QueryBuilder qb;
		qb.select2("competitors", "registration, iofId, lastName, firstName, startNumber, club, country")
			.select("COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '') AS competitorName")
			.select2("runs", "*")
			.select2("clubs", "name, abbr, importId")
			.from("competitors")
			.join("LEFT JOIN clubs ON substr(competitors.registration, 1, 3) = clubs.abbr")
			.joinRestricted("competitors.id"
							, "runs.competitorId"
							, QStringLiteral("runs.stageId={{stage_id}}"
											 " AND runs.isRunning"
											 " AND (runs.timeMs>0 OR runs.disqualified)")
							+ (exclude_disq? " AND NOT runs.disqualified": "")
							, "JOIN")
			.where("competitors.classId={{class_id}}")
			.orderBy("runs.notCompeting, runs.disqualified, runs.timeMs");
		qfDebug() << qb.toString();
		model.setQueryBuilder(qb, true);
	}
	const auto time_precision = quickevent::core::og::TimeMs::defaultTimeMeasurementPrecision();
	for(int i=0; i<tt.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt_row = tt.row(i);
		int class_id = tt_row.value("classes.id").toInt();
		//console.debug("class id:", class_id);
		QVariantMap qm;
		qm["stage_id"] = stage_id;
		qm["class_id"] = class_id;
		model.setQueryParameters(qm);
		model.reload();
		qf::core::utils::TreeTable tt2 = model.toTreeTable();
		tt2.appendColumn("pos", QMetaType(QMetaType::QString));
		tt2.appendColumn("npos", QMetaType(QMetaType::Int));
		tt2.appendColumn("loss", QMetaType(QMetaType::Int));
		tt2.appendColumn("points", QMetaType(QMetaType::Int));
		int first_time_ms = 0;
		SharedPosition shared_pos;
		std::optional<int> best_time_ms;
		for(int j=0; j<tt2.rowCount(); j++) {
			qf::core::utils::TreeTableRow tt2_row = tt2.row(j);
			auto disqualified = tt2_row.value(QStringLiteral("disqualified")).toBool();
			auto not_competing = tt2_row.value(QStringLiteral("notCompeting")).toBool();
			bool has_pos = !disqualified && !not_competing;
			int time_ms = quantizeTimeMsec(tt2_row.value(QStringLiteral("timeMs")).toInt(), time_precision);
			if (time_ms > 0 && time_ms < UNREAL_TIME_MSEC) {
				best_time_ms = std::min(time_ms, best_time_ms.value_or(UNREAL_TIME_MSEC));
			}
			if(j == 0) {
				first_time_ms = time_ms;
			}
			if(has_pos) {
				int pos = shared_pos.next(j+1, time_ms);
				tt2_row.setValue(QStringLiteral( "pos"), QString::number(pos) + '.');
				tt2_row.setValue(QStringLiteral( "npos"), pos);
				tt2_row.setValue(QStringLiteral( "loss"), time_ms - first_time_ms);
			}
			else {
				tt2_row.setValue(QStringLiteral( "pos"), QString());
				tt2_row.setValue(QStringLiteral( "npos"), 0);
			}
			tt2.setRow(j, tt2_row);
		}
		if (best_time_ms.has_value() && max_points > 0) {
			for(int i=0; i<tt2.rowCount(); i++) {
				auto tt2_row = tt2.row(i);
				if (tt2_row.value(QStringLiteral("npos")).toInt() == 0) {
					continue;
				}
				auto time_ms = quantizeTimeMsec(tt2_row.value(QStringLiteral("timeMs")).toInt(), time_precision);
				if (time_ms <= 0) {
					continue;
				}
				auto points = std::round(static_cast<double>(max_points) * best_time_ms.value() / time_ms);
				tt2_row.setValue(QStringLiteral("points"), static_cast<int>(points));
				tt2.setRow(i, tt2_row);
			}
		}
		// IOF XML resultListMode: Unordered* modes sort by name and show no places, UnorderedNoTimes shows no times
		const ClassDef::ResultListMode result_list_mode = apply_result_list_mode? ClassDef::resultListModeFromString(tt_row.value("classdefs.resultListMode").toString()): ClassDef::ResultListMode::Default;
		const bool no_times = result_list_mode == ClassDef::ResultListMode::UnorderedNoTimes;
		const bool unordered = no_times || result_list_mode == ClassDef::ResultListMode::Unordered;
		// places limit makes sense for ordered results only
		if(!unordered && max_competitors_in_class > 0) {
			while(tt2.rowCount() > max_competitors_in_class) {
				tt2.removeRow(tt2.rowCount() - 1);
			}
		}
		tt2.appendColumn("resultListMode", QMetaType(QMetaType::QString));
		for(int j=0; j<tt2.rowCount(); j++) {
			auto tt2_row = tt2.row(j);
			tt2_row.setValue(QStringLiteral("resultListMode"), ClassDef::resultListModeToString(result_list_mode));
			if(unordered) {
				// finished competitors get a check mark instead of the place
				const bool is_ok = quickevent::core::RunStatus::fromTreeTableRow(tt2_row).isOk();
				tt2_row.setValue(QStringLiteral("pos"), is_ok? QString(QChar(0x2713)): QString());
				tt2_row.setValue(QStringLiteral("npos"), 0);
				tt2_row.setValue(QStringLiteral("loss"), 0);
				tt2_row.setValue(QStringLiteral("points"), 0);
			}
			tt2.setRow(j, tt2_row);
		}
		if(unordered) {
			QList<qf::core::utils::TreeTableRow> rows;
			for(int j=0; j<tt2.rowCount(); j++) {
				rows << tt2.row(j);
			}
			// keep status groups of the ordered list, sort by name within the group
			std::stable_sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) {
				const auto group = [](const qf::core::utils::TreeTableRow &row) {
					return std::pair(row.value(QStringLiteral("notCompeting")).toBool(), row.value(QStringLiteral("disqualified")).toBool());
				};
				if(group(a) != group(b)) {
					return group(a) < group(b);
				}
				return QString::localeAwareCompare(a.value(QStringLiteral("competitorName")).toString(), b.value(QStringLiteral("competitorName")).toString()) < 0;
			});
			for(int j=0; j<rows.count(); j++) {
				tt2.setRow(j, rows[j]);
			}
		}
		if(add_laps) {
			int course_id = tt_row.value("courses.id").toInt();
			QString class_name = tt_row.value("classes.name").toString();
			tt2 = addLapsToStageResultsTable(course_id, tt2);
			tt2.setValue("className", class_name);
		}
		tt.appendTable(i, tt2);
	}
	return tt;
}

qf::core::utils::TreeTable RunsPlugin::addLapsToStageResultsTable(int course_id, const qf::core::utils::TreeTable &class_results)
{
	qf::core::utils::TreeTable tt = class_results;
	int col_stp_time0_ix = tt.columnCount();
	quickevent::core::CourseDef course = courseForCourseId(course_id);
	tt.setValue("course", course);
	QVariantList course_codes = course.codes();
	quickevent::core::CodeDef finish_code = course.finishCode();
	course_codes << finish_code;
	for (int i = 0; i < course_codes.count(); ++i) {
		quickevent::core::CodeDef cd(course_codes[i].toMap());
		tt.appendColumn(QStringLiteral("stpTime_%1").arg(i), QMetaType(QMetaType::Int), QStringLiteral("%1 (%2)").arg(i+1).arg(cd.code()));
		tt.appendColumn(QStringLiteral("stpPos_%1").arg(i), QMetaType(QMetaType::Int));
		tt.appendColumn(QStringLiteral("lapTime_%1").arg(i), QMetaType(QMetaType::Int));
		tt.appendColumn(QStringLiteral("lapPos_%1").arg(i), QMetaType(QMetaType::Int));
	}
	QStringList run_ids;
	for(int i=0; i<tt.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt_row = tt.row(i);
		int run_id = tt_row.value(QStringLiteral("runs.id")).toInt();
		if(run_id > 0)
			run_ids << QString::number(run_id);
	}
	struct RunStp
	{
		int runId = 0;
		int time = 0;
		int pos = 0;
	};
	using RunStpMap = QMap<int, RunStp>; // run_id -> time
	QMap<int, RunStpMap> stp_times;
	QMap<int, RunStpMap> lap_times;
	if(run_ids.count()) {
		qf::core::sql::QueryBuilder qb;
		qb.select2("runlaps", "runId, position, code, stpTimeMs, lapTimeMs")
				.from("runlaps").where("runId IN (" + run_ids.join(',') + ')');
		qf::core::sql::Query q;
		q.execThrow(qb.toString());
		while(q.next()) {
			int run_id = q.value(0).toInt();
			if(run_id <= 0)
				continue;
			int pos = q.value(1).toInt();
			int code = q.value(2).toInt();
			if(pos <= 0 || pos > course_codes.count()) {
				qfWarning() << "Invalid code:" << code << "position:" << pos;
				continue;
			}
			if(pos < course_codes.count()) {
				// check code except of the finish one
				quickevent::core::CodeDef cd(course_codes.value(pos - 1).toMap());
				if(cd.isEmpty() || cd.code() != code) {
					qfWarning() << "Invalid code:" << code << "for pos:" << pos;
					continue;
				}
			}
			int stp = q.value(3).toInt();
			if(stp <= 0)
				continue;
			stp_times[pos][run_id] = RunStp{.runId=run_id, .time=stp};
			int lap = q.value(4).toInt();
			if(lap <= 0)
				continue;
			lap_times[pos][run_id] = RunStp{.runId=run_id, .time=lap};
		}
	}
	const auto time_precision = quickevent::core::og::TimeMs::defaultTimeMeasurementPrecision();
	auto make_pos = [time_precision](QMap<int, RunStpMap> &times) {
		const auto control_positions = times.keys();
		for(int pos : control_positions) {
			RunStpMap &map = times[pos];
			QList<RunStp> lst = map.values();
			std::ranges::sort(lst, [](const RunStp &a, const RunStp &b) { return a.time < b.time; });
			SharedPosition shared_pos;
			for (int i = 0; i < lst.size(); ++i) {
				const RunStp &rs = lst[i];
				map[rs.runId].pos = shared_pos.next(i+1, quantizeTimeMsec(rs.time, time_precision));
			}
		}
	};
	make_pos(stp_times);
	make_pos(lap_times);
	for(int i=0; i<tt.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt_row = tt.row(i);
		int run_id = tt_row.value(QStringLiteral("runs.id")).toInt();
		for (int j = 0; j < course_codes.count(); ++j) {
			const RunStpMap &stps = stp_times.value(j+1);
			const RunStp &stprun = stps.value(run_id);
			const RunStpMap &laps = lap_times.value(j+1);
			const RunStp &laprun = laps.value(run_id);
			tt_row.setValue(col_stp_time0_ix + (4 * j) + 0, stprun.time);
			tt_row.setValue(col_stp_time0_ix + (4 * j) + 1, stprun.pos);
			tt_row.setValue(col_stp_time0_ix + (4 * j) + 2, laprun.time);
			tt_row.setValue(col_stp_time0_ix + (4 * j) + 3, laprun.pos);
		}
		tt.setRow(i, tt_row);
	}
	return tt;
}

QVariant RunsPlugin::stageResultsTableData(int stage_id, const QString &class_filter, int max_competitors_in_class, bool exclude_disq)
{
	qf::core::utils::TreeTable tt = stageResultsTable(stage_id, class_filter, max_competitors_in_class, exclude_disq);
	return tt.toVariant();
}

QVariantMap RunsPlugin::editPrintAwardsOptionsInDialog(const QVariantMap &opts)
{
	QVariantMap ret;
	PrintAwardsOptionsDialogWidget *w;
	{
		// building the widget contacts the DB for available templates
		// qf::gui::framework::CursorOverrider cov(Qt::WaitCursor);
		// QApplication::processEvents(); // paint the wait cursor before the blocking DB query
		w = new PrintAwardsOptionsDialogWidget();
		w->setPrintOptions(opts);
	}
	qf::gui::dialogs::Dialog dlg(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, m_partWidget);
	dlg.setCentralWidget(w);
	if(dlg.exec()) {
		ret = w->printOptions();
	}
	return ret;
}

QString RunsPlugin::iofResultListStatus(int stage_id)
{
	// same runs as Card reader statistics, not finished = "On track" + not started yet
	qfs::Query q;
	q.execThrow("SELECT COUNT(*)" + statisticsFromSql() + " WHERE " + statisticsRunsSqlCondition(stage_id) + " AND " + notFinishedSqlCondition());
	return (q.next() && q.value(0).toInt() > 0)? QStringLiteral("Snapshot"): QStringLiteral("Complete");
}

QString RunsPlugin::resultsIofXml30Stage(int stage_id, quickevent::core::exporters::IofResultsDelta *delta)
{
	const QString full_status = iofResultListStatus(stage_id);
	const bool is_delta = delta && delta->begin(stage_id, full_status);
	bool has_changes = false;
	qf::core::utils::TreeTable tt1 = stageResultsTable(stage_id, QString(), 0, false, true, 0, /*apply_result_list_mode=*/false);
	const auto &event_config = getPlugin<EventPlugin>()->eventConfig();
	bool is_iof_race = event_config.iofRace;
	int iof_xml_race_number = event_config.iofXmlRaceNumber;

	auto *event_plugin = getPlugin<EventPlugin>();
	QDateTime stage_start_date_time = event_plugin->stageStartDateTime(stage_id);//.toTimeSpec(Qt::OffsetFromUTC);

	const auto &config = event_plugin->appDbConfig().eventConfig();
	const auto time_precision = config.timeMeasurementPrecision;
	auto quantize_time = [time_precision](int time_ms) {
		return quantizeTimeMsec(time_ms, time_precision);
	};
	auto quantize_datetime = [time_precision](QDateTime date_time) {
		return quantizeDatetimeMsec(date_time, time_precision);
	};
	auto start_tolerance_ms = config.startGateToleranceMs;
	auto finish_tolerance_ms = config.finishGateToleranceMs;
	auto adjusted_time = [stage_start_date_time](int time, const QDateTime &gate_time, int tolerance_ms) {
		auto run_time = stage_start_date_time.addMSecs(time);
		if (gate_time.isValid()) {
			if (std::abs(run_time.msecsTo(gate_time)) < tolerance_ms) {
				return gate_time;
			}
		}
		return run_time;
	};
	auto adjusted_start_time = [adjusted_time, tolerance_ms = start_tolerance_ms](int time, const QDateTime &gate_time) {
		return adjusted_time(time, gate_time, tolerance_ms);
	};
	auto adjusted_finish_time = [adjusted_time, tolerance_ms = finish_tolerance_ms](int time, const QDateTime &gate_time) {
		return adjusted_time(time, gate_time, tolerance_ms);
	};

	QVariantList result_list{
		"ResultList",
		QVariantMap{
			{"xmlns", "http://www.orienteering.org/datastandard/3.0"},
			{"status", is_delta ? QStringLiteral("Delta") : full_status},
			{"iofVersion", "3.0"},
			{"creator", QStringLiteral("QuickEvent %1").arg(QCoreApplication::applicationVersion())},
			{"createTime", datetime_to_string(QDateTime::currentDateTime())},
		}
	};
	{
		QVariantList event_lst{"Event"};
		QVariantMap event = tt1.value("event").toMap();
		event_lst.insert(event_lst.count(), QVariantList{"Id", QVariantMap{{"type", "ORIS"}}, event.value("importId")});
		event_lst.insert(event_lst.count(), QVariantList{"Name", event.value("name")});
		event_lst.insert(event_lst.count(), QVariantList{"StartTime",
				   QVariantList{"Date", quantize_datetime(stage_start_date_time).date().toString(Qt::ISODate)},
				   QVariantList{"Time", quantize_datetime(stage_start_date_time).time().toString(Qt::ISODate)}
		});
		event_lst.insert(event_lst.count(),
			QVariantList{"Official",
				QVariantMap{{"type", "Director"}},
				QVariantList{"Person",
					QVariantList{"Name",
						QVariantList{"Family", event.value("director").toString().section(' ', 1, 1)},
						QVariantList{"Given", event.value("director").toString().section(' ', 0, 0)},
					}
				},
			}
		);
		event_lst.insert(event_lst.count(),
			QVariantList{"Official",
				QVariantMap{{"type", "MainReferee"}},
				QVariantList{"Person",
					QVariantList{"Name",
						QVariantList{"Family", event.value("mainReferee").toString().section(' ', 1, 1)},
						QVariantList{"Given", event.value("mainReferee").toString().section(' ', 0, 0)},
					}
				},
			}
		);

		if (iof_xml_race_number != 0) {
			event_lst.insert(event_lst.count(),
				QVariantList{"Race",
					QVariantList{"RaceNumber", iof_xml_race_number},
					QVariantList{"Name", event_config.name}
				}
			);
		}
		result_list.insert(result_list.count(), event_lst);
	}

	for(int i=0; i<tt1.rowCount(); i++) {
		QVariantList class_result{"ClassResult"};
		const qf::core::utils::TreeTableRow tt1_row = tt1.row(i);
		const ClassDef::ResultListMode result_list_mode = ClassDef::resultListModeFromString(tt1_row.value(QStringLiteral("classdefs.resultListMode")).toString());
		class_result.insert(class_result.count(),
			QVariantList{"Class",
				QVariantMap{{"resultListMode", ClassDef::resultListModeToString(result_list_mode)}},
				QVariantList{"Id", tt1_row.value(QStringLiteral("classes.id"))},
				QVariantList{"Name", tt1_row.value(QStringLiteral("classes.name")) },
			}
		);
		class_result.insert(class_result.count(),
			QVariantList{"Course",
				QVariantList{"Length", tt1_row.value(QStringLiteral("courses.length")) },
				QVariantList{"Climb", tt1_row.value(QStringLiteral("courses.climb")) },
			}
		);
		const QVariantList class_info = class_result;
		qf::core::utils::TreeTable tt2 = tt1_row.table();
		if (tt2.rowCount() == 0 && (is_iof_race || is_delta))
			continue; // not save empty class results
		int course_id = tt1_row.value(QStringLiteral("courses.id")).toInt();
		quickevent::core::CourseDef course_def = courseForCourseId(course_id);
		QVariantList codes = course_def.codes();
		//codes << course_def.finishCode(); IOFXML does not require finish lap time, can be coputed from finish time
		int stpTime_0_ix = tt2.columnIndex(QStringLiteral("stpTime_0"));
		int first_time = 0;
		for(int j=0; j<tt2.rowCount(); j++) {
			const qf::core::utils::TreeTableRow tt2_row = tt2.row(j);
			//pos++;
			QVariantList person_result{"PersonResult"};
			QVariantList person{"Person"};
			if (!is_iof_race)
				person.insert(person.count(), QVariantList{"Id", QVariantMap{{"type", "CZE"}}, tt2_row.value(QStringLiteral("competitors.registration"))});
			auto iof_id = tt2_row.value(QStringLiteral("competitors.iofId"));
			if (!iof_id.isNull())
				person.insert(person.count(), QVariantList{"Id", QVariantMap{{"type", "IOF"}}, iof_id});
			person.insert(person.count(), QVariantList{"Id", QVariantMap{{"type", "QuickEvent"}}, tt2_row.value(QStringLiteral("runs.id"))});
			person.insert(person.count(),QVariantList{"Name",
				QVariantList{"Family", tt2_row.value(QStringLiteral("competitors.lastName"))},
				QVariantList{"Given", tt2_row.value(QStringLiteral("competitors.firstName"))},
				}
			);
			if (is_iof_race) {
				auto nationality = tt2_row.value(QStringLiteral("competitors.country"));
				QString nat_code = getClubAbbrFromName(nationality.toString());
				person.insert(person.count(), QVariantList{"Nationality", QVariantMap{{"code", nat_code}}, nationality});
			}
			person_result.insert(person_result.count(),person);

			if (is_iof_race){
				person_result.insert(person_result.count(),
					QVariantList{"Organisation",
						QVariantList{"Id", QVariantMap{{"type", "IOF"}},tt2_row.value(QStringLiteral("clubs.importId"))},
						QVariantList{"Name", tt2_row.value(QStringLiteral("clubs.name"))},
					}
				);
			}
			else {
				auto club_abbr = tt2_row.value(QStringLiteral("clubs.abbr")).toString();
				if (!club_abbr.isEmpty()) {
					person_result.insert(person_result.count(),
						QVariantList{"Organisation",
							QVariantList{"Name", tt2_row.value(QStringLiteral("clubs.name"))},
							QVariantList{"ShortName", club_abbr},
						}
					);
				}
				else {
					person_result.insert(person_result.count(),
						QVariantList{"Organisation",
							QVariantList{"Name", QString()},
							QVariantList{"ShortName",
								tt2_row.value(QStringLiteral("competitors.registration")).toString().left(3)
							}
						}
					);
				}
			}
			auto run_status = quickevent::core::RunStatus::fromTreeTableRow(tt2_row);
			QVariantList result{"Result", (iof_xml_race_number != 0) ? QVariantMap{{"raceNumber", iof_xml_race_number}} : QVariantMap{}};
			auto bib_number = tt2_row.value(QStringLiteral("competitors.startNumber"));
			if(!bib_number.isNull())
				result.insert(result.count(), QVariantList{"BibNumber", bib_number});
			//int run_id = tt2_row.value(QStringLiteral("runs.id")).toInt();
			auto start_gate_time = tt2_row.value(QStringLiteral("startGateTime")).toDateTime();
			auto finish_gate_time = tt2_row.value(QStringLiteral("finishGateTime")).toDateTime();
			auto start_time = tt2_row.value(QStringLiteral("startTimeMs"));
			// qDebug() << start_time << start_gate_time << finish_gate_time;
			int stime = start_time.toInt();
			int ftime = tt2_row.value(QStringLiteral("finishTimeMs")).toInt();
			int time = tt2_row.value(QStringLiteral("timeMs")).toInt();
			//qfInfo() << row1.value("classes.name").toString() << tt2_row.value(QStringLiteral("competitors.lastName").toString() << stime << ftime << time;
			if(ftime && time && stime == 0) {
				// cover cases when competitor didn't started according to start list from any reason
				// or competitor without start time had punched start station
				stime = ftime - time;
			}
			result.insert(result.count(), QVariantList{"StartTime", datetime_to_string(quantize_datetime(adjusted_start_time(stime, start_gate_time)))});
			if (j == 0) {
				// fill firstTime with time of first runner
				first_time = time;
			}
			int time_behind = time - first_time;
			if (!run_status.isDidNotStart() && !run_status.isDidNotFinish())
			{
				result.insert(result.count(), QVariantList{"FinishTime", datetime_to_string(quantize_datetime(adjusted_finish_time(ftime, finish_gate_time)))});
				result.insert(result.count(), QVariantList{"Time", static_cast<double>(quantize_time(time)) / 1000});
				result.insert(result.count(), QVariantList{"TimeBehind", static_cast<double>(quantize_time(time_behind)) / 1000});
			}

			if (run_status.isOk()) {
				// The position in the result list for the person that the result belongs to.
				// This element should only be present when the Status element is set to OK.
				result.insert(result.count(), QVariantList{"Position", tt2_row.value(QStringLiteral("npos"))});
			}
			result.insert(result.count(), QVariantList{"Status", run_status.toXmlExportString()});
			if (!run_status.isDidNotStart())
			{
				int ix = stpTime_0_ix;
				for(const QVariant &v : codes) {
					quickevent::core::CodeDef cd(v.toMap());
					int stp_time = tt2_row.value(ix).toInt();
					QVariantList split_time{
						QStringLiteral("SplitTime"),
						QVariantList{QStringLiteral("ControlCode"), cd.code() },
					};
					if(stp_time == 0)
						split_time.insert(1, QVariantMap{ {QStringLiteral("status"), QStringLiteral("Missing")} });
					else
						split_time.insert(split_time.count(), QVariantList{QStringLiteral("Time"), static_cast<double>(quantize_time(stp_time)) / 1000});
					result.insert(result.count(), split_time);
					ix += 4;
				}
			}
			int si_id = tt2_row.value(QStringLiteral("runs.siId")).toInt();
			if (si_id > 0) {
				result.insert(result.count(), QVariantList{"ControlCard", si_id});
			}
			person_result.insert(person_result.count(), result);
			if (delta && !delta->isChanged(tt2_row.value(QStringLiteral("runs.id")).toInt(), class_info, person_result)) {
				continue;
			}
			class_result.insert(class_result.count(), person_result);
		}
		if (is_delta && class_result.count() == class_info.count()) {
			continue; // no changes in class
		}
		has_changes = true;
		result_list.insert(result_list.count(), class_result);
	}
	if (is_delta && !has_changes) {
		return QString();
	}

	qf::core::utils::HtmlUtils::FromXmlListOptions opts;
	opts.setDocumentTitle(tr("E%1 IOF XML stage results").arg(tt1.value("stageId").toString()));
	return qf::core::utils::HtmlUtils::fromXmlList(result_list, opts);
}

bool RunsPlugin::exportResultsIofXml30Stage(int stage_id, const QString &file_name)
{
	QFile f(file_name);
	if(!f.open(QIODevice::WriteOnly)) {
		qfError() << "Cannot open file" << f.fileName() << "for writing.";
		return false;
	}
	QString str = resultsIofXml30Stage(stage_id);
	f.write(str.toUtf8());
	qfInfo() << "exported:" << file_name;
	return true;
}

namespace {
QString make_width(const QString &s, int width)
{
	static const auto SS = QStringLiteral("%1");
	int abs_width = width < 0? -width: width;
	QString ret = SS.arg(s, width, QChar(' ')).mid(0, abs_width);
	return ret;
}
}
void RunsPlugin::writeCSOSHeader(QTextStream &ts) const
{
	auto *evp = getPlugin<EventPlugin>();
	int stage_id = selectedStageId();
	QDateTime start_dt = evp->stageStartDateTime(stage_id);
	const auto &ec = evp->appDbConfig().eventConfig();
	static constexpr int HWIDTH = -19;
	ts << make_width("Kod zavodu", HWIDTH) << ": " << ec.importId << "\r\n";
	ts << make_width("Nazev zavodu", HWIDTH) << ": " << ec.name << "\r\n";
	ts << make_width("Zarazeni do soutezi", HWIDTH) << ": " << "" << "\r\n";
	ts << make_width("Datum konani", HWIDTH) << ": " << start_dt.toString(Qt::ISODate) << "\r\n";
	ts << make_width("Misto konani", HWIDTH) << ": " << ec.place << "\r\n";
	ts << make_width("Poradatel", HWIDTH) << ": " << "" << "\r\n";
	ts << make_width("Mapa", HWIDTH) << ": " << "" << "\r\n";
	ts << make_width("Reditel zavodu", HWIDTH) << ": " << ec.director << "\r\n";
	ts << make_width("Hlavni rozhodci", HWIDTH) << ": " << ec.mainReferee << "\r\n";
	ts << make_width("Stavitel trati", HWIDTH) << ": " << "" << "\r\n";
	ts << make_width("JURY", HWIDTH) << ": " << "" << "\r\n";
	ts << make_width("Protokol", HWIDTH) << ": " << "\r\n";
	ts << "----------------------------------------------------------------------------\r\n";
}

bool RunsPlugin::exportResultsCsosStage(int stage_id, const QString &file_name)
{
	// file format description: quickevent/doc/jednotny_format_vysledku_csos.txt
	QFile f(file_name);
	if(!f.open(QIODevice::WriteOnly)) {
		qfError() << "Cannot open file" << f.fileName() << "for writing.";
		return false;
	}
	QTextStream ts(&f);
#if QT_VERSION_MAJOR >= 6
		ts.setEncoding(QStringConverter::System);
#else
		ts.setCodec("cp1250");
#endif
	writeCSOSHeader(ts);

	qfs::QueryBuilder qb;
	qb.select2("competitors", "registration, lastName, firstName, licence")
		.select("COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '') AS competitorName")
		.select2("runs", "*")
		.select2("classes", "name")
		.from("competitors")
		.join("competitors.classId", "classes.id")
		.joinRestricted("competitors.id"
						, "runs.competitorId"
						, QStringLiteral("runs.stageId=%1 AND runs.isRunning AND runs.finishTimeMs>0 AND (runs.timeMs>0 OR runs.disqualified)").arg(stage_id)
						, qfs::QueryBuilder::INNER_JOIN)
		//.where("competitors.classId={{class_id}}")
		.orderBy("classes.name, runs.notCompeting, runs.disqualified, runs.timeMs");
	qfs::Query q;
	q.exec(qb.toString());
	while(q.next()) {
		ts << make_width(q.value(QStringLiteral("classes.name")).toString(), -10);
		ts << make_width(q.value(QStringLiteral("competitorName")).toString(), -25);
		ts << make_width(q.value(QStringLiteral("registration")).toString(), -7);
		ts << (q.value(QStringLiteral("runs.notCompeting")).toBool()? "M": make_width(q.value(QStringLiteral("licence")).toString(), 1));
		int ms = q.value(QStringLiteral("runs.timeMs")).toInt();
		QString time_str;
		if(q.value(QStringLiteral("runs.disqualified")).toBool())
			time_str = QStringLiteral("888.88");
		/*
		else if(PRUMER neni podporovan v QE)
			time_str = QStringLiteral("999.99");
		*/
		else
			time_str = make_width(quickevent::core::og::TimeMs(ms).toString(), 6);
		ts << time_str;
		ts << "\r\n";
	}
	return true;
}

bool RunsPlugin::exportResultsCsosOverall(int stage_count, const QString &file_name)
{
	// file format description: quickevent/doc/jednotny_format_vysledku_csos.txt
	QFile f(file_name);
	if(!f.open(QIODevice::WriteOnly)) {
		qfError() << "Cannot open file" << f.fileName() << "for writing.";
		return false;
	}
	QTextStream ts(&f);
#if QT_VERSION_MAJOR >= 6
		ts.setEncoding(QStringConverter::System);
#else
		ts.setCodec("cp1250");
#endif
	writeCSOSHeader(ts);

	qfs::Query q;
	q.exec("SELECT id, name FROM classes ORDER BY name");
	while(q.next()) {
		int class_id = q.value(0).toInt();
		QString class_name = q.value(1).toString();
		qf::core::utils::Table tt = nstagesClassResultsTable(stage_count, class_id, -1, false);
		for (int i = 0; i < tt.rowCount(); ++i) {
			qf::core::utils::TableRow row = tt.row(i);
			ts << make_width(class_name, -10);
			ts << make_width(row.value(QStringLiteral("competitorName")).toString(), -25);
			ts << make_width(row.value(QStringLiteral("registration")).toString(), -7);
			ts << (row.value(QStringLiteral("pos")).toString() == QLatin1String("N")? "M": make_width(row.value(QStringLiteral("licence")).toString(), 1));
			int ms = row.value(QStringLiteral("timeMs")).toInt();
			QString time_str;
			if(row.value(QStringLiteral("pos")).toString() == QLatin1String("D"))
				time_str = QStringLiteral("888.88");
			/*
			else if(PRUMER neni podporovan v QE)
				time_str = QStringLiteral("999.99");
			*/
			else
				time_str = make_width(quickevent::core::og::TimeMs(ms).toString(), 6);
			ts << time_str;
			ts << "\r\n";
		}
	}
	return true;
}

qf::core::sql::QueryBuilder RunsPlugin::runsQuery(int stage_id, int class_id, bool show_offrace, bool only_on_track)
{
	bool is_relays = getPlugin<EventPlugin>()->eventConfig().isRelays();
	qfs::QueryBuilder qb;
	qb.select2("runs", "*")
			.select2("classes", "name")
			.select2("competitors", "id, firstName, lastName, iofId, registration, licence, ranking, siId, note")
			.select("COALESCE(lastName, '') || ' ' || COALESCE(firstName, '') AS competitorName")
			.select("lentcards.siid IS NOT NULL AS cardInLentTable")

			// run table model contains relayName column even in individual race
			.select("COALESCE(relays.club, '') || ' ' || COALESCE(relays.name, '') AS relayName")

			.select("'' AS runFlags")
			.select("'' AS cardFlags")
			.from("runs")
			.join("runs.competitorId", "competitors.id")
			.joinRestricted("runs.siid", "lentcards.siid", "NOT lentcards.ignored")
			.join("runs.relayId", "relays.id");
			//.orderBy("runs.id");
	if(is_relays) {
		qb.select("relays.number AS startNumber")
			.join("relays.classId", "classes.id");
		int leg = stage_id;
		if(leg > 0)
			qb.where("runs.leg=" QF_IARG(leg));
	}
	else {
		qb.select("competitors.startNumber AS competitors__startNumber")
			.join("competitors.classId", "classes.id");
		if(stage_id > 0) {
			qb.where("runs.stageId=" QF_IARG(stage_id));
		}
	}
	if(class_id > 0) {
		if(is_relays)
			qb.where("relays.classId=" + QString::number(class_id));
		else
			qb.where("competitors.classId=" + QString::number(class_id));
	}
	if(!show_offrace || only_on_track)
		qb.where("runs.isRunning");
	if(only_on_track) {
		auto *event_plugin = getPlugin<EventPlugin>();
		// stage_id is a leg in relays
		int time_stage_id = (is_relays || stage_id <= 0)? event_plugin->currentStageId(): stage_id;
		qint64 started_until_ms = event_plugin->stageStartDateTime(time_stage_id).msecsTo(QDateTime::currentDateTime());
		qb.joinRestricted("classes.id", "classdefs.classId", "classdefs.stageId=runs.stageId");
		qb.where(onTrackSqlCondition(started_until_ms));
	}
	return qb;
}

QVariantMap RunsPlugin::runsRecord(int run_id)
{
	auto qb = runsQuery(0);
	qb.where("runs.id = " + QString::number(run_id));
	qf::core::sql::Query q;
	QString qs = qb.toString();
	q.exec(qs, qf::core::Exception::Throw);
	if (q.next()) {
		return qf::core::sql::recordToMap(q.record());
	}
	return {};
}

// timeMs = effective_finish - effective_start + penaltyTimeMs
// effective_start  = startGateTime (as ms from stage start) if within tolerance, else startTimeMs
// effective_finish = finishGateTime (as ms from stage start) if within tolerance, else finishTimeMs
void RunsPlugin::computeStageTime(int run_id)
{
	static constexpr auto FLD_STAGE_ID = "stageid";
	static constexpr auto FLD_START_TIME_MS = "starttimems";
	static constexpr auto FLD_FINISH_TIME_MS = "finishtimems";
	static constexpr auto FLD_START_GATE_TIME = "startgatetime";
	static constexpr auto FLD_FINISH_GATE_TIME = "finishgatetime";
	static constexpr auto FLD_PENALTY_TIME_MS = "penaltytimems";
	static constexpr auto FLD_TIME_MS = "timems";

	const auto run = qff::Application::instance()->qxSql()->readRecord("runs", run_id,
		QStringList{
			FLD_STAGE_ID,
			FLD_START_TIME_MS,
			FLD_FINISH_TIME_MS,
			FLD_START_GATE_TIME,
			FLD_FINISH_GATE_TIME,
			FLD_PENALTY_TIME_MS
		});
	if(!run) {
		qfWarning() << Q_FUNC_INFO << "run not found, run_id:" << run_id;
		return;
	}
	const QVariant start_ms_v = run->value(FLD_START_TIME_MS);
	const QVariant finish_ms_v = run->value(FLD_FINISH_TIME_MS);
	QVariant time_ms_v;
	if(start_ms_v.isValid() && finish_ms_v.isValid()) {
		const int stage_id = run->value(FLD_STAGE_ID).toInt();
		auto *event_plugin = getPlugin<EventPlugin>();
		const QDateTime stage_start_dt = event_plugin->stageStartDateTime(stage_id);
		const auto &config = event_plugin->appDbConfig().eventConfig();
		const qint64 start_ms = start_ms_v.toLongLong();
		const qint64 finish_ms = finish_ms_v.toLongLong();

		const auto start_gate_dt = run->value(FLD_START_GATE_TIME).toDateTime();
		const qint64 start_gate_ms = stage_start_dt.msecsTo(start_gate_dt);
		const bool use_start_gate = start_gate_dt.isValid()
			&& std::abs(start_gate_ms - start_ms) <= config.startGateToleranceMs;

		const auto finish_gate_dt = run->value(FLD_FINISH_GATE_TIME).toDateTime();
		const qint64 finish_gate_ms = stage_start_dt.msecsTo(finish_gate_dt);
		const bool use_finish_gate = finish_gate_dt.isValid()
			&& std::abs(finish_gate_ms - finish_ms) <= config.finishGateToleranceMs;

		const int penalty_ms = run->value(FLD_PENALTY_TIME_MS).toInt();
		const qint64 time_ms = (use_finish_gate ? finish_gate_ms : finish_ms)
			- (use_start_gate ? start_gate_ms : start_ms)
			+ penalty_ms;
		time_ms_v = time_ms;
	}
	qff::Application::instance()->qxSql()->updateRecord(QStringLiteral("runs"), run_id, {{FLD_TIME_MS, time_ms_v}}, this);
}


void RunsPlugin::setRunsRecord(int run_id, const QVariant &rec)
{
	Q_ASSERT(m_partWidget);
	for (auto *model : m_partWidget->findChildren<RunsTableModel*>()) {
		for (int row = 0; row < model->rowCount(); ++row) {
			if (model->value(row, RunsTableModel::col_runs_id).toInt() == run_id) {
				if (rec.metaType() == QMetaType(QMetaType::QVariantMap)) {
					for (const auto &[key, val] : rec.toMap().asKeyValueRange()) {
						int col = model->columnIndex(key);
						model->setData(model->index(row, col), val);
					}
					model->postRow(row, !qf::core::Exception::Throw);
				}
				else {
					// drop
					qfError() << "Drop row is not implemented yet";
					// model->dropRow(row, !qf::core::Exception::Throw);
				}
				return;
			}
		}
		qfError() << "Insert row is not implemented yet";
	}
}

qf::core::sql::QueryBuilder RunsPlugin::startListQuery()
{
	qfs::QueryBuilder qb;
	qb.select2("competitors", "id, lastName, firstName, registration, iofId, startNumber, country, club")
			.select("COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '') AS competitorName")
			.select2("runs", "id, stageId, siId, startTimeMs")
			.select2("classes","name")
			.select2("clubs","name, abbr, importId")
			.from("competitors")
			.join("competitors.classId", "classes.id")
			.join("LEFT JOIN clubs ON substr(competitors.registration, 1, 3) = clubs.abbr")
			.joinRestricted("competitors.id", "runs.competitorId", "runs.isRunning", "INNER JOIN");
			//.where("competitors.classId={{class_id}}")
			//.orderBy("runs.startTimeMs");
	return qb;
}

QVariantMap RunsPlugin::startListRecord(int run_id)
{
	auto qb = startListQuery();
	qb.where("runs.id = " + QString::number(run_id));
	qf::core::sql::Query q;
	QString qs = qb.toString();
	q.exec(qs, qf::core::Exception::Throw);
	if (q.next()) {
		return qf::core::sql::recordToMap(q.record());
	}
	return {};
}

qf::core::utils::TreeTable RunsPlugin::competitorsWithCardRentTable(int stage_id)
{
	qfs::QueryBuilder qb;
	qb.select2("classes", "id, name")
		.from("classes")
		.orderBy("classes.name");
	qf::gui::model::SqlTableModel m;
	m.setQueryBuilder(qb);
	m.reload();
	auto tt = m.toTreeTable();

	qfs::QueryBuilder qb2;
	qb2.select2("competitors", "registration")
		.select2("runs", "siid, isRunning, cardLent, cardReturned")
		.select("COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '') AS competitorName")
		.select("lentcards.siid IS NOT NULL AS cardInLentTable")
		.from("competitors")
		.joinRestricted("competitors.id", "runs.competitorId", "runs.stageId={{stage_id}}")
		.joinRestricted("runs.siid", "lentcards.siid", "NOT lentcards.ignored")
		.where("competitors.classId={{class_id}}")
		.where("runs.cardLent OR lentcards.siid IS NOT NULL")
		.orderBy("runs.cardreturned, runs.siid");
	for(int i=0; i<tt.rowCount(); i++) {
		QVariantMap qpm;
		qpm["stage_id"] = stage_id;
		qpm["class_id"] = tt.row(i).value(QStringLiteral("classes.id"));
		qf::gui::model::SqlTableModel m2;
		m2.setQueryBuilder(qb2);
		m2.setQueryParameters(qpm);
		m2.reload();
		tt.appendTable(i, m2.toTreeTable());
	}
	return tt;
}

qf::core::utils::TreeTable RunsPlugin::startListClassesTable(int stage_id, const QString &where_expr, const quickevent::gui::ReportOptionsDialog::VacantsOption vacants_option, const quickevent::gui::ReportOptionsDialog::StartTimeFormat start_time_format)
{
	auto start00_epoch_sec = getPlugin<EventPlugin>()->stageStartDateTime(stage_id).toSecsSinceEpoch();

	qfs::QueryBuilder qb;
	qb.select2("classes", "id, name")
		.select2("classdefs", "startTimeMin, lastStartTimeMin, startIntervalMin, vacantsBefore, vacantEvery, vacantsAfter, mapCount")
		.select(getPlugin<EventPlugin>()->startModeSqlExpression() + " AS startMode")
		.select2("courses", "length, climb, id")
		.from("classes")
		.joinRestricted("classes.id", "classdefs.classId", "classdefs.stageId={{stage_id}}")
		.join("classdefs.courseId", "courses.id")
		.orderBy("classes.name");//.limit(1);
	if(!where_expr.isEmpty())
		qb.where(where_expr);
	QVariantMap qpm;
	qpm["stage_id"] = stage_id;
	qf::gui::model::SqlTableModel m;
	m.setQueryBuilder(qb);
	m.setQueryParameters(qpm);
	m.reload();
	auto tt = m.toTreeTable();
	tt.setValue("stageId", stage_id);
	tt.setValue("event", getPlugin<EventPlugin>()->eventConfig().toVariantMap());
	tt.setValue("stageStart", getPlugin<EventPlugin>()->stageStartDateTime(stage_id));
	tt.appendColumn("courses.numberOfControls", QMetaType(QMetaType::Int));
	tt.appendColumn("courses.startNumber", QMetaType(QMetaType::Int));

	qfs::QueryBuilder qb2;
	qb2.select2("competitors", "id, lastName, firstName, registration, iofId, startNumber, country, club")
		.select("COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '') AS competitorName")
		.select2("runs", "id, siId, startTimeMs")
		.select2("clubs","name, abbr, importId")
		.from("competitors")
		.join("LEFT JOIN clubs ON substr(competitors.registration, 1, 3) = clubs.abbr")
		.joinRestricted("competitors.id", "runs.competitorId", "runs.stageId={{stage_id}} AND runs.isRunning", "INNER JOIN")
		.where("competitors.classId={{class_id}}")
		.orderBy("runs.startTimeMs, competitors.lastName");
	for(int i=0; i<tt.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt_row = tt.row(i);
		using CodeDef = quickevent::core::CodeDef;
		{
			// add number of controls
			QString query_str = "SELECT COUNT(*) FROM codes,coursecodes"
						" WHERE codes.id=coursecodes.codeId"
						" AND codes.code>=" QF_IARG(CodeDef::PUNCH_CODE_MIN)
						" AND codes.code<=" QF_IARG(CodeDef::PUNCH_CODE_MAX)
						" AND coursecodes.courseId=" QF_IARG(tt_row.value("courses.id").toInt());
			qf::core::sql::Query q;
			q.exec(query_str, qf::core::Exception::Throw);
			if (q.next()) {
				auto num_of_controls = q.value(0).toInt();
				tt_row.setValue(QStringLiteral("courses.numberOfControls"), num_of_controls);
			}
		}
		{
			// add course start number
			QString query_str = "SELECT codes.code FROM codes,coursecodes"
						" WHERE codes.id=coursecodes.codeId"
						" AND coursecodes.courseId=" QF_IARG(tt_row.value("courses.id").toInt())
						" ORDER BY coursecodes.position"
						" LIMIT 1";
			qf::core::sql::Query q;
			q.exec(query_str, qf::core::Exception::Throw);
			if (q.next()) {
				auto code = q.value(0).toInt();
				if(auto n = CodeDef::codeToStartNumber(code); n.has_value()) {
					tt_row.setValue(QStringLiteral("courses.startNumber"), n.value());
				}
			}
		}
		tt.setRow(i, tt_row);

		int class_id = tt_row.value(QStringLiteral("classes.id")).toInt();
		//console.debug("class id:", class_id);
		qpm["class_id"] = class_id;
		qf::gui::model::SqlTableModel m2;
		m2.setQueryBuilder(qb2);
		m2.setQueryParameters(qpm);
		m2.reload();
		auto tt2 = m2.toTreeTable();
		// TODO(ljezek): extract to method (leaving here to minimize PR diffs).
		int start_time_0 = tt_row.value(QStringLiteral("startTimeMin")).toInt() * 60 * 1000;
		int start_time_last = tt_row.value(QStringLiteral("lastStartTimeMin")).toInt() * 60 * 1000;
		int start_interval = tt_row.value(QStringLiteral("startIntervalMin")).toInt() * 60 * 1000;
		if(start_interval > 0 && vacants_option != quickevent::gui::ReportOptionsDialog::VacantsOption::OnlyRunners) {
			for(int j=0; j<tt2.rowCount(); j++) {
				qf::core::utils::TreeTableRow tt2_row = tt2.row(j);
				int start_time = tt2_row.value(QStringLiteral("startTimeMs")).toInt();
				//console.info(j, "t0:", start_time_0, start_time_0/60/1000, "start:", start_time, start_time/60/1000)
				while(start_time_0 < start_time) {
					// insert vakant row
					//qfInfo() << "adding row:" << j << (start_time_0 / 60 / 1000);
					tt2.insertRow(j);
					qf::core::utils::TreeTableRow n_row = tt2.row(j);
					n_row.setValue(QStringLiteral("startTimeMs"), start_time_0);
					n_row.setValue(QStringLiteral("competitorName"), vacant_name_sentinel);
					n_row.setValue(QStringLiteral("registration"), QString());
					n_row.setValue(QStringLiteral("siId"), 0);
					n_row.setValue(QStringLiteral("startNumber"), 0);
					start_time_0 += start_interval;
					tt2.setRow(j, n_row);
					j++;
				}
				start_time_0 += start_interval;
			}
			while(start_time_0 <= start_time_last) {
				// insert vakants after
				int ix = tt2.appendRow();
				qf::core::utils::TreeTableRow tt2_row = tt2.row(ix);
				tt2_row.setValue(QStringLiteral("startTimeMs"), start_time_0);
				tt2_row.setValue(QStringLiteral("competitorName"), vacant_name_sentinel);
				tt2_row.setValue(QStringLiteral("registration"), QString());
				tt2_row.setValue(QStringLiteral("siId"), 0);
				tt2_row.setValue(QStringLiteral("startNumber"), 0);
				tt2.setRow(ix, tt2_row);
				start_time_0 += start_interval;
			}
		} else if (start_interval == 0 && vacants_option == quickevent::gui::ReportOptionsDialog::VacantsOption::AllVacants) {
			int mapCount = tt_row.value(QStringLiteral("mapCount")).toInt();
			int cnt = tt2.rowCount();
			int total_vacants = mapCount - cnt;
			total_vacants = std::max(total_vacants, 0);
			for (int k = 0; k < total_vacants; ++k) {
				int ix = tt2.appendRow();
				qf::core::utils::TreeTableRow tt2_row = tt2.row(ix);
				tt2_row.setValue(QStringLiteral("startTimeMs"), start_time_0);
				tt2_row.setValue(QStringLiteral("competitorName"), vacant_name_sentinel);
				tt2_row.setValue(QStringLiteral("registration"), QString());
				tt2_row.setValue(QStringLiteral("siId"), 0);
				tt2_row.setValue(QStringLiteral("startNumber"), 0);
				tt2.setRow(ix, tt2_row);
			}
		}
		addStartTimeTextToClass(tt2,start00_epoch_sec, start_time_format);
		tt.appendTable(i, tt2);
	}
	//qfInfo() << tt.toString();
	return tt;

}

qf::core::utils::TreeTable RunsPlugin::startListClubsTable(int stage_id, const quickevent::gui::ReportOptionsDialog::StartTimeFormat start_time_format,
														   const quickevent::gui::ReportOptionsDialog::StartlistOrderFirstBy order_first_by, const QString &where_expr)
{
	auto start00_epoch_sec = getPlugin<EventPlugin>()->stageStartDateTime(stage_id).toSecsSinceEpoch();

	QString qs1 = "SELECT COALESCE(substr(registration, 1, 3), '') AS clubAbbr FROM competitors GROUP BY clubAbbr ORDER BY clubAbbr";
	QString qs = "SELECT t2.clubAbbr, clubs.name FROM ( " + qs1 + " ) AS t2"
			+ " LEFT JOIN clubs ON t2.clubAbbr=clubs.abbr"
			+ " ORDER BY t2.clubAbbr";
	qf::gui::model::SqlTableModel m;
	m.setQuery(qs);
	m.reload();
	auto tt = m.toTreeTable();
	tt.setValue("stageId", stage_id);
	tt.setValue("event", getPlugin<EventPlugin>()->eventConfig().toVariantMap());
	tt.setValue("stageStart", getPlugin<EventPlugin>()->stageStartDateTime(stage_id));
	{
		qf::core::utils::TreeTableColumn c = tt.column(0);
#if QT_VERSION_MAJOR >= 6
		c.setType(qMetaTypeId<QString>()); // sqlite returns clubAbbr column as QVariant::Invalid, set correct type
#else
		c.setType(QVariant::String); // sqlite returns clubAbbr column as QVariant::Invalid, set correct type
#endif
		tt.setColumn(0, c);
	}
	//console.info(tt.toString());

	QString order_sql_part;
	switch (order_first_by)
	{
	case quickevent::gui::ReportOptionsDialog::StartlistOrderFirstBy::Names:
		order_sql_part = "competitors.lastName, classes.name, runs.startTimeMs";
		break;
	case quickevent::gui::ReportOptionsDialog::StartlistOrderFirstBy::StartTime:
		order_sql_part = "runs.startTimeMs, classes.name, competitors.lastName";
		break;
	case quickevent::gui::ReportOptionsDialog::StartlistOrderFirstBy::ClassName:
	default:
		order_sql_part = "classes.name, runs.startTimeMs, competitors.lastName";
		break;
	}

	qfs::QueryBuilder qb;
	qb.select2("competitors", "registration, startNumber")
		.select("COALESCE(competitors.lastName, '') || ' '  || COALESCE(competitors.firstName, '') AS competitorName")
		.select("lentcards.siid IS NOT NULL OR runs.cardLent AS cardLent")
		.select2("classes", "name")
		.select2("runs", "siId, startTimeMs")
		.from("competitors")
		.joinRestricted("competitors.id", "runs.competitorId", "runs.stageId={{stage_id}} AND runs.isRunning", "INNER JOIN")
		.joinRestricted("runs.siid", "lentcards.siid", "NOT lentcards.ignored")
		.join("competitors.classId", "classes.id")
		.where("COALESCE(substr(competitors.registration, 1, 3), '')='{{club_abbr}}'")
		.orderBy(order_sql_part);
	if(!where_expr.isEmpty()) {
		qb.joinRestricted("classes.id", "classdefs.classId", "classdefs.stageId={{stage_id}}")
			.where(where_expr);
	}
	QVariantMap qpm;
	qpm["stage_id"] = stage_id;
	qf::gui::model::SqlTableModel m2;
	m2.setQueryBuilder(qb);
	m2.setQueryParameters(qpm);
	for(int i=0; i<tt.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt_row = tt.row(i);
		QString club_abbr = tt_row.value("clubAbbr").toString();
		//console.debug("club_abbr:", club_abbr);
		qpm["club_abbr"] = club_abbr;
		m2.setQueryParameters(qpm);
		m2.reload();
		//console.info(reportModel.effectiveQuery());
		auto tt2 = m2.toTreeTable();
		addStartTimeTextToClass(tt2,start00_epoch_sec, start_time_format);
		tt.appendTable(i, tt2);
	}
	if(!where_expr.isEmpty()) {
		// filtered list, skip clubs without competitors
		for(int i = tt.rowCount() - 1; i >= 0; i--) {
			if(tt.row(i).table().rowCount() == 0) {
				tt.removeRow(i);
			}
		}
	}
	return tt;
}

// Reuses the startListClassesTable to get list of runners (optionally with vacants) and flattens
// all classes into a list sorted by start time (within single minute by class & name).
qf::core::utils::TreeTable RunsPlugin::startListStartersTable(int stage_id, const QString &where_expr, quickevent::gui::ReportOptionsDialog::VacantsOption vacants_option)
{
	auto tt_classes = startListClassesTable(stage_id, where_expr, vacants_option, quickevent::gui::ReportOptionsDialog::StartTimeFormat::DayTime);

	qf::core::utils::TreeTable tt;
	tt.setValue("stageId", stage_id);
	tt.setValue("event", getPlugin<EventPlugin>()->eventConfig().toVariantMap());
	tt.setValue("stageStart", getPlugin<EventPlugin>()->stageStartDateTime(stage_id));

	tt.appendColumn("competitors.registration", QMetaType(QMetaType::QString));
	tt.appendColumn("competitors.id", QMetaType(QMetaType::Int));
	tt.appendColumn("competitors.startNumber", QMetaType(QMetaType::Int));
	tt.appendColumn("competitors.country", QMetaType(QMetaType::QString));
	tt.appendColumn("competitorName", QMetaType(QMetaType::QString));
	tt.appendColumn("startTimeMin", QMetaType(QMetaType::Int));
	tt.appendColumn("runs.siId", QMetaType(QMetaType::Int));
	tt.appendColumn("startTimeMs", QMetaType(QMetaType::Int));
	tt.appendColumn("classes.name", QMetaType(QMetaType::QString));
	tt.appendColumn("startTimeText", QMetaType(QMetaType::QString));
	tt.appendColumn("startTimeMsText", QMetaType(QMetaType::QString));

	QList<QVariantMap> start_list;

	for(int i=0; i<tt_classes.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt_class_row = tt_classes.row(i);
		qf::core::utils::TreeTable tt2 = tt_class_row.table();
		QString class_name = tt_class_row.value("classes.name").toString();

		for(int j=0; j<tt2.rowCount(); j++) {
			qf::core::utils::TreeTableRow tt2_row = tt2.row(j);
			QVariantMap competitor_info;

			auto val = [tt2_row](const char* key1, const char* key2) {
				QVariant v = tt2_row.value(key1);
				if (v.isValid()) return v;
				return tt2_row.value(key2);
			};

			competitor_info["competitors.registration"] = val("competitors.registration", "registration");
			competitor_info["competitors.id"] = val("competitors.id", "id");
			competitor_info["competitors.startNumber"] = val("competitors.startNumber", "startNumber");
			competitor_info["competitors.country"] = val("competitors.country", "country");
			competitor_info["competitorName"] = tt2_row.value("competitorName");

			QVariant startTimeMsVar = val("runs.startTimeMs", "startTimeMs");
			competitor_info["startTimeMin"] = startTimeMsVar.toInt() / 1000 / 60;
			competitor_info["runs.siId"] = val("runs.siId", "siId");
			competitor_info["startTimeMs"] = startTimeMsVar;
			competitor_info["classes.name"] = class_name;
			competitor_info["startTimeText"] = tt2_row.value("startTimeText");
			competitor_info["startTimeMsText"] = tt2_row.value("startTimeMsText");

			start_list.append(competitor_info);
		}
	}

	std::ranges::sort(start_list, [](const QVariantMap &competitor_a, const QVariantMap &competitor_b) {
		int time_a = competitor_a["startTimeMs"].toInt();
		int time_b = competitor_b["startTimeMs"].toInt();
		if (time_a != time_b) {
			return time_a < time_b;
		}
		// Within the minute sort by class name and by competitor name, leaving vacants at the end of every class.
		QString class_a = competitor_a["classes.name"].toString();
		QString class_b = competitor_b["classes.name"].toString();
		if (class_a != class_b) {
			return class_a < class_b;
		}
		QString name_a = competitor_a["competitorName"].toString();
		QString name_b = competitor_b["competitorName"].toString();
		if (name_a == vacant_name_sentinel) {
			return false;
		}
		if (name_b == vacant_name_sentinel) {
			return true;
		}
		return name_a < name_b;
	});

	for(const auto &competitor : start_list) {
		int ix = tt.appendRow();
		qf::core::utils::TreeTableRow tt_row = tt.row(ix);
		for(const auto &[key, val] : competitor.asKeyValueRange()) {
			tt_row.setValue(key, val);
		}
		tt.setRow(ix, tt_row);
	}

	return tt;
}

qf::core::utils::TreeTable RunsPlugin::startListClassesNStagesTable(const int stages_count, const QString &where_expr, const quickevent::gui::ReportOptionsDialog::StartTimeFormat start_time_format)
{
	int sel_stage_id = selectedStageId();

	qfs::QueryBuilder qb;
	qb.select2("classes", "id, name")
			.from("classes")
			.orderBy("classes.name");
	if(!where_expr.isEmpty())
		qb.where(where_expr);
	qf::gui::model::SqlTableModel m;
	m.setQueryBuilder(qb);
	m.reload();
	auto tt = m.toTreeTable();
	tt.setValue("stageId", sel_stage_id);
	tt.setValue("event", getPlugin<EventPlugin>()->eventConfig().toVariantMap());
	tt.setValue("stageStart", getPlugin<EventPlugin>()->stageStartDateTime(sel_stage_id));
	QVector<qint64> start00_epoch_sec;
	for(int stage_id = 1; stage_id <= stages_count; stage_id++) {
		start00_epoch_sec.push_back(getPlugin<EventPlugin>()->stageStartDateTime(stage_id).toSecsSinceEpoch());
	}
	for(int i=0; i<tt.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt_row = tt.row(i);
		int class_id = tt_row.value("classes.id").toInt();
		qfs::QueryBuilder qb2;
		qb2.select2("competitors", "registration, lastName, firstName, siId, startNumber")
			.select("COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '') AS competitorName")
			.from("competitors")
			.where("competitors.classId={{class_id}}")
			.orderBy("competitors.lastName, competitors.registration");
		for(int stage_id = 1; stage_id <= stages_count; stage_id++) {
			QString runs_table = "runs" + QString::number(stage_id);
			qb2.select2(runs_table, "siid, startTimeMs, isRunning")
				.joinRestricted("competitors.id"
								, "runs.competitorId AS " + runs_table, runs_table + ".stageId=" + QString::number(stage_id) + " AND " + runs_table + ".isRunning");
		}
		QVariantMap qpm;
		qpm["class_id"] = class_id;
		qf::gui::model::SqlTableModel m2;
		m2.setQueryBuilder(qb2);
		m2.setQueryParameters(qpm);
		//qfInfo() << m2.effectiveQuery();
		m2.reload();
		auto tt2 = m2.toTreeTable();
		addStartTimeTextToClass(tt2,stages_count,start00_epoch_sec, start_time_format);
		tt.appendTable(i, tt2);
	}
	return tt;
}

qf::core::utils::TreeTable RunsPlugin::startListClubsNStagesTable(const int stages_count, const quickevent::gui::ReportOptionsDialog::StartTimeFormat start_time_format)
{
	int sel_stage_id = selectedStageId();

	QString qs1 = "SELECT COALESCE(substr(registration, 1, 3), '') AS clubAbbr FROM competitors GROUP BY clubAbbr ORDER BY clubAbbr";
	QString qs = "SELECT t2.clubAbbr, clubs.name FROM ( " + qs1 + " ) AS t2"
			+ " LEFT JOIN clubs ON t2.clubAbbr=clubs.abbr"
			+ " ORDER BY t2.clubAbbr";
	qf::gui::model::SqlTableModel m;
	m.setQuery(qs);
	m.reload();
	auto tt = m.toTreeTable();
	tt.setValue("stageId", sel_stage_id);
	tt.setValue("event", getPlugin<EventPlugin>()->eventConfig().toVariantMap());
	tt.setValue("stageStart", getPlugin<EventPlugin>()->stageStartDateTime(sel_stage_id));
	{
		qf::core::utils::TreeTableColumn c = tt.column(0);
#if QT_VERSION_MAJOR >= 6
		c.setType(qMetaTypeId<QString>()); // sqlite returns clubAbbr column as QVariant::Invalid, set correct type
#else
		c.setType(QVariant::String); // sqlite returns clubAbbr column as QVariant::Invalid, set correct type
#endif
		tt.setColumn(0, c);
	}
	//console.info(tt.toString());
	QVector<qint64> start00_epoch_sec;
	for(int stage_id = 1; stage_id <= stages_count; stage_id++) {
		start00_epoch_sec.push_back(getPlugin<EventPlugin>()->stageStartDateTime(stage_id).toSecsSinceEpoch());
	}
	for(int i=0; i<tt.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt_row = tt.row(i);
		QString club_abbr = tt_row.value("clubAbbr").toString();
		qfs::QueryBuilder qb2;
		qb2.select2("competitors", "registration, siId, startNumber")
				.select("COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '') AS competitorName")
				.select2("classes", "name")
				.from("competitors")
				.join("competitors.classId", "classes.id")
				.where("substr(competitors.registration, 1, 3)='{{club_abbr}}'")
				.orderBy("classes.name, competitors.lastName");
		for(int stage_id = 1; stage_id <= stages_count; stage_id++) {
			QString runs_table = "runs" + QString::number(stage_id);
			qb2.select2(runs_table, "siid, startTimeMs, isRunning")
				.joinRestricted("competitors.id"
								, "runs.competitorId AS " + runs_table, runs_table + ".stageId=" + QString::number(stage_id) + " AND " + runs_table + ".isRunning");
		}
		QVariantMap qpm;
		qpm["club_abbr"] = club_abbr;
		qf::gui::model::SqlTableModel m2;
		m2.setQueryBuilder(qb2);
		m2.setQueryParameters(qpm);
		//qfInfo() << m2.effectiveQuery();
		m2.reload();
		auto tt2 = m2.toTreeTable();
		addStartTimeTextToClass(tt2,stages_count,start00_epoch_sec, start_time_format);
		tt.appendTable(i, tt2);
	}
	return tt;
}

// int RunsPlugin::editCompetitor(int id, int mode)
// {
// 	qfLogFuncFrame() << "id:" << id;
// 	auto *w = new CompetitorWidget();
// 	w->setWindowTitle(tr("Edit Competitor"));
// 	qfd::Dialog dlg(QDialogButtonBox::Save | QDialogButtonBox::Cancel, m_partWidget);
// 	dlg.setDefaultButton(QDialogButtonBox::Save);
// 	dlg.setCentralWidget(w);
// 	w->load(id, (qfm::DataDocument::RecordEditMode)mode);
// 	return dlg.exec();
// }

void RunsPlugin::report_startListClasses()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	quickevent::gui::ReportOptionsDialog dlg(getPlugin<EventPlugin>()->stageCount(), fwk);
	dlg.setPersistentSettingsId("startListClassesReportOptions");
	dlg.loadPersistentSettings();
	dlg.setCurrentStageId(getPlugin<EventPlugin>()->currentStageId());
	dlg.setStartListOptionsVisible(true);
	dlg.setStartModeVisible(true);
	dlg.setPageLayoutVisible(true);
	dlg.setStartTimeFormatVisible(true);
	if(dlg.exec()) {
		int stage_id = selectedStageId();
		auto tt = startListClassesTable(stage_id, addStartModeCondition(dlg.sqlWhereExpression(stage_id), dlg.options().startMode()), dlg.startListPrintVacantsOption(), dlg.startTimeFormat());
		auto opts = dlg.optionsMap();
		QVariantMap props;
		props["options"] = opts;
		props["eventConfig"] = getPlugin<EventPlugin>()->eventConfig().toVariantMap();
		props["stageId"] = stage_id;
		props["stageConfig"] = getPlugin<EventPlugin>()->stageConfig(stage_id).toVariantMap();
		qf::gui::reports::ReportViewWidget::showReport(fwk
										, findReportFile("startList_classes.qrep")
									, tt.toVariant()
									, tr("Start list by classes")
									, "printStartList"
									, props
									);

	}
}

void RunsPlugin::report_startListClubs()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	quickevent::gui::ReportOptionsDialog dlg(getPlugin<EventPlugin>()->stageCount(), fwk);
	dlg.setPersistentSettingsId("startListClubsReportOptions");
	dlg.loadPersistentSettings();
	dlg.setCurrentStageId(getPlugin<EventPlugin>()->currentStageId());
	dlg.setClassFilterVisible(false);
	dlg.setStartListOptionsVisible(true);
	dlg.setStartListPrintVacantsVisible(true);
	dlg.setStartModeVisible(true);
	dlg.setPageLayoutVisible(true);
	dlg.setStartTimeFormatVisible(true);
	dlg.setStartlistOrderFirstByVisible(true);
	if(dlg.exec()) {
		int stage_id = selectedStageId();
		auto tt = startListClubsTable(stage_id, dlg.startTimeFormat(), dlg.startlistOrderFirstBy(), addStartModeCondition(dlg.sqlWhereExpression(stage_id), dlg.options().startMode()));
		auto opts = dlg.optionsMap();
		QVariantMap props;
		props["options"] = opts;
		props["eventConfig"] = getPlugin<EventPlugin>()->eventConfig().toVariantMap();
		props["stageId"] = stage_id;
		props["stageConfig"] = getPlugin<EventPlugin>()->stageConfig(stage_id).toVariantMap();
		qf::gui::reports::ReportViewWidget::showReport(fwk
										, findReportFile("startList_clubs.qrep")
									, tt.toVariant()
									, tr("Start list by clubs")
									, "printStartList"
									, props
									);
	}
}

void RunsPlugin::report_startListStarters()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	quickevent::gui::ReportOptionsDialog dlg(getPlugin<EventPlugin>()->stageCount(), fwk);
	dlg.setPersistentSettingsId("startListStartersReportOptions");
	dlg.loadPersistentSettings();
	dlg.setCurrentStageId(getPlugin<EventPlugin>()->currentStageId());
	dlg.setClassFilterVisible(true);
	dlg.setStartListOptionsVisible(true);
	dlg.setStartListPrintVacantsVisible(true);
	dlg.setStartersOptionsVisible(true);
	dlg.setStartModeVisible(true);
	if(dlg.exec()) {
		int stage_id = selectedStageId();
		auto tt = startListStartersTable(stage_id, addStartModeCondition(dlg.sqlWhereExpression(stage_id), dlg.options().startMode()), dlg.startListPrintVacantsOption());
		auto opts = dlg.optionsMap();
		QVariantMap props;
		props["options"] = opts;
		props["eventConfig"] = getPlugin<EventPlugin>()->eventConfig().toVariantMap();
		props["stageId"] = stage_id;
		props["stageConfig"] = getPlugin<EventPlugin>()->stageConfig(stage_id).toVariantMap();
		qf::gui::reports::ReportViewWidget::showReport(fwk
										, findReportFile("startList_starters.qrep")
									, tt.toVariant()
									, tr("Start list for starters")
									, "printStartList"
									, props
									);
	}
}

void RunsPlugin::report_startListClassesNStages()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	quickevent::gui::ReportOptionsDialog dlg(getPlugin<EventPlugin>()->stageCount(), fwk);
	dlg.setPersistentSettingsId("startListClassesNStagesReportOptions");
	dlg.loadPersistentSettings();

	dlg.setStagesCount(getPlugin<EventPlugin>()->currentStageId());
	dlg.setStartListOptionsVisible(true);
	dlg.setVacantsVisible(false);
	dlg.setStagesOptionVisible(true);
	dlg.setClassFilterVisible(true);
	dlg.setColumnCountEnable(false);
	dlg.setStartTimeFormatVisible(true);
	if(dlg.exec()) {
		int stage_id = selectedStageId();
		auto tt = startListClassesNStagesTable(dlg.stagesCount(), dlg.sqlWhereExpression(), dlg.startTimeFormat());
		auto opts = dlg.options();
		//QString report_title = tr("Start list by classes after %1 stages").arg(dlg.stagesCount());
		QVariantMap props;
		props["options"] = opts;
		props["eventConfig"] = getPlugin<EventPlugin>()->eventConfig().toVariantMap();
		props["stageId"] = stage_id;
		props["stageConfig"] = getPlugin<EventPlugin>()->stageConfig(stage_id).toVariantMap();
		//props["reportTitle"] = "report_title";
		//qfDebug() << props;
		//qfDebug() << "dlg.stagesCount():" << dlg.stagesCount() << opts.stagesCount();
		qf::gui::reports::ReportViewWidget::showReport(fwk
									, findReportFile("startList_classes_nstages.qrep")
									, tt.toVariant()
									, tr("Start list by classes for %n stage(s)", "", dlg.stagesCount())
									, "printStartList"
									, props
									);
	}
}

void RunsPlugin::report_startListClubsNStages()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	quickevent::gui::ReportOptionsDialog dlg(getPlugin<EventPlugin>()->stageCount(), fwk);
	dlg.setPersistentSettingsId("startListClubsNStagesReportOptions");
	dlg.loadPersistentSettings();

	dlg.setStagesCount(getPlugin<EventPlugin>()->stageCount());
	dlg.setStartListOptionsVisible(true);
	dlg.setVacantsVisible(false);
	dlg.setStagesOptionVisible(true);
	dlg.setClassFilterVisible(false);
	dlg.setColumnCountEnable(false);
	dlg.setStartTimeFormatVisible(true);
	if(dlg.exec()) {
		int stage_id = selectedStageId();
		auto tt = startListClubsNStagesTable(dlg.stagesCount(), dlg.startTimeFormat());
		auto opts = dlg.optionsMap();
		//QString report_title = tr("Start list by classes after %1 stages").arg(dlg.stagesCount());
		QVariantMap props;
		props["options"] = opts;
		props["eventConfig"] = getPlugin<EventPlugin>()->eventConfig().toVariantMap();
		props["stageId"] = stage_id;
		props["stageConfig"] = getPlugin<EventPlugin>()->stageConfig(stage_id).toVariantMap();
		//props["reportTitle"] = "report_title";
		//qfInfo() << props;
		qf::gui::reports::ReportViewWidget::showReport(fwk
									, findReportFile("startList_clubs_nstages.qrep")
									, tt.toVariant()
									, tr("Start list by clubs for %n stage(s)", "", dlg.stagesCount())
									, "printStartList"
									, props
									);
	}
}

void RunsPlugin::report_resultsClasses()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	quickevent::gui::ReportOptionsDialog dlg(getPlugin<EventPlugin>()->stageCount(), fwk);
	dlg.setPersistentSettingsId("resultsClassesReportOptions");
	dlg.loadPersistentSettings();
	dlg.setResultOptionsVisible(true);
	//dlg.setPageLayoutVisible(false);
	if(dlg.exec()) {
		int stage_id = selectedStageId();
		auto sql_where = dlg.sqlWhereExpression();
		auto tt = currentStageResultsTable(sql_where, dlg.resultNumPlaces(), dlg.options().isResultExcludeDisq());
		auto opts = dlg.optionsMap();
		QVariantMap props;
		props["options"] = opts;
		props["eventConfig"] = getPlugin<EventPlugin>()->eventConfig().toVariantMap();
		props["stageId"] = stage_id;
		props["stageConfig"] = getPlugin<EventPlugin>()->stageConfig(stage_id).toVariantMap();
		qf::gui::reports::ReportViewWidget::showReport(fwk
										, findReportFile("results_stage.qrep")
									, tt.toVariant()
									, tr("Results by classes")
									, "printResults"
									, props
									);

	}
}

void RunsPlugin::report_resultsForSpeaker()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	quickevent::gui::ReportOptionsDialog dlg(getPlugin<EventPlugin>()->stageCount(), fwk);
	dlg.setPersistentSettingsId("resultsClassesSpeakerReportOptions");
	dlg.loadPersistentSettings();
	dlg.setResultOptionsVisible(true);
	//dlg.setPageLayoutVisible(false);
	if(dlg.exec()) {
		int stage_id = selectedStageId();
		auto tt = currentStageResultsTable(dlg.sqlWhereExpression(), dlg.resultNumPlaces(), dlg.options().isResultExcludeDisq());
		auto opts = dlg.optionsMap();
		QVariantMap props;
		props["options"] = opts;
		props["eventConfig"] = getPlugin<EventPlugin>()->eventConfig().toVariantMap();
		props["stageId"] = stage_id;
		props["stageConfig"] = getPlugin<EventPlugin>()->stageConfig(stage_id).toVariantMap();
		//props["stageCount"] = getPlugin<EventPlugin>()->eventConfig()->stageCount();
		//props["stageNumber"] = selectedStageId();
		qf::gui::reports::ReportViewWidget::showReport(fwk
										, findReportFile("results_stageSpeaker.qrep")
									, tt.toVariant()
									, tr("Results by classes")
									, "printResultsSpeaker"
									, props
									);
	}
}

void RunsPlugin::report_resultsAwards()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	QVariantMap opts;
	opts["stageId"] = getPlugin<EventPlugin>()->currentStageId();
	opts = editPrintAwardsOptionsInDialog(opts);
	QString rep_path = opts.value("reportPath").toString();
	if(rep_path.isEmpty())
		return;

	// no awards for classes with unordered results
	QString class_filter = QStringLiteral("classdefs.resultListMode='%1'").arg(ClassDef::resultListModeToString(ClassDef::ResultListMode::Default));
	if(const QString opts_filter = opts.value("classFilter").toString(); !opts_filter.isEmpty()) {
		class_filter = '(' + opts_filter + ") AND " + class_filter;
	}
	auto tt = stageResultsTable(opts.value("stageId").toInt(), class_filter, opts.value("numPlaces").toInt(), /*exclude_disq=*/true);
	tt.setValue("event", getPlugin<EventPlugin>()->eventConfig().toVariantMap());
	tt.setValue("stageStart", getPlugin<EventPlugin>()->stageStartDateTime(opts.value("stageId").toInt()));

	if(rep_path.endsWith(QStringLiteral(".typ"))) {
		auto [typ, images] = AwardDesigner::loadTypstTemplate(Plugin::reportFileCache()->localReportFile(rep_path));
		if(typ.isEmpty()) {
			qfWarning() << "Cannot load Typst award template:" << rep_path;
			return;
		}
		AwardTypstRenderer renderer(typ, images);
		auto pages = renderer.collectRunsPagesData(tt, getPlugin<EventPlugin>()->eventConfig());
		AwardReportViewWidget::showReport(typ, images, pages, fwk);
		return;
	}
	qfWarning() << "Unsupported award template:" << rep_path;
}

void RunsPlugin::report_resultsNStages()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	quickevent::gui::ReportOptionsDialog dlg(getPlugin<EventPlugin>()->stageCount(), fwk);
	dlg.setPersistentSettingsId("resultsClassesNStagesReportOptions");
	dlg.loadPersistentSettings();
	dlg.setStagesCount(getPlugin<EventPlugin>()->currentStageId());
	dlg.setResultOptionsVisible(true);
	dlg.setStagesOptionVisible(true);
	if(!dlg.exec())
		return;
	auto opts = dlg.options();
	auto tt = nstagesResultsTable(dlg.sqlWhereExpression(), dlg.stagesCount(), opts.resultNumPlaces(), opts.isResultExcludeDisq());
	QVariantMap props;
	props["stagesCount"] = dlg.stagesCount();
	props["options"] = opts;
	props["eventConfig"] = getPlugin<EventPlugin>()->eventConfig().toVariantMap();
	qf::gui::reports::ReportViewWidget::showReport(fwk
								, findReportFile("results_nstages.qrep")
								, tt.toVariant()
								, tr("Results after %n stage(s)", "", dlg.stagesCount())
								, "printResultsNStages"
								, props
							  );
}

void RunsPlugin::report_resultsNStagesSpeaker()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	quickevent::gui::ReportOptionsDialog dlg(getPlugin<EventPlugin>()->stageCount(), fwk);
	dlg.setPersistentSettingsId("resultsClassesNStagesSpeakerReportOptions");
	dlg.loadPersistentSettings();
	dlg.setStagesCount(getPlugin<EventPlugin>()->currentStageId());
	dlg.setResultOptionsVisible(true);
	dlg.setStagesOptionVisible(true);
	if(!dlg.exec())
		return;
	auto opts = dlg.options();
	auto tt = nstagesResultsTable(dlg.sqlWhereExpression(), dlg.stagesCount(), opts.resultNumPlaces(), opts.isResultExcludeDisq());
	QVariantMap props;
	props["stagesCount"] = dlg.stagesCount();
	props["options"] = opts;
	props["eventConfig"] = getPlugin<EventPlugin>()->eventConfig().toVariantMap();
	qf::gui::reports::ReportViewWidget::showReport(fwk
								, findReportFile("results_nstagesSpeaker.qrep")
								, tt.toVariant()
								, tr("Results after %n stage(s)", "", dlg.stagesCount())
								, "printResultsNStagesWide"
								, props
							);
}

void RunsPlugin::report_nStagesAwards()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	QVariantMap opts;
	opts["stageId"] = getPlugin<EventPlugin>()->currentStageId();
	opts = editPrintAwardsOptionsInDialog(opts);
	QString rep_path = opts.value("reportPath").toString();
	if(rep_path.isEmpty())
		return;

	auto tt = nstagesResultsTable(opts.value("classFilter").toString(), opts.value("stageId").toInt(), opts.value("numPlaces").toInt(), /*exclude_disq=*/true);
	tt.setValue("event", getPlugin<EventPlugin>()->eventConfig().toVariantMap());
	tt.setValue("stageStart", getPlugin<EventPlugin>()->stageStartDateTime(opts.value("stageId").toInt()));

	if(rep_path.endsWith(QStringLiteral(".typ"))) {
		auto [typ, images] = AwardDesigner::loadTypstTemplate(findReportFile(rep_path));
		if(typ.isEmpty()) {
			qfWarning() << "Cannot load Typst award template:" << rep_path;
			return;
		}
		AwardTypstRenderer renderer(typ, images);
		auto pages = renderer.collectRunsPagesData(tt, getPlugin<EventPlugin>()->eventConfig());
		AwardReportViewWidget::showReport(typ, images, pages, fwk);
		return;
	}
	qfWarning() << "Unsupported award template:" << rep_path;
}

void RunsPlugin::report_resultsPointsNStagesCondensed()
{
	auto *ep = getPlugin<EventPlugin>();
	const auto &ec = ep->eventConfig();
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	quickevent::gui::ReportOptionsDialog dlg(getPlugin<EventPlugin>()->stageCount(), fwk);
	dlg.setPersistentSettingsId("resultsPointsNStagesReportOptions");
	dlg.loadPersistentSettings();
	dlg.setStagesCount(ep->currentStageId());
	dlg.setResultOptionsVisible(true);
	dlg.setStagesOptionVisible(true);
	if (!dlg.exec())
		return;
	int stages_count = ep->currentStageId();
	int max_points = ec.pointResultsMaxPoints > 0 ? ec.pointResultsMaxPoints : 1000;
	int best_results_count = ec.pointResultsBestResultsCount;
	auto opts = dlg.options();
	auto tt = nstagesPointResultsTable(dlg.sqlWhereExpression(), dlg.stagesCount(), max_points, opts.resultNumPlaces(), opts.isResultExcludeDisq(), best_results_count);
	QVariantMap props;
	props["stagesCount"] = stages_count;
	props["options"] = opts;
	props["eventConfig"] = ec.toVariantMap();
	qf::gui::reports::ReportViewWidget::showReport(fwk
												, findReportFile("results_nstages_points_condensed.qrep")
											, tt.toVariant()
											, tr("Points after %n stage(s)", "", stages_count)
											, "printResultsPointsCondensed"
											, props
											);
}

void RunsPlugin::report_resultsPointsNStages()
{
	auto *ep = getPlugin<EventPlugin>();
	const auto &ec = ep->eventConfig();
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	quickevent::gui::ReportOptionsDialog dlg(getPlugin<EventPlugin>()->stageCount(), fwk);
	dlg.setPersistentSettingsId("resultsPointsNStagesReportOptions");
	dlg.loadPersistentSettings();
	dlg.setStagesCount(ep->currentStageId());
	dlg.setResultOptionsVisible(true);
	dlg.setStagesOptionVisible(true);
	if (!dlg.exec())
		return;
	int max_points = ec.pointResultsMaxPoints > 0 ? ec.pointResultsMaxPoints : 1000;
	int best_results_count = ec.pointResultsBestResultsCount;
	auto opts = dlg.options();
	auto tt = nstagesPointResultsTable(dlg.sqlWhereExpression(), dlg.stagesCount(), max_points, opts.resultNumPlaces(), opts.isResultExcludeDisq(), best_results_count);
	QVariantMap props;
	props["stagesCount"] = dlg.stagesCount();
	props["options"] = opts;
	props["eventConfig"] = getPlugin<EventPlugin>()->eventConfig().toVariantMap();
	qf::gui::reports::ReportViewWidget::showReport(fwk
										, findReportFile("results_nstages_points.qrep")
										, tt.toVariant()
										, tr("Results by points after %n stage(s)", "", dlg.stagesCount())
										, "printResultsPointsNStages"
										, props
										);
}

namespace {
void append_list(QVariantList &lst, const QVariantList &new_lst)
{
	lst.insert(lst.count(), new_lst);
}
}
void RunsPlugin::export_startListClassesHtml()
{
	qf::core::utils::TreeTable tt1 = startListClassesTable(selectedStageId(), "", quickevent::gui::ReportOptionsDialog::VacantsOption::OnlyRunners, quickevent::gui::ReportOptionsDialog::StartTimeFormat::DayTime);
	QVariantList body{QStringLiteral("body")};
	QString h1_str = "{{documentTitle}}";
	QVariantMap event = tt1.value("event").toMap();
	if(event.value("stageCount").toInt() > 1)
		h1_str = "E" + tt1.value("stageId").toString() + " " + h1_str;
	append_list(body, QVariantList{"h1", QVariantMap{{"id", "home"}}, h1_str});
	append_list(body, QVariantList{"h2", event.value("name")});
	append_list(body, QVariantList{"h3", event.value("place")});
	append_list(body, QVariantList{"h3", tt1.value("stageStart")});
	QVariantList div1{"div"};
	for(int i=0; i<tt1.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt1_row = tt1.row(i);
		append_list(div1,
					QVariantList{
						"a",
						QVariantMap{{"href", "#class_" + tt1_row.value("classes.name").toString()}},
						tt1_row.value("classes.name"),
					});
	}
	append_list(body, div1);
	for(int i=0; i<tt1.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt1_row = tt1.row(i);
		div1 = QVariantList{
				"h2",
				QVariantList{
					"a",
					QVariantMap{{"name", "class_" + tt1_row.value(QStringLiteral("classes.name")).toString()}},
					tt1_row.value("classes.name")
				}
			};
		append_list(body, div1);
		QVariantList table{"table"};
		{
			QVariantList ltr{
				"tr",
				QVariantList{"td", QVariantMap{{"colspan", "3"}},
							 tr("length:"), tt1_row.value("courses.length"),
									 " ",
									 tr("climb:"), tt1_row.value("courses.climb")
							},
				QVariantList{"td", QVariantMap{{"colspan", "4"}, {"align", "right"}},
							 QVariantList{"a", QVariantMap{{"href", "#home"}}, tr("Top") },
							},
			};
			append_list(table, ltr);
		}
		qf::core::utils::TreeTable tt2 = tt1.row(i).table();
		bool show_start_number = false;
		for(int j=0; j<tt2.rowCount(); j++) {
			if (tt2.row(j).value(QStringLiteral("startNumber")).toInt() > 0)
				show_start_number = true;
		}
		QVariantList trr{"tr"};
		if (show_start_number)
			append_list(trr, QVariantList{"th", tr("St. Num")});
		append_list(trr, QVariantList{"th", tr("Name")});
		append_list(trr,QVariantList{"th", tr("Registration")});
		append_list(trr,QVariantList{"th", tr("SI")});
		append_list(trr,QVariantList{"th", QVariantMap{{"colspan", "3"}}, tr("Start")});
		append_list(table, trr);
		for(int j=0; j<tt2.rowCount(); j++) {
			qf::core::utils::TreeTableRow tt2_row = tt2.row(j);
			QVariantList trr{"tr"};
			if(j % 2)
				trr << QVariantMap{{"class", "odd"}};
			if (tt2_row.value(QStringLiteral("startNumber")).toInt() > 0)
				append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("startNumber"))});
			else if (show_start_number)
				append_list(trr, QVariantList{"td", ""});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("competitorName"))});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("registration"))});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("runs.siId"))});
			append_list(trr, QVariantList{"td", QVariantMap{{"align", "right"}}, quickevent::core::og::TimeMs(tt2_row.value("startTimeMs").toInt()).toString() });
			append_list(trr, QVariantList{"td", "="});
			append_list(trr, QVariantList{"td", QVariantMap{{"align", "right"}}, tt2_row.value(QStringLiteral("startTimeText")) });
			append_list(table, trr);
		}
		append_list(body, table);
	}
	QString file_name = QDir::tempPath() + "/quickevent/e" + tt1.value("stageId").toString();
	if(QDir().mkpath(file_name)) {
		QString default_file_name = "startlist-classes.html";
		file_name += "/" + default_file_name;
//		QVariantMap options;
		qf::core::utils::HtmlUtils::FromHtmlListOptions opts;
		opts.setDocumentTitle(tr("Start list by classes"));
		QString str = qf::core::utils::HtmlUtils::fromHtmlList(body, opts);
		QFile f(file_name);
		if(f.open(QFile::WriteOnly)) {
			f.write(str.toUtf8());
			f.close();
			qfInfo() << "exported:" << file_name;
			QDesktopServices::openUrl(QUrl::fromLocalFile(file_name));
		}
	}
}

void RunsPlugin::export_startListClubsHtml()
{
	qf::core::utils::TreeTable tt1 = startListClubsTable(selectedStageId(), quickevent::gui::ReportOptionsDialog::StartTimeFormat::DayTime, quickevent::gui::ReportOptionsDialog::StartlistOrderFirstBy::ClassName);
	QVariantList body{QStringLiteral("body")};
	QString h1_str = "{{documentTitle}}";
	QVariantMap event = tt1.value("event").toMap();
	if(event.value("stageCount").toInt() > 1)
		h1_str = "E" + tt1.value("stageId").toString() + " " + h1_str;
	append_list(body, QVariantList{"h1", QVariantMap{{"id", "home"}}, h1_str});
	append_list(body, QVariantList{"h2", event.value("name")});
	append_list(body, QVariantList{"h3", event.value("place")});
	append_list(body, QVariantList{"h3", tt1.value("stageStart")});
	QVariantList div1{"div"};
	for(int i=0; i<tt1.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt1_row = tt1.row(i);
		append_list(div1,
					QVariantList{
						"a",
						QVariantMap{{"href", "#club_" + tt1_row.value("clubAbbr").toString()}},
						tt1_row.value("clubAbbr"),
					});
	}
	append_list(body, div1);
	for(int i=0; i<tt1.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt1_row = tt1.row(i);
		div1 = QVariantList{
				"h2",
				QVariantList{
					"a",
					QVariantMap{{"name", "club_" + tt1_row.value(QStringLiteral("clubAbbr")).toString()}},
					tt1_row.value("clubAbbr")
				}
			};
		append_list(body, div1);
		QVariantList table{"table"};
		{
			QVariantList ltr{
				"tr",
				QVariantList{"td", QVariantMap{{"colspan", "4"}},
							 tt1_row.value("name")
							},
				QVariantList{"td", QVariantMap{{"colspan", "4"}, {"align", "right"}},
							 QVariantList{"a", QVariantMap{{"href", "#home"}}, tr("Top") },
							},
			};
			append_list(table, ltr);
		}
		qf::core::utils::TreeTable tt2 = tt1_row.table();
		bool show_start_number = false;
		for(int j=0; j<tt2.rowCount(); j++) {
			if (tt2.row(j).value(QStringLiteral("startNumber")).toInt() > 0)
				show_start_number = true;
		}
		QVariantList trr{"tr"};
		if (show_start_number)
			append_list(trr, QVariantList{"th", tr("St. Num")});
		append_list(trr, QVariantList{"th", tr("Class")});
		append_list(trr, QVariantList{"th", tr("Name")});
		append_list(trr,QVariantList{"th", tr("Registration")});
		append_list(trr,QVariantList{"th", tr("SI")});
		append_list(trr,QVariantList{"th", QVariantMap{{"colspan", "3"}}, tr("Start")});
		append_list(table, trr);
		for(int j=0; j<tt2.rowCount(); j++) {
			qf::core::utils::TreeTableRow tt2_row = tt2.row(j);
			QVariantList trr{"tr"};
			if(j % 2)
				trr << QVariantMap{{"class", "odd"}};
			if (tt2_row.value(QStringLiteral("startNumber")).toInt() > 0)
				append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("startNumber"))});
			else if (show_start_number)
				append_list(trr, QVariantList{"td", ""});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("classes.name"))});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("competitorName"))});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("registration"))});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("runs.siId"))});
			append_list(trr, QVariantList{"td", QVariantMap{{"align", "right"}}, quickevent::core::og::TimeMs(tt2_row.value("startTimeMs").toInt()).toString() });
			append_list(trr, QVariantList{"td", "="});
			append_list(trr, QVariantList{"td", QVariantMap{{"align", "right"}}, tt2_row.value(QStringLiteral("startTimeText")) });
			append_list(table, trr);
		}
		append_list(body, table);
	}
	QString file_name = QDir::tempPath() + "/quickevent/e" + tt1.value("stageId").toString();
	if(QDir().mkpath(file_name)) {
		QString default_file_name = "startlist-clubs.html";
		file_name += "/" + default_file_name;
		qf::core::utils::HtmlUtils::FromHtmlListOptions opts;
		opts.setDocumentTitle(tr("Start list by clubs"));
		QString str = qf::core::utils::HtmlUtils::fromHtmlList(body, opts);
		QFile f(file_name);
		if(f.open(QFile::WriteOnly)) {
			f.write(str.toUtf8());
			f.close();
			qfInfo() << "exported:" << file_name;
			QDesktopServices::openUrl(QUrl::fromLocalFile(file_name));
		}
	}
}

QString RunsPlugin::export_resultsHtmlStage(bool with_laps)
{
	qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
	fwk->showProgress(tr("Preparing data"), 1, 2);
	int stage_id = selectedStageId();
	QString file_dir = QDir::tempPath() + "/quickevent/e" + QString::number(stage_id);
	qf::core::utils::TreeTable tt1 = stageResultsTable(stage_id, QString(), 0, false, true);
	QVariantList body{QStringLiteral("body")};
	QString h1_str = "{{documentTitle}}";
	const QVariantMap event = getPlugin<EventPlugin>()->eventConfig().toVariantMap();
	if(event.value("stageCount").toInt() > 1)
		h1_str = "E" + QString::number(stage_id) + " " + h1_str;
	append_list(body, QVariantList{"h1", QVariantMap{{"id", "home"}}, h1_str});
	append_list(body, QVariantList{"h2", event.value("name")});
	append_list(body, QVariantList{"h3", event.value("place")});
	append_list(body, QVariantList{"h3", getPlugin<EventPlugin>()->stageStartDateTime(stage_id)});
	QVariantList div1{"div"};
	for(int i=0; i<tt1.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt1_row = tt1.row(i);
		append_list(div1,
					QVariantList{
						"a",
						QVariantMap{{"href", "#class_" + tt1_row.value("classes.name").toString()}},
						tt1_row.value("classes.name"),
					});
	}
	append_list(body, div1);
	int progress_cnt = tt1.rowCount();
	int progress_ix = 0;
	for(int i=0; i<tt1.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt1_row = tt1.row(i);
		QString class_name = tt1_row.value(QStringLiteral("classes.name")).toString();
		fwk->showProgress(tr("Procesing class %1").arg(class_name), progress_ix++, progress_cnt);
		QString laps_file_name = file_dir + "/results_" + class_name + ".html";
		// no laps for class without times
		const bool class_laps = with_laps && ClassDef::resultListModeFromString(tt1_row.value(QStringLiteral("classdefs.resultListMode")).toString()) != ClassDef::ResultListMode::UnorderedNoTimes;
		div1 = QVariantList{
				"h2",
				QVariantList{ "a", QVariantMap{{"name", "class_" + class_name}},
					tt1_row.value("classes.name")
				}
			};
		append_list(body, div1);
		QVariantList table{"table"};
		{
			QVariantList ltr{
				"tr",
				QVariantList{"td", QVariantMap{{"colspan", "4"}},
							 tr("length:"), tt1_row.value("courses.length"),
									 " ",
									 tr("climb:"), tt1_row.value("courses.climb")
							},
				QVariantList{"td", QVariantMap{{"colspan", "2"}, {"align", "right"}},
							class_laps? QVariantList{"a",  QVariantMap{ {"href", "results_" + class_name + ".html"} }, tr("Splits") }: QVariantList{},
							QVariantList{"a", QVariantMap{{"href", "#home"}}, tr("Top") },
							},
			};
			append_list(table, ltr);
		}
		qf::core::utils::TreeTable tt2 = tt1.row(i).table();
		QVariantList trr{"tr",
					QVariantList{"th", tr("Place")},
					QVariantList{"th", tr("Name")},
					QVariantList{"th", tr("Registration")},
					QVariantList{"th", tr("Club")},
					QVariantList{"th", tr("Time")},
					QVariantList{"th", tr("Loss")},
				};
		append_list(table, trr);
		for(int j=0; j<tt2.rowCount(); j++) {
			qf::core::utils::TreeTableRow tt2_row = tt2.row(j);
			QVariantList trr{"tr"};
			if(j % 2)
				trr << QVariantMap{{"class", "odd"}};
			append_list(trr, QVariantList{"td", QVariantMap{{"align", "right"}}, tt2_row.value(QStringLiteral("pos"))});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("competitorName"))});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("registration"))});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("clubs.name"))});
			const ClassDef::ResultListMode result_list_mode = ClassDef::resultListModeFromString(tt2_row.value(QStringLiteral("resultListMode")).toString());
			const bool no_times = result_list_mode == ClassDef::ResultListMode::UnorderedNoTimes;
			const bool unordered = no_times || result_list_mode == ClassDef::ResultListMode::Unordered;
			append_list(trr, QVariantList{"td", QVariantMap{{"align", "right"}}, no_times? QString(): quickevent::core::og::TimeMs::fromVariant(tt2_row.value("timeMs")).toString()});

			auto run_status = quickevent::core::RunStatus::fromTreeTableRow(tt2_row);
			QString loss_str;
			if (unordered) {
				loss_str = run_status.isOk()? QString(): run_status.toString();
			}
			else if (run_status.isOk()) {
				loss_str = quickevent::core::og::TimeMs::fromVariant(tt2_row.value("loss")).toString();
				if(!loss_str.isEmpty())
					loss_str = "+" + loss_str;
			}
			else {
				loss_str = run_status.toString();
			}
			append_list(trr, QVariantList{"td", QVariantMap{{"align", "right"}}, loss_str});
			append_list(table, trr);
		}
		append_list(body, table);
		if(class_laps) {
			exportResultsHtmlStageWithLaps(laps_file_name, tt2, stage_id);
		}
	}
	fwk->hideProgress();
	if(QDir().mkpath(file_dir)) {
		QString file_name = file_dir + "/results.html";
		qf::core::utils::HtmlUtils::FromHtmlListOptions opts;
		opts.setDocumentTitle(tr("Stage results"));
		QString str = qf::core::utils::HtmlUtils::fromHtmlList(body, opts);
		QFile f(file_name);
		if(f.open(QFile::WriteOnly)) {
			f.write(str.toUtf8());
			f.close();
			qfInfo() << "exported:" << file_name;
			QDesktopServices::openUrl(QUrl::fromLocalFile(file_name));
			return file_name;
		}
	}
	return QString();
}

void RunsPlugin::export_resultsHtmlStageWithLaps()
{
	QString fn = export_resultsHtmlStage(true);
	qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
	if(fn.isEmpty())
		QMessageBox::warning(fwk, tr("Warning"), tr("Export error"));
	else
		QMessageBox::information(fwk, tr("Information"), tr("Results exported to %1").arg(fn));
}

void RunsPlugin::export_resultsHtmlNStages()
{
	const QString sql_where_expr;
	const int stages_cnt = getPlugin<EventPlugin>()->stageCount();
	//const int curr_stage = getPlugin<EventPlugin>()->currentStageId();
	int stage_id = selectedStageId();
	const int num_places = std::numeric_limits<int>::max();
	const bool exclude_disq = stage_id < stages_cnt;
	qff::MainWindow *fwk = qff::MainWindow::frameWork();

	auto tt1 = nstagesResultsTable(sql_where_expr, stage_id, num_places, exclude_disq);
	tt1.setValue("event", getPlugin<EventPlugin>()->eventConfig().toVariantMap());
	//tt.setValue("stageStart", getPlugin<EventPlugin>()->stageStartDateTime(stages_count));

	QString file_dir = QDir::tempPath() + "/quickevent/overall-e" + QString::number(stage_id);
	QVariantList body{QStringLiteral("body")};
	QVariantMap event = tt1.value("event").toMap();
	QString h1_str = tr("Overall results after stage %1").arg(stage_id);
	append_list(body, QVariantList{"h1", QVariantMap{{"id", "home"}}, h1_str});
	append_list(body, QVariantList{"h2", event.value("name")});
	append_list(body, QVariantList{"h3", event.value("place")});
	append_list(body, QVariantList{"h3", tt1.value("stageStart")});
	QVariantList div1{"div"};
	for(int i=0; i<tt1.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt1_row = tt1.row(i);
		append_list(div1,
					QVariantList{
						"a",
						QVariantMap{{"href", "#class_" + tt1_row.value("classes.name").toString()}},
						tt1_row.value("classes.name"),
					});
	}
	append_list(body, div1);
	int progress_cnt = tt1.rowCount();
	int progress_ix = 0;
	for(int i=0; i<tt1.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt1_row = tt1.row(i);
		QString class_name = tt1_row.value(QStringLiteral("classes.name")).toString();
		fwk->showProgress(tr("Procesing class %1").arg(class_name), progress_ix++, progress_cnt);
		//QString laps_file_name = file_dir + "/results_" + class_name + ".html";
		div1 = QVariantList{
				"h2",
				QVariantList{ "a", QVariantMap{{"name", "class_" + class_name}},
					tt1_row.value("classes.name")
				}
			};
		append_list(body, div1);
		QVariantList table{"table"};
		{
			QVariantList ltr{
				"tr",
				QVariantList{"td", QVariantMap{{"colspan", QString::number(6 + 2*stage_id)}, {"align", "right"}},
							QVariantList{"a", QVariantMap{{"href", "#home"}}, tr("Top") },
							},
			};
			append_list(table, ltr);
		}
		qf::core::utils::TreeTable tt2 = tt1.row(i).table();
		QVariantList trr{"tr",
					QVariantList{"th", tr("Place")},
					QVariantList{"th", tr("Name")},
					QVariantList{"th", tr("Registration")},
					QVariantList{"th", tr("Club")},
				};
		for (int i = 1; i <= stage_id; ++i) {
			append_list(trr, QVariantList{"th",
							  QVariantMap{{"colspan", QString::number(2)}},
							  tr("Stage %1").arg(i)
						});
		}
		append_list(trr, QVariantList{"th", tr("Time")});
		append_list(trr, QVariantList{"th", tr("Loss")});

		append_list(table, trr);
		auto time_to_str = [](int msec) {
			if(msec == UNREAL_TIME_MSEC)
				return vacant_name_sentinel;
			quickevent::core::og::TimeMs t(msec);
			return t.toString();
		};
		auto pos_to_str = [](const QString &pos) {
			if(pos.isEmpty())
				return pos;
			return '(' + pos + ')';
		};
		auto loss_to_str = [](int msec) {
			if(msec == UNREAL_TIME_MSEC)
				return QString();
			quickevent::core::og::TimeMs t(msec);
			return '+' + t.toString();
		};
		for(int j=0; j<tt2.rowCount(); j++) {
			qf::core::utils::TreeTableRow tt2_row = tt2.row(j);
			QVariantList trr{"tr"};
			if(j % 2)
				trr << QVariantMap{{"class", "odd"}};
			append_list(trr, QVariantList{"td", QVariantMap{{"align", "right"}}, tt2_row.value(QStringLiteral("pos"))});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("competitorName"))});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("registration"))});
			append_list(trr, QVariantList{"td", tt2_row.value(QStringLiteral("clubs.name"))});

			for (int i = 1; i <= stage_id; ++i) {
				append_list(trr, QVariantList{"td", QVariantMap{{"style", "text-align:right;width:6em"}}, time_to_str(tt2_row.value("timeMs" + QString::number(i)).toInt())});
				append_list(trr, QVariantList{"td", QVariantMap{{"align", "right"}}, pos_to_str(tt2_row.value("pos" + QString::number(i)).toString())});
			}

			append_list(trr, QVariantList{"td", QVariantMap{{"style", "text-align:right;width:7em"}}, time_to_str(tt2_row.value("timeMs").toInt())});

			QString loss_str;
			if(tt2_row.value("notCompeting").toBool()) {
				loss_str = tr("NC", "Not Competing");
			}
			else if(tt2_row.value("disqualified").toBool()) {
				loss_str = tr("DISQ");
			}
			else {
				loss_str = loss_to_str(tt2_row.value("timeLossMs").toInt());
			}
			append_list(trr, QVariantList{"td", QVariantMap{{"align", "right"}}, loss_str});
			append_list(table, trr);
		}
		append_list(body, table);
	}
	fwk->hideProgress();
	if(QDir().mkpath(file_dir)) {
		QString file_name = (file_dir + "/overall-results-e%1.html").arg(stage_id);
		qf::core::utils::HtmlUtils::FromHtmlListOptions opts;
		opts.setDocumentTitle(tr("Stage results"));
		QString str = qf::core::utils::HtmlUtils::fromHtmlList(body, opts);
		QFile f(file_name);
		if(f.open(QFile::WriteOnly)) {
			f.write(str.toUtf8());
			f.close();
			qfInfo() << "exported:" << file_name;
			QDesktopServices::openUrl(QUrl::fromLocalFile(file_name));
		}
	}

}

void RunsPlugin::exportResultsHtmlStageWithLaps(const QString &laps_file_name, const qf::core::utils::TreeTable &tt, int stage_id)
{
	qfInfo() << "exporting:" << laps_file_name;
	using TimeMs = quickevent::core::og::TimeMs;
	quickevent::core::CourseDef course{tt.value("course").toMap()};
	QVariantList course_codes = course.codes();
	course_codes << course.finishCode();
	QVariantList body{QStringLiteral("body")};
	QString h1_str = "{{documentTitle}}";
	const QVariantMap event = getPlugin<EventPlugin>()->eventConfig().toVariantMap();
	if(event.value("stageCount").toInt() > 1)
		h1_str = "E" + QString::number(stage_id) + ' ' + tt.value("className").toString() + ' ' + h1_str;
	append_list(body, QVariantList{"h1", QVariantMap{{"id", "home"}}, h1_str});
	append_list(body, QVariantList{"h2", event.value("name")});
	append_list(body, QVariantList{"h3", event.value("place")});
	append_list(body, QVariantList{"h3", getPlugin<EventPlugin>()->stageStartDateTime(stage_id)});
	//QString class_name = tt1_row.value(QStringLiteral("classes.name")).toString();
	QVariantList table{"table", QVariantMap{{QStringLiteral("class"), "btb bbb blb brb"}}};
	{
		QVariantList trr{"tr",
					QVariantList{"th", QVariantMap{{QStringLiteral("class"), "br"}}, tr("Place")},
					QVariantList{"th", QVariantMap{{QStringLiteral("class"), "br"}}, tr("Name")},
					QVariantList{"th", QVariantMap{{QStringLiteral("class"), "br"}}, tr("Time")},
					QVariantList{"th", QVariantMap{{QStringLiteral("class"), "brb"}}, tr("Loss")},
				};
		for(auto i = 0; i < course_codes.size(); ++i) {
			append_list(trr, QVariantList{"th"
										  , QVariantMap{{"class", "br"}, {"colspan", "2"}}
										  , (i < course_codes.size())? QVariant(i++): tr("FIN")});
		}
		append_list(table, trr);
	}
	{
		QVariantList trr{"tr",
					QVariantList{"th", QVariantMap{{QStringLiteral("class"), "br bbb"}}, "\u00A0"},
					QVariantList{"th", QVariantMap{{QStringLiteral("class"), "br bbb"}}, tr("Registration")},
					QVariantList{"th", QVariantMap{{QStringLiteral("class"), "br bbb"}}, "\u00A0"},
					QVariantList{"th", QVariantMap{{QStringLiteral("class"), "brb bbb"}}, "\u00A0"},
				};
		int i = 1;
		for(const auto &v : course_codes) {
			append_list(trr, QVariantList{"th",
										  QVariantMap{{QStringLiteral("class"), "br bbb"}, {"colspan", "2"}},
										  (i++ < course_codes.size())? QVariant(quickevent::core::CodeDef{v.toMap()}.code()): QVariant("\u00A0")});
		}
		append_list(table, trr);
	}
	auto time_to_str = [](const QVariant &v) {
		int msec = v.toInt();
		if(msec == 0)
			return QString();
		return TimeMs(msec).toString();
	};
	auto loss_to_str = [](const QVariant &v) {
		int msec = v.toInt();
		if(msec == 0)
			return QString();
		return '+' + TimeMs(msec).toString();
	};
	auto pos_to_str = [](const QVariant &v) {
		int pos = v.toInt();
		if(pos == 0)
			return QString();
		return QStringLiteral("(%1)").arg(pos);
	};
	QString col_stp_time0 = QStringLiteral("stpTime_0");
	int col_stp_time1_ix = tt.columnIndex(col_stp_time0);
	for(int j=0; j<tt.rowCount(); j++) {
		qf::core::utils::TreeTableRow tt_row = tt.row(j);
		QVariantList trr1{"tr"};
		append_list(trr1, QVariantList{"td", QVariantMap{{"class", "right br"}}, tt_row.value(QStringLiteral("pos"))});
		append_list(trr1, QVariantList{"td", QVariantMap{{QStringLiteral("class"), "bold nowrap br"}}, tt_row.value(QStringLiteral("competitorName"))});
		append_list(trr1, QVariantList{"td", QVariantMap{{"class", "right br"}}, time_to_str(tt_row.value("timeMs"))});
		append_list(trr1, QVariantList{"td", QVariantMap{{"class", "right brb"}}, loss_to_str(tt_row.value("loss"))});
		for(int i=0; i<course_codes.size(); i++) {
			QString css_class = QStringLiteral("right");
			int pos = tt_row.value(col_stp_time1_ix + 4*i + 1).toInt();
			if(pos == 1) css_class += " red";
			else if(pos == 2) css_class += " blue";
			else if(pos == 3) css_class += " green";
			append_list(trr1, QVariantList{"td", QVariantMap{{"class", css_class}}, time_to_str(tt_row.value(col_stp_time1_ix + 4*i + 0))});
			append_list(trr1, QVariantList{"td", QVariantMap{{"class", css_class + " br"}}, pos_to_str(tt_row.value(col_stp_time1_ix + 4*i + 1))});
		}
		append_list(table, trr1);

		QVariantList trr2{"tr", QVariantMap{{QStringLiteral("class"), "odd"}}};
		append_list(trr2, QVariantList{"td", QVariantMap{{QStringLiteral("class"), "br bb"}}, "\u00A0"});
		append_list(trr2, QVariantList{"td", QVariantMap{{QStringLiteral("class"), "br bb"}}, tt_row.value(QStringLiteral("registration"))});

		auto run_status = quickevent::core::RunStatus::fromTreeTableRow(tt_row);
		QString disq_str;
		if (run_status.isOk()) {
			disq_str = "\u00A0";
		}
		else {
			disq_str = run_status.toString();
		}
		append_list(trr2, QVariantList{"td", QVariantMap{{QStringLiteral("class"), "br bb"}}, disq_str});
		append_list(trr2, QVariantList{"td", QVariantMap{{QStringLiteral("class"), "brb bb"}}, "\u00A0"});
		for(int i=0; i<course_codes.size(); i++) {
			QString css_class = QStringLiteral("right");
			int pos = tt_row.value(col_stp_time1_ix + 4*i + 3).toInt();
			if(pos == 1) css_class += " red";
			else if(pos == 2) css_class += " blue";
			else if(pos == 3) css_class += " green";
			append_list(trr2, QVariantList{"td", QVariantMap{{"class", css_class + " bb"}}, time_to_str(tt_row.value(col_stp_time1_ix + 4*i + 2))});
			append_list(trr2, QVariantList{"td", QVariantMap{{"class", css_class + " br bb"}}, pos_to_str(tt_row.value(col_stp_time1_ix + 4*i + 3))});
		}
		append_list(table, trr2);
	}
	append_list(body, table);

	if(QDir().mkpath(QFileInfo(laps_file_name).absolutePath())) {
		qf::core::utils::HtmlUtils::FromHtmlListOptions opts;
		opts.setDocumentTitle(tr("Stage results"));
		QString str = qf::core::utils::HtmlUtils::fromHtmlList(body, opts);
		QFile f(laps_file_name);
		if(f.open(QFile::WriteOnly)) {
			f.write(str.toUtf8());
			f.close();
		}
	}
}

QString RunsPlugin::getClubAbbrFromName(QString name)
{
	qf::core::sql::Query q;
	q.exec(QStringLiteral("SELECT abbr, name FROM clubs WHERE name='%1'").arg(name), qf::core::Exception::Throw);
	if (q.next())
		return q.value(0).toString();
	return "";
}

QString RunsPlugin::startListStageIofXml30(int stage_id, quickevent::gui::ReportOptionsDialog::VacantsOption vacants_option)
{
	QDateTime start00 = getPlugin<EventPlugin>()->stageStartDateTime(stage_id);
	const auto &event_config = getPlugin<EventPlugin>()->eventConfig();
	//console.debug("print_vacants", print_vacants);
	auto tt1 = startListClassesTable(stage_id, "", vacants_option, quickevent::gui::ReportOptionsDialog::StartTimeFormat::RelativeToClassStart);
	bool is_iof_race = event_config.iofRace;
	int iof_xml_race_number = event_config.iofXmlRaceNumber;

	QVariantList xml_root{"StartList" ,
		QVariantMap {
			{"xmlns", "http://www.orienteering.org/datastandard/3.0"},
			// IOF XSD requires Extensions children in a non-IOF namespace
			{"xmlns:qe", "http://quickevent.cz/datastandard/extensions"},
			{"iofVersion", "3.0"},
			{"creator", QStringLiteral("QuickEvent %1").arg(QCoreApplication::applicationVersion())},
			{"createTime", datetime_to_string(QDateTime::currentDateTime())}
		}
	};

	QVariantMap event = tt1.value("event").toMap();
	QVariantList xml_event{"Event"};
	append_list(xml_event, QVariantList{"Id", QVariantMap{{"type", "ORIS"}}, event.value("importId")});
	append_list(xml_event, QVariantList{"Name", event_config.name});
	append_list(xml_event,
		QVariantList{"StartTime",
			QVariantList{"Date", start00.date().toString(Qt::ISODate)},
			QVariantList{"Time", start00.time().toString(Qt::ISODate)}
		}
	);
	append_list(xml_event,
		QVariantList{"Official",
			QVariantMap{{"type", "Director"}},
			QVariantList{"Person",
				QVariantList{"Name",
					QVariantList{"Family", event.value("director").toString().section(' ', 1, 1)},
					QVariantList{"Given", event.value("director").toString().section(' ', 0, 0)},
				}
			},
		}
	);
	append_list(xml_event,
		QVariantList{"Official",
			QVariantMap{{"type", "MainReferee"}},
			QVariantList{"Person",
				QVariantList{"Name",
					QVariantList{"Family", event.value("mainReferee").toString().section(' ', 1, 1)},
					QVariantList{"Given", event.value("mainReferee").toString().section(' ', 0, 0)},
				}
			},
		}
	);

	if(iof_xml_race_number != 0) {
		xml_event.insert(xml_event.count(),
			QVariantList{"Race",
				QVariantList{"RaceNumber", iof_xml_race_number},
				QVariantList{"Name", event_config.name}
			}
		);
	}
	append_list(xml_root, xml_event);

	for(int i=0; i<tt1.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt1_row = tt1.row(i);
		QVariantList class_start{"ClassStart"};
		qf::core::utils::TreeTable tt2 = tt1_row.table();
		if (tt2.rowCount() == 0 && is_iof_race)
			continue; // not save empty class
		const QString start_mode = tt1_row.value(QStringLiteral("startMode")).toString();
		int max_competitors = tt1_row.value(QStringLiteral("mapCount")).toInt();
		append_list(class_start, QVariantList{"Class",
								(max_competitors > 0) ? QVariantMap{{"maxNumberOfCompetitors", max_competitors}} : QVariantMap{},
								QVariantList{"Id", tt1_row.value(QStringLiteral("classes.id"))},
								QVariantList{"Name", tt1_row.value(QStringLiteral("classes.name"))},
								QVariantList{"Extensions", QVariantList{"qe:StartMode", start_mode}}});
		append_list(class_start, QVariantList{"Course", QVariantList{"Length", tt1_row.value(QStringLiteral("courses.length"))},
								QVariantList{"Climb", tt1_row.value(QStringLiteral("courses.climb"))},
								QVariantList{"NumberOfControls", tt1_row.value(QStringLiteral("courses.numberOfControls"))}});
		auto course_start_number = tt1_row.value(QStringLiteral("courses.startNumber")).toInt();
		if (iof_xml_race_number != 0)
			append_list(class_start, QVariantList{"StartName", QVariantMap{{"raceNumber", iof_xml_race_number}}, QStringLiteral("Start%1").arg(course_start_number)});
		else
			append_list(class_start, QVariantList{"StartName", QStringLiteral("Start%1").arg(course_start_number)});
		bool has_fixed_start_time = tt1_row.value(QStringLiteral("classdefs.startIntervalMin")).toInt() > 0
				|| event_config.disciplineId == static_cast<int>(Event::EventConfig::Discipline::MassStart);
		for(int j=0; j<tt2.rowCount(); j++) {
			auto tt2_row = tt2.row(j);
			QVariantList xml_person{"PersonStart"};

			bool is_vacant = tt2_row.value(QStringLiteral("competitorName")).toString() == vacant_name_sentinel;

			if (!is_vacant) {
				QVariantList person{"Person"};
				if (!is_iof_race) {
					append_list(person, QVariantList{"Id", QVariantMap{{"type", "CZE"}}, tt2_row.value(QStringLiteral("competitors.registration"))});
				}
				append_list(person, QVariantList{"Id", QVariantMap{{"type", "QuickEvent"}}, tt2_row.value(QStringLiteral("runs.id"))});
				auto iof_id = tt2_row.value(QStringLiteral("competitors.iofId"));
				if (!iof_id.isNull())
					append_list(person, QVariantList{"Id", QVariantMap{{"type", "IOF"}}, iof_id});
				auto family = tt2_row.value(QStringLiteral("competitors.lastName"));
				auto given = tt2_row.value(QStringLiteral("competitors.firstName"));
				append_list(person, QVariantList{"Name", QVariantList{"Family", family}, QVariantList{"Given", given}});
				if (is_iof_race) {
					auto nationality = tt2_row.value(QStringLiteral("competitors.country"));
					QString nat_code = getClubAbbrFromName(nationality.toString());
					append_list(person, QVariantList{"Nationality", QVariantMap{{"code", nat_code}}, nationality});
				}
				append_list(xml_person, person);
			}

			QVariantList xml_start{"Start", (iof_xml_race_number != 0) ? QVariantMap{{"raceNumber", iof_xml_race_number}} : QVariantMap{}};
			auto bib_number = tt2_row.value(QStringLiteral("competitors.startNumber"));
			if(!is_vacant && !bib_number.isNull())
				append_list(xml_start, QVariantList{"BibNumber", bib_number});
			if (has_fixed_start_time) {
				int stime_msec = tt2_row.value(QStringLiteral("startTimeMs")).toInt();
				append_list(xml_start, QVariantList{"StartTime", datetime_to_string(start00.addMSecs(stime_msec))});
			}
			int si_id = tt2_row.value(QStringLiteral("runs.siId")).toInt();
			if (si_id > 0) {
				append_list(xml_start, QVariantList{"ControlCard", si_id});
			}

			if (!is_vacant) {
				if (is_iof_race){
					append_list(xml_person, QVariantList{"Organisation",
												QVariantList{"Id", QVariantMap{{"type", "IOF"}},tt2_row.value(QStringLiteral("clubs.importId"))},
												QVariantList{"Name", tt2_row.value(QStringLiteral("clubs.name"))},
											}
								);
				}
				else {
					auto club_abbr = tt2_row.value(QStringLiteral("clubs.abbr")).toString();
					if (!club_abbr.isEmpty()) {
						append_list(xml_person, QVariantList{"Organisation",
													QVariantList{"Name", tt2_row.value(QStringLiteral("clubs.name"))},
													QVariantList{"ShortName", club_abbr},
												}
						);
					}
					else {
						append_list(xml_person, QVariantList{"Organisation",
													QVariantList{"Name", QString()},
													QVariantList{"ShortName", tt2_row.value(QStringLiteral("competitors.registration")).toString().left(3)}
												}
						);
					}
				}
			}

			append_list(xml_person, xml_start);
			append_list(class_start, xml_person);
		}
		append_list(xml_root, class_start);
	}
	qf::core::utils::HtmlUtils::FromXmlListOptions opts;
	opts.setDocumentTitle(tr("E%1 IOF XML stage startlist").arg(tt1.value("stageId").toString()));
	return qf::core::utils::HtmlUtils::fromXmlList(xml_root, opts);
}

bool RunsPlugin::exportStartListStageIofXml30(int stage_id, const QString &file_name, quickevent::gui::ReportOptionsDialog::VacantsOption vacants_option)
{
	QFile f(file_name);
	if(!f.open(QIODevice::WriteOnly)) {
		qfError() << "Cannot open file" << f.fileName() << "for writing.";
		return false;
	}
	QString str = startListStageIofXml30(stage_id, vacants_option);
	f.write(str.toUtf8());
	qfInfo() << "exported:" << file_name;
	return true;
}

QString RunsPlugin::addStartModeCondition(const QString &where_expr, const QString &start_mode) const
{
	if(start_mode.isEmpty()) {
		return where_expr;
	}
	const QString start_mode_cond = '(' + getPlugin<EventPlugin>()->startModeSqlExpression() + " = '" + start_mode + "')";
	return where_expr.isEmpty()? start_mode_cond: where_expr + " AND " + start_mode_cond;
}

void RunsPlugin::addStartTimeTextToClass(qf::core::utils::TreeTable &tt2, const qint64 start00_epoch_sec, const quickevent::gui::ReportOptionsDialog::StartTimeFormat start_time_format)
{
	for(int j=0; j<tt2.rowCount(); j++) {
		qf::core::utils::TreeTableRow tt2_row = tt2.row(j);
		int start_time = tt2_row.value(QStringLiteral("startTimeMs")).toInt();
		if (start_time_format == quickevent::gui::ReportOptionsDialog::StartTimeFormat::DayTime) {
			QDateTime stime_datetime = QDateTime::fromMSecsSinceEpoch(start00_epoch_sec * 1000 + start_time);
			tt2_row.setValue(QStringLiteral("startTimeText"), stime_datetime.toString("h:mm:ss"));
			tt2_row.setValue(QStringLiteral("startTimeMsText"), stime_datetime.toString("h:mm:ss.zzz"));
		}
		else {
			using namespace quickevent::core::og;
			tt2_row.setValue(QStringLiteral("startTimeText"), TimeMs(start_time).toString(TimeMeasurementPrecision::Second));
		}
		tt2.setRow(j, tt2_row);
	}
}

void RunsPlugin::addStartTimeTextToClass(qf::core::utils::TreeTable &tt2, const int stages_count, const QVector<qint64> &start00_epoch_sec, const quickevent::gui::ReportOptionsDialog::StartTimeFormat start_time_format)
{
	for(int j=0; j<tt2.rowCount(); j++) {
		qf::core::utils::TreeTableRow tt2_row = tt2.row(j);
		for(int stage_id = 1; stage_id <= stages_count; stage_id++) {
			QString runs = QString("runs%1.").arg(stage_id);
			if (tt2_row.value(runs+QStringLiteral("isRunning")).toBool()) {
				int start_time = tt2_row.value(runs+QStringLiteral("startTimeMs")).toInt();
				if (start_time_format == quickevent::gui::ReportOptionsDialog::StartTimeFormat::DayTime) {
					QDateTime stime_datetime = QDateTime::fromMSecsSinceEpoch(start00_epoch_sec[stage_id-1] * 1000 + start_time);
					tt2_row.setValue(runs+QStringLiteral("startTimeText"), stime_datetime.toString("h:mm:ss"));
				}
				else
					tt2_row.setValue(runs+QStringLiteral("startTimeText"), quickevent::core::og::TimeMs(start_time).toString());
			}
		}
		tt2.setRow(j, tt2_row);
	}
}

bool RunsPlugin::exportStartListCurrentStageCsvSime(const QString &file_name, bool bibs, QString sql_where)
{
	// file format description: quickevent/doc/sime_startlist_format.txt
	QFile f(file_name);
	if(!f.open(QIODevice::WriteOnly)) {
		qfError() << "Cannot open file" << f.fileName() << "for writing.";
		return false;
	}
	const QString separator = ";";
	QTextStream csv(&f);
#if QT_VERSION_MAJOR < 6
	csv.setCodec("UTF-8");
#endif
#ifdef Q_OS_WINDOWS
	// enable BOM for Windows
	csv.setGenerateByteOrderMark(true);
#endif

	auto tt1 = startListClassesTable(selectedStageId(), sql_where, quickevent::gui::ReportOptionsDialog::VacantsOption::RegularVacants, quickevent::gui::ReportOptionsDialog::StartTimeFormat::DayTime);
	int id = 0;
	for(int i=0; i<tt1.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt1_row = tt1.row(i);
		qf::core::utils::TreeTable tt2 = tt1.row(i).table();
		for(int j=0; j<tt2.rowCount(); j++) {
			qf::core::utils::TreeTableRow tt2_row = tt2.row(j);
			int bib = tt2_row.value(QStringLiteral("competitors.startNumber")).toInt();
			if (bibs && bib != 0)
				csv << bib  << separator;
			else
				csv << ++id << separator;
			csv << tt2_row.value(QStringLiteral("runs.siId")).toString() << separator;
			csv << tt2_row.value(QStringLiteral("competitors.lastName")).toString() << separator;
			csv << tt2_row.value(QStringLiteral("competitors.firstName")).toString() << separator;
			csv << tt2_row.value(QStringLiteral("registration")).toString() << separator;
			csv << tt1_row.value(QStringLiteral("classes.name")).toString() << separator;
			csv << tt2_row.value(QStringLiteral("startTimeText")).toString();
			csv << Qt::endl;
		}
	}

	f.close();
	qfInfo() << "exported:" << file_name;
	return true;
}

bool RunsPlugin::exportStartListCurrentStageTvGraphics(const QString &file_name)
{
	// file format (IOF): IOF ID;First Name;Last Name;Country;Start;Category;Bib;CountryFull;SI
	QFile f(file_name);
	if(!f.open(QIODevice::WriteOnly)) {
		qfError() << "Cannot open file" << f.fileName() << "for writing.";
		return false;
	}
	const QString separator = ";";
	QTextStream csv(&f);
#if QT_VERSION_MAJOR >= 6
	if (auto enc = QStringConverter::encodingForName("UTF-8"); enc.has_value()) {
		csv.setEncoding(enc.value());
	}
#else
	csv.setCodec("UTF-8");
#endif
#ifdef Q_OS_WINDOWS
	// enable BOM for Windows
	csv.setGenerateByteOrderMark(true);
#endif

	auto tt1 = startListClassesTable(selectedStageId(), "", quickevent::gui::ReportOptionsDialog::VacantsOption::RegularVacants, quickevent::gui::ReportOptionsDialog::StartTimeFormat::DayTime);
	int id = 0;
	csv << "IOF ID;First Name;Last Name;Country;Start;Category;Bib;CountryFull;SI";
	csv << Qt::endl;
	for(int i=0; i<tt1.rowCount(); i++) {
		qf::core::utils::TreeTableRow tt1_row = tt1.row(i);
		qf::core::utils::TreeTable tt2 = tt1.row(i).table();
		for(int j=0; j<tt2.rowCount(); j++) {
			qf::core::utils::TreeTableRow tt2_row = tt2.row(j);
			csv << tt2_row.value(QStringLiteral("competitors.iofId")).toString() << separator;
			csv << tt2_row.value(QStringLiteral("competitors.firstName")).toString() << separator;
			csv << tt2_row.value(QStringLiteral("competitors.lastName")).toString() << separator;
			QString country = tt2_row.value(QStringLiteral("competitors.country")).toString();
			QString country_code = getClubAbbrFromName(country);
			csv << country_code << separator;
			csv << tt2_row.value(QStringLiteral("startTimeMsText")).toString() << separator;
			csv << tt1_row.value(QStringLiteral("classes.name")).toString() << separator;
			int bib = tt2_row.value(QStringLiteral("competitors.startNumber")).toInt();
			if (bib != 0)
				csv << bib  << separator;
			else
				csv << ++id << separator;
			csv << country << separator;
			csv << tt2_row.value(QStringLiteral("runs.siId")).toString();
			csv << Qt::endl;
		}
	}

	f.close();
	qfInfo() << "exported:" << file_name;
	return true;
}
namespace {
constexpr auto HIDDEN_COLUMNS_CONFIG_KEY = "runs.hiddenColumns";
constexpr auto COLUMN_ORDER_CONFIG_KEY = "runs.columnOrder";
}
QStringList RunsPlugin::loadRunsTableHiddenColumns()
{
	qf::core::sql::Query q;
	q.prepare(QStringLiteral("SELECT cvalue FROM config WHERE id=:key"), qf::core::Exception::Throw);
	q.bindValue(QStringLiteral(":key"), QLatin1String(HIDDEN_COLUMNS_CONFIG_KEY));
	q.exec(qf::core::Exception::Throw);
	if(q.next()) {
		const auto hidden_columns = q.value("cvalue").toString().split(',', Qt::SkipEmptyParts);
		return hidden_columns;
	}
	return QStringList();
}
void RunsPlugin::saveRunsTableHiddenColumns(const QStringList &hidden_columns)
{
	using namespace qf::core::sql;
	const auto hidden_columns_value = hidden_columns.join(',');

	auto exec_query = [](const QString &sql, const QString &key, const QString &value) {
		Query query(Connection::forName());
		query.prepare(sql, qf::core::Exception::Throw);
		query.bindValue(":key", key);
		query.bindValue(":value", value);
		query.exec(qf::core::Exception::Throw);
		return query.numRowsAffected();
	};

	if(exec_query("UPDATE config SET cvalue=:value, ctype='QString' WHERE id=:key", HIDDEN_COLUMNS_CONFIG_KEY, hidden_columns_value) < 1) {
		exec_query("INSERT INTO config (id, cvalue, ctype) VALUES (:key, :value, 'QString')", HIDDEN_COLUMNS_CONFIG_KEY, hidden_columns_value);
	}
}
QStringList RunsPlugin::loadRunsTableColumnOrder()
{
	qf::core::sql::Query q;
	q.prepare(QStringLiteral("SELECT cvalue FROM config WHERE id=:key"), qf::core::Exception::Throw);
	q.bindValue(QStringLiteral(":key"), QLatin1String(COLUMN_ORDER_CONFIG_KEY));
	q.exec(qf::core::Exception::Throw);
	if(q.next()) {
		return q.value("cvalue").toString().split(',', Qt::SkipEmptyParts);
	}
	return QStringList();
}
void RunsPlugin::saveRunsTableColumnOrder(const QStringList &ordered_columns)
{
	using namespace qf::core::sql;
	const auto value = ordered_columns.join(',');
	auto exec_query = [](const QString &sql, const QString &key, const QString &val) {
		Query query(Connection::forName());
		query.prepare(sql, qf::core::Exception::Throw);
		query.bindValue(":key", key);
		query.bindValue(":value", val);
		query.exec(qf::core::Exception::Throw);
		return query.numRowsAffected();
	};
	if(exec_query("UPDATE config SET cvalue=:value, ctype='QString' WHERE id=:key", COLUMN_ORDER_CONFIG_KEY, value) < 1) {
		exec_query("INSERT INTO config (id, cvalue, ctype) VALUES (:key, :value, 'QString')", COLUMN_ORDER_CONFIG_KEY, value);
	}
}
}
