#include "flychecks.h"

#include <quickevent/core/codedef.h>
#include <quickevent/core/og/timems.h>

#include <qf/core/sql/query.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace FlyCheck {

namespace {

const auto RUNNER_NAME = QStringLiteral("COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '')");
const auto RUNNER_JOINS = QStringLiteral(
	" LEFT JOIN competitors ON competitors.id=runs.competitorId"
	" LEFT JOIN relays ON relays.id=runs.relayId"
	" LEFT JOIN classes ON classes.id=COALESCE(relays.classId, competitors.classId)"
	" LEFT JOIN classdefs ON classdefs.classId=classes.id AND classdefs.stageId=runs.stageId");
/// cards.startTime and cards.checkTime value when not punched
const auto NO_START_PUNCH = QStringLiteral("61166");

QString timeStr(const QVariant &msec)
{
	return quickevent::core::og::TimeMs(msec.toInt()).toString();
}

/// columns: competitorId, siId, class name, competitor name, extra_columns
void addRunnerFindings(QList<Finding> &findings, Severity severity, CheckType type, int stage_id, const QString &condition, const QString &extra_columns, const std::function<QString (const qf::core::sql::Query &)> &message)
{
	qf::core::sql::Query q;
	q.execThrow("SELECT runs.competitorId, runs.siId, classes.name, " + RUNNER_NAME + ", " + extra_columns
			+ " FROM runs" + RUNNER_JOINS
			+ " WHERE runs.competitorId IS NOT NULL AND runs.isRunning AND runs.stageId=" + QString::number(stage_id)
			+ " AND " + condition
			+ " ORDER BY classes.name, runs.siId");
	while (q.next()) {
		findings << Finding{severity, type, q.value(0).toInt(), q.value(1).toInt(), q.value(2).toString(), q.value(3).toString().trimmed(), message(q)};
	}
}

void addDuplicateSi(QList<Finding> &findings, int stage_id)
{
	// the same card may be used by more runners one after another,
	// it is a problem only if the card readout cannot be assigned unambiguously
	struct DuplicateRun { Finding finding; bool hasRun; int startMs; int finishMs; };
	const QString stage = QString::number(stage_id);
	qf::core::sql::Query q;
	q.execThrow("SELECT runs.competitorId, runs.siId, classes.name, " + RUNNER_NAME + ","
			" EXISTS (SELECT 1 FROM cards WHERE cards.runId=runs.id), runs.startTimeMs, runs.finishTimeMs"
			" FROM runs" + RUNNER_JOINS
			+ " WHERE runs.competitorId IS NOT NULL AND runs.isRunning AND runs.stageId=" + stage
			+ " AND runs.siId IN (SELECT siId FROM runs WHERE stageId=" + stage + " AND isRunning AND siId > 0 GROUP BY siId HAVING COUNT(*) > 1)"
			" ORDER BY runs.siId, runs.startTimeMs");
	QMap<int, QList<DuplicateRun>> si_runs;
	while (q.next()) {
		const Finding f{Severity::Error, CheckType::DuplicateSi, q.value(0).toInt(), q.value(1).toInt(), q.value(2).toString(), q.value(3).toString().trimmed(), {}};
		const bool has_run = q.value(4).toBool();
		// unknown time is taken as overlapping
		const int start_ms = q.value(5).isNull() ? std::numeric_limits<int>::min() : q.value(5).toInt();
		const int finish_ms = q.value(6).isNull() ? std::numeric_limits<int>::max() : q.value(6).toInt();
		si_runs[f.siId] << DuplicateRun{f, has_run, start_ms, finish_ms};
	}
	for (const auto &runs : std::as_const(si_runs)) {
		const auto waiting_cnt = std::count_if(runs.cbegin(), runs.cend(), [](const auto &r) { return !r.hasRun; });
		for (const auto &r : runs) {
			QString msg;
			if (!r.hasRun && waiting_cnt > 1) {
				msg = FlyChecks::tr("SI is assigned to more runners who have not run yet");
			}
			else if (r.hasRun) {
				const bool overlaps = std::any_of(runs.cbegin(), runs.cend(), [&r](const auto &o) {
					return &o != &r && o.hasRun && o.startMs < r.finishMs && r.startMs < o.finishMs;
				});
				if (overlaps) {
					msg = FlyChecks::tr("Runs with the same SI overlap in time");
				}
			}
			if (!msg.isEmpty()) {
				Finding f = r.finding;
				f.message = msg;
				findings << f;
			}
		}
	}
}

/// runs read out more times with different check, start, finish or punches
/// msec part of punches and auxiliary card data differ between readers, they are ignored
QStringList runIdsWithDifferentReadouts(int stage_id)
{
	const QString stage = QString::number(stage_id);
	qf::core::sql::Query q;
	q.execThrow("SELECT runId, checkTime, startTime, finishTime, punches FROM cards WHERE stageId=" + stage
			+ " AND runId IN (SELECT runId FROM cards WHERE stageId=" + stage + " AND runId > 0 GROUP BY runId HAVING COUNT(*) > 1)");
	QMap<int, QSet<QString>> run_readouts;
	while (q.next()) {
		QStringList data {q.value(1).toString(), q.value(2).toString(), q.value(3).toString()};
		// punches JSON: [[code, time, msec, ...], ...]
		const auto punches = QJsonDocument::fromJson(q.value(4).toString().toUtf8()).array();
		for (const auto &p : punches) {
			const auto punch = p.toArray();
			data << QStringLiteral("%1:%2").arg(punch.at(0).toInt()).arg(punch.at(1).toInt());
		}
		run_readouts[q.value(0).toInt()] << data.join(';');
	}
	QStringList ret;
	for (auto it = run_readouts.cbegin(); it != run_readouts.cend(); ++it) {
		if (it.value().size() > 1) {
			ret << QString::number(it.key());
		}
	}
	return ret;
}

/// SIAC, SI10 and SI11 keep the first start/finish punch in reserve records, main records hold the last one
/// run id -> message for runs with a different reserve and main start or finish
QMap<int, QString> runsWithReserveTimeMismatch(int stage_id)
{
	const int no_punch = NO_START_PUNCH.toInt();
	qf::core::sql::Query q;
	q.execThrow("SELECT runId, startTime, finishTime, data FROM cards WHERE runId > 0 AND stageId=" + QString::number(stage_id));
	QMap<int, QString> ret;
	while (q.next()) {
		const auto data = QJsonDocument::fromJson(q.value(3).toString().toUtf8()).object();
		QStringList msgs;
		auto punch_str = [no_punch](int sec) { return sec == no_punch ? QStringLiteral("----") : timeStr(sec * 1000); };
		auto compare = [&](const QString &key, const QVariant &main_time, const QString &label) {
			const auto reserve = data.value(key);
			if (reserve.isUndefined() || reserve.toInt() == main_time.toInt()) {
				return;
			}
			msgs << FlyChecks::tr("%1 %2, reserve %3").arg(label, punch_str(main_time.toInt()), punch_str(reserve.toInt()));
		};
		compare(QStringLiteral("startReserveTime"), q.value(1), FlyChecks::tr("Start"));
		compare(QStringLiteral("finishReserveTime"), q.value(2), FlyChecks::tr("Finish"));
		if (!msgs.isEmpty()) {
			ret[q.value(0).toInt()] = msgs.join(QStringLiteral("; "));
		}
	}
	return ret;
}

void addFinishedNotReadOut(QList<Finding> &findings, int stage_id)
{
	// ROC/online finish punch received, but the card was never read out
	qf::core::sql::Query q;
	q.execThrow("SELECT DISTINCT punches.siId, runs.competitorId, classes.name, " + RUNNER_NAME
			+ " FROM punches"
			+ " LEFT JOIN runs ON runs.stageId=punches.stageId AND runs.siId=punches.siId AND runs.isRunning"
			+ " AND NOT EXISTS (SELECT 1 FROM cards WHERE cards.runId=runs.id)"
			+ RUNNER_JOINS
			+ " WHERE punches.stageId=" + QString::number(stage_id)
			+ " AND punches.code=" + QString::number(quickevent::core::CodeDef::FINISH_PUNCH_CODE)
			// a reused card is read out for the punch only if its run finished at the punch time or later
			// ponytail: 1 min tolerance for station clock differences, finish without time is taken as read out
			+ " AND NOT EXISTS (SELECT 1 FROM cards LEFT JOIN runs AS card_runs ON card_runs.id=cards.runId"
			+ " WHERE cards.stageId=punches.stageId AND cards.siId=punches.siId"
			+ " AND (card_runs.finishTimeMs IS NULL OR card_runs.finishTimeMs >= punches.timeMs - 60000))"
			+ " ORDER BY punches.siId");
	while (q.next()) {
		const int competitor_id = q.value(1).toInt();
		const QString msg = competitor_id > 0
				? FlyChecks::tr("Finish punch received, card not read out")
				: FlyChecks::tr("Finish punch received from unknown card, not read out");
		findings << Finding{Severity::Warning, CheckType::FinishedNotReadOut, competitor_id, q.value(0).toInt(), q.value(2).toString(), q.value(3).toString().trimmed(), msg};
	}
}

void addRelayFindings(QList<Finding> &findings, int stage_id)
{
	struct RelayClass { QString name; int legCount; };
	QMap<int, RelayClass> classes;
	qf::core::sql::Query q;
	q.execThrow("SELECT classes.id, classes.name, classdefs.relayLegCount FROM classes"
			" JOIN classdefs ON classdefs.classId=classes.id AND classdefs.stageId=" + QString::number(stage_id)
			+ " WHERE EXISTS (SELECT 1 FROM relays WHERE relays.classId=classes.id)"
			" ORDER BY classes.name");
	while (q.next()) {
		const RelayClass rc{q.value(1).toString(), q.value(2).toInt()};
		classes[q.value(0).toInt()] = rc;
		if (rc.legCount <= 0) {
			findings << Finding{Severity::Error, CheckType::RelayLegCountMissing, 0, 0, rc.name, {}, FlyChecks::tr("Relay leg count is not set for class")};
		}
	}

	// relay id -> (leg, competitor id)
	QMap<int, QList<std::pair<int, int>>> relay_legs;
	q.execThrow("SELECT relayId, leg, competitorId FROM runs WHERE relayId IS NOT NULL AND isRunning AND competitorId IS NOT NULL AND stageId=" + QString::number(stage_id));
	while (q.next()) {
		relay_legs[q.value(0).toInt()] << std::make_pair(q.value(1).toInt(), q.value(2).toInt());
	}

	q.execThrow("SELECT id, classId, number, TRIM(COALESCE(club, '') || ' ' || COALESCE(name, '')) FROM relays WHERE isRunning ORDER BY classId, number");
	while (q.next()) {
		const auto rc = classes.value(q.value(1).toInt());
		if (rc.legCount <= 0) {
			continue;
		}
		const QString relay_name = QStringLiteral("#%1 %2").arg(q.value(2).toString(), q.value(3).toString());
		auto legs = relay_legs.value(q.value(0).toInt());
		std::sort(legs.begin(), legs.end());
		QSet<int> seen;
		for (const auto &[leg, competitor_id] : legs) {
			if (seen.contains(leg)) {
				findings << Finding{Severity::Error, CheckType::RelayLegDuplicate, competitor_id, 0, rc.name, relay_name, FlyChecks::tr("Leg %1 is assigned more than once").arg(leg)};
			}
			else if (leg < 1 || leg > rc.legCount) {
				findings << Finding{Severity::Error, CheckType::RelayLegOverCount, competitor_id, 0, rc.name, relay_name, FlyChecks::tr("Leg %1 is out of range 1 - %2").arg(leg).arg(rc.legCount)};
			}
			seen << leg;
		}
		for (int leg = 1; leg <= rc.legCount; leg++) {
			if (!seen.contains(leg)) {
				findings << Finding{Severity::Error, CheckType::RelayLegMissing, 0, 0, rc.name, relay_name, FlyChecks::tr("Leg %1 is missing").arg(leg)};
			}
		}
	}
}

void addSameStartFirstControl(QList<Finding> &findings, int stage_id)
{
	// start list check, runners who punched the start are not bound to the start list
	struct StartRun { Finding finding; QString startTime; };
	qf::core::sql::Query q;
	q.execThrow("SELECT runs.competitorId, runs.siId, classes.name, " + RUNNER_NAME + ", runs.startTimeMs,"
			" (SELECT codes.code FROM coursecodes JOIN codes ON codes.id=coursecodes.codeId"
			"  WHERE coursecodes.courseId=COALESCE(runs.courseId, classdefs.courseId)"
			"  AND codes.code BETWEEN " + QString::number(quickevent::core::CodeDef::PUNCH_CODE_MIN) + " AND " + QString::number(quickevent::core::CodeDef::PUNCH_CODE_MAX)
			+ " ORDER BY coursecodes.position LIMIT 1)"
			" FROM runs" + RUNNER_JOINS
			+ " WHERE runs.competitorId IS NOT NULL AND runs.isRunning AND runs.startTimeMs IS NOT NULL AND classdefs.startIntervalMin > 0"
			+ " AND runs.stageId=" + QString::number(stage_id)
			+ " AND NOT EXISTS (SELECT 1 FROM cards WHERE cards.runId=runs.id AND cards.startTime<>" + NO_START_PUNCH + ")"
			+ " ORDER BY runs.startTimeMs, classes.name");
	// (start minute, first code) -> runs
	QMap<std::pair<int, int>, QList<StartRun>> groups;
	while (q.next()) {
		const int code = q.value(5).toInt();
		if (code <= 0) {
			continue;
		}
		const int start_min = static_cast<int>(std::floor(q.value(4).toInt() / 60000.));
		const Finding f{Severity::Warning, CheckType::SameStartFirstControl, q.value(0).toInt(), q.value(1).toInt(), q.value(2).toString(), q.value(3).toString().trimmed(), {}};
		groups[{start_min, code}] << StartRun{f, timeStr(q.value(4))};
	}
	for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
		const auto &runs = it.value();
		if (runs.size() < 2) {
			continue;
		}
		for (const auto &r : runs) {
			QStringList others;
			for (const auto &o : runs) {
				if (&o != &r) {
					others << QStringLiteral("%1 (%2)").arg(o.finding.name, o.finding.className);
				}
			}
			Finding f = r.finding;
			f.message = FlyChecks::tr("Start %1 in the same minute to the same first control %2 as %3").arg(r.startTime).arg(it.key().second).arg(others.join(QStringLiteral(", ")));
			findings << f;
		}
	}
}

void addSameCourseClasses(QList<Finding> &findings, int stage_id)
{
	struct ClassBlock { QString name; int first; int last; int interval; };
	qf::core::sql::Query q;
	// last start is estimated from the runner count when the start list is not drawn yet
	q.execThrow("SELECT classdefs.courseId, courses.name, classes.name, classdefs.startTimeMin,"
			" COALESCE(classdefs.lastStartTimeMin, classdefs.startTimeMin + classdefs.startIntervalMin * ("
			"  SELECT COUNT(*) - 1 FROM runs JOIN competitors ON competitors.id=runs.competitorId"
			"  WHERE competitors.classId=classdefs.classId AND runs.stageId=classdefs.stageId AND runs.isRunning)),"
			" classdefs.startIntervalMin"
			" FROM classdefs JOIN classes ON classes.id=classdefs.classId JOIN courses ON courses.id=classdefs.courseId"
			" WHERE classdefs.startIntervalMin > 0 AND classdefs.startTimeMin IS NOT NULL AND classdefs.stageId=" + QString::number(stage_id)
			+ " ORDER BY classdefs.courseId, classdefs.startTimeMin");
	int prev_course_id = 0;
	ClassBlock prev;
	while (q.next()) {
		const int course_id = q.value(0).toInt();
		const int first = q.value(3).toInt();
		const ClassBlock cur{q.value(2).toString(), first, std::max(first, q.value(4).toInt()), q.value(5).toInt()};
		if (course_id == prev_course_id) {
			const QString classes = prev.name + QStringLiteral(", ") + cur.name;
			const int gap = cur.first - prev.last;
			const int required_gap = 2 * std::max(prev.interval, cur.interval);
			if (cur.first <= prev.last) {
				findings << Finding{Severity::Warning, CheckType::SameCourseInterleaved, 0, 0, classes, {},
						FlyChecks::tr("Classes with the same course %1 start interleaved, %2 starts %3 - %4, %5 starts %6 - %7")
						.arg(q.value(1).toString(), prev.name).arg(prev.first).arg(prev.last).arg(cur.name).arg(cur.first).arg(cur.last)};
			}
			else if (gap < required_gap) {
				findings << Finding{Severity::Warning, CheckType::SameCourseGap, 0, 0, classes, {},
						FlyChecks::tr("Classes with the same course %1 have start gap %2 min, at least %3 min (2 intervals) required")
						.arg(q.value(1).toString()).arg(gap).arg(required_gap)};
			}
		}
		// keep the class ending last, a long class can interleave more following classes
		if (course_id != prev_course_id || cur.last >= prev.last) {
			prev = cur;
		}
		prev_course_id = course_id;
	}
}

void addFastFirstControl(QList<Finding> &findings, int stage_id)
{
	// ponytail: fixed 50 % of course median, make it configurable if it gives false alarms
	static constexpr int MIN_RUNNERS = 5;
	struct Lap { Finding finding; int lapMs; };
	qf::core::sql::Query q;
	q.execThrow("SELECT runs.competitorId, runs.siId, classes.name, " + RUNNER_NAME + ", COALESCE(runs.courseId, classdefs.courseId), runlaps.code, runlaps.lapTimeMs"
			" FROM runlaps JOIN runs ON runs.id=runlaps.runId" + RUNNER_JOINS
			+ " WHERE runlaps.position=1 AND runlaps.lapTimeMs > 0 AND runs.competitorId IS NOT NULL AND runs.isRunning"
			+ " AND runs.stageId=" + QString::number(stage_id)
			+ " ORDER BY classes.name");
	// (course, first code) -> laps
	QMap<std::pair<int, int>, QList<Lap>> groups;
	while (q.next()) {
		const Finding f{Severity::Warning, CheckType::FastFirstControl, q.value(0).toInt(), q.value(1).toInt(), q.value(2).toString(), q.value(3).toString().trimmed(), {}};
		groups[{q.value(4).toInt(), q.value(5).toInt()}] << Lap{f, q.value(6).toInt()};
	}
	for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
		const auto &laps = it.value();
		if (laps.size() < MIN_RUNNERS) {
			continue;
		}
		QList<int> times;
		for (const auto &l : laps) {
			times << l.lapMs;
		}
		std::sort(times.begin(), times.end());
		const int median = times[times.size() / 2];
		for (const auto &l : laps) {
			if (l.lapMs < median / 2) {
				Finding f = l.finding;
				f.message = FlyChecks::tr("First control %1 after %2, median of the course is %3 (early start?)").arg(it.key().second).arg(timeStr(l.lapMs), timeStr(median));
				findings << f;
			}
		}
	}
}

}

QList<Finding> FlyChecks::run(int stage_id, bool is_relays)
{
	QList<Finding> findings;
	addDuplicateSi(findings, stage_id);
	addRunnerFindings(findings, Severity::Warning, CheckType::MissingSi, stage_id,
			"(runs.siId IS NULL OR runs.siId=0)",
			"NULL", [](const auto &) { return tr("SI not entered"); });
	addRunnerFindings(findings, Severity::Warning, CheckType::LentCardNotReturned, stage_id,
			"(runs.cardLent OR runs.siId IN (SELECT siId FROM lentcards WHERE NOT ignored)) AND NOT runs.cardReturned"
			" AND EXISTS (SELECT 1 FROM cards WHERE cards.runId=runs.id)",
			"NULL", [](const auto &) { return tr("Card was read out but not returned"); });
	if (const auto run_ids = runIdsWithDifferentReadouts(stage_id); !run_ids.isEmpty()) {
		addRunnerFindings(findings, Severity::Warning, CheckType::MultipleReadouts, stage_id,
				"runs.id IN (" + run_ids.join(',') + ")",
				"(SELECT COUNT(*) FROM cards WHERE cards.runId=runs.id)",
				[](const auto &q) { return tr("Card read out %1 times with different data").arg(q.value(4).toInt()); });
	}
	addFinishedNotReadOut(findings, stage_id);
	if (const auto mismatches = runsWithReserveTimeMismatch(stage_id); !mismatches.isEmpty()) {
		QStringList run_ids;
		for (auto it = mismatches.cbegin(); it != mismatches.cend(); ++it) {
			run_ids << QString::number(it.key());
		}
		addRunnerFindings(findings, Severity::Warning, CheckType::ReserveTimeMismatch, stage_id,
				"runs.id IN (" + run_ids.join(',') + ")",
				"runs.id", [&mismatches](const auto &q) { return mismatches.value(q.value(4).toInt()); });
	}
	if (is_relays) {
		addRelayFindings(findings, stage_id);
	}
	else {
		addSameStartFirstControl(findings, stage_id);
		addSameCourseClasses(findings, stage_id);
		addRunnerFindings(findings, Severity::Warning, CheckType::StartPunchOutsideBlock, stage_id,
				"classdefs.startIntervalMin > 0 AND classdefs.startTimeMin IS NOT NULL"
				" AND EXISTS (SELECT 1 FROM cards WHERE cards.runId=runs.id AND cards.startTime<>" + NO_START_PUNCH + ")"
				// one minute tolerance for punching the start unit just before the start signal
				" AND (runs.startTimeMs < (classdefs.startTimeMin - 1) * 60000"
				" OR runs.startTimeMs >= (COALESCE(classdefs.lastStartTimeMin, classdefs.startTimeMin) + classdefs.startIntervalMin) * 60000)",
				"runs.startTimeMs, classdefs.startTimeMin, COALESCE(classdefs.lastStartTimeMin, classdefs.startTimeMin)",
				[](const auto &q) { return tr("Start punch %1 outside the class start block %2 - %3").arg(timeStr(q.value(4))).arg(q.value(5).toInt()).arg(q.value(6).toInt()); });
	}
	addRunnerFindings(findings, Severity::Error, CheckType::BadCheck, stage_id,
			"runs.badCheck",
			// runs.checkTimeMs is 0, not NULL, when the check was not punched
			"runs.checkTimeMs, runs.startTimeMs, EXISTS (SELECT 1 FROM cards WHERE cards.runId=runs.id AND cards.checkTime=" + NO_START_PUNCH + ")",
			[](const auto &q) {
				return q.value(6).toBool()
						? tr("Card was not checked")
						: tr("Check %1 is too long before start %2").arg(timeStr(q.value(4)), timeStr(q.value(5)));
			});
	addRunnerFindings(findings, Severity::Warning, CheckType::CheckMissing, stage_id,
			"NOT runs.badCheck"
			" AND EXISTS (SELECT 1 FROM cards WHERE cards.runId=runs.id AND cards.startTime=" + NO_START_PUNCH + " AND cards.checkTime=" + NO_START_PUNCH + ")",
			"NULL", [](const auto &) { return tr("Card has neither check nor start punch"); });
	addFastFirstControl(findings, stage_id);
	return findings;
}

QString FlyChecks::severityName(Severity severity)
{
	switch (severity) {
	case Severity::Error: return tr("Error");
	case Severity::Warning: return tr("Warning");
	}
	return {};
}

QString FlyChecks::checkName(CheckType type)
{
	switch (type) {
	case CheckType::DuplicateSi: return tr("Duplicate SI");
	case CheckType::MissingSi: return tr("Missing SI");
	case CheckType::LentCardNotReturned: return tr("Lent card not returned");
	case CheckType::MultipleReadouts: return tr("Multiple readouts");
	case CheckType::FinishedNotReadOut: return tr("Finished, not read out");
	case CheckType::RelayLegCountMissing: return tr("Relay leg count");
	case CheckType::RelayLegMissing: return tr("Missing leg");
	case CheckType::RelayLegDuplicate: return tr("Duplicate leg");
	case CheckType::RelayLegOverCount: return tr("Leg out of range");
	case CheckType::SameStartFirstControl: return tr("Same start and first control");
	case CheckType::SameCourseInterleaved: return tr("Interleaved classes");
	case CheckType::SameCourseGap: return tr("Small gap between classes");
	case CheckType::BadCheck: return tr("Bad check");
	case CheckType::CheckMissing: return tr("Missing check");
	case CheckType::FastFirstControl: return tr("Fast first control");
	case CheckType::StartPunchOutsideBlock: return tr("Start punch outside block");
	case CheckType::ReserveTimeMismatch: return tr("Reserve start/finish");
	}
	return {};
}

}

namespace FlyCheck {

QList<FlyChecks::CheckInfo> FlyChecks::checkInfos()
{
	return {
		{CheckType::DuplicateSi, Severity::Error, Scope::All, tr("More runners with the same SI who have not run yet, or who ran at the same time")},
		{CheckType::MissingSi, Severity::Warning, Scope::All, tr("Running competitor without SI")},
		{CheckType::LentCardNotReturned, Severity::Warning, Scope::All, tr("Lent card (lent flag or Lent cards table) read out, but not marked as returned")},
		{CheckType::MultipleReadouts, Severity::Warning, Scope::All, tr("Card read out more times with different check, start, finish or punches")},
		{CheckType::FinishedNotReadOut, Severity::Warning, Scope::All, tr("Finish punch received online (ROC, radio), but the card was not read out")},
		{CheckType::ReserveTimeMismatch, Severity::Warning, Scope::All, tr("Start or finish punched more times, the first punch in the reserve record (SIAC, SI10, SI11) differs from the last one")},
		{CheckType::BadCheck, Severity::Error, Scope::All, tr("Run marked as bad check, check is missing or older than allowed (Event > Edit event > Card check). Cards with one field for clear and check show the clear time.")},
		{CheckType::CheckMissing, Severity::Warning, Scope::All, tr("Card read out without check and without start punch")},
		{CheckType::FastFirstControl, Severity::Warning, Scope::All, tr("Split to the first control shorter than half of the course median (at least 5 runners), possible early start")},
		{CheckType::SameStartFirstControl, Severity::Warning, Scope::Individual, tr("More runners start in the same minute to the same first control (classes with start interval, start punch is ignored)")},
		{CheckType::SameCourseInterleaved, Severity::Warning, Scope::Individual, tr("Classes with the same course must start one after another")},
		{CheckType::SameCourseGap, Severity::Warning, Scope::Individual, tr("Classes with the same course need the start gap of at least 2 start intervals")},
		{CheckType::StartPunchOutsideBlock, Severity::Warning, Scope::Individual, tr("Start punch earlier than 1 min before the first start or after the last start of the class")},
		{CheckType::RelayLegCountMissing, Severity::Error, Scope::Relays, tr("Relay class without leg count")},
		{CheckType::RelayLegMissing, Severity::Error, Scope::Relays, tr("Relay without runner on a leg, the next runner cannot be read out")},
		{CheckType::RelayLegDuplicate, Severity::Error, Scope::Relays, tr("More runners on the same leg of a relay")},
		{CheckType::RelayLegOverCount, Severity::Error, Scope::Relays, tr("Leg number bigger than the class leg count")},
	};
}

}
