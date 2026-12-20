#include "flychecks.h"

#include <quickevent/core/codedef.h>

#include <qf/core/sql/query.h>

#include <QMap>
#include <QSet>

#include <algorithm>
#include <functional>
#include <limits>

namespace FlyCheck {

namespace {

const auto RUNNER_NAME = QStringLiteral("COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '')");
const auto RUNNER_JOINS = QStringLiteral(
	" LEFT JOIN competitors ON competitors.id=runs.competitorId"
	" LEFT JOIN relays ON relays.id=runs.relayId"
	" LEFT JOIN classes ON classes.id=COALESCE(relays.classId, competitors.classId)");

/// columns: competitorId, siId, class name, competitor name, extra_column
void addRunnerFindings(QList<Finding> &findings, Severity severity, CheckType type, int stage_id, const QString &condition, const QString &extra_column, const std::function<QString (const qf::core::sql::Query &)> &message)
{
	qf::core::sql::Query q;
	q.execThrow("SELECT runs.competitorId, runs.siId, classes.name, " + RUNNER_NAME + ", " + extra_column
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

void addFinishedNotReadOut(QList<Finding> &findings, int stage_id)
{
	// ROC/online finish punch received, but the card was never read out
	qf::core::sql::Query q;
	q.execThrow("SELECT DISTINCT punches.siId, runs.competitorId, classes.name, " + RUNNER_NAME
			+ " FROM punches"
			+ " LEFT JOIN runs ON runs.stageId=punches.stageId AND runs.siId=punches.siId AND runs.isRunning"
			+ RUNNER_JOINS
			+ " WHERE punches.stageId=" + QString::number(stage_id)
			+ " AND punches.code=" + QString::number(quickevent::core::CodeDef::FINISH_PUNCH_CODE)
			+ " AND NOT EXISTS (SELECT 1 FROM cards WHERE cards.stageId=punches.stageId AND cards.siId=punches.siId)"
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
	q.execThrow("SELECT relayId, leg, competitorId FROM runs WHERE relayId IS NOT NULL AND stageId=" + QString::number(stage_id));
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

}

QList<Finding> FlyChecks::run(int stage_id, bool is_relays)
{
	QList<Finding> findings;
	const QString stage = QString::number(stage_id);
	addDuplicateSi(findings, stage_id);
	addRunnerFindings(findings, Severity::Warning, CheckType::MissingSi, stage_id,
			"(runs.siId IS NULL OR runs.siId=0)",
			"NULL", [](const auto &) { return tr("SI not entered"); });
	addRunnerFindings(findings, Severity::Warning, CheckType::LentCardNotReturned, stage_id,
			"(runs.cardLent OR runs.siId IN (SELECT siId FROM lentcards WHERE NOT ignored)) AND NOT runs.cardReturned"
			" AND EXISTS (SELECT 1 FROM cards WHERE cards.runId=runs.id)",
			"NULL", [](const auto &) { return tr("Card was read out but not returned"); });
	addRunnerFindings(findings, Severity::Warning, CheckType::MultipleReadouts, stage_id,
			// repeated readout of the same card data is harmless
			"runs.id IN (SELECT runId FROM cards WHERE stageId=" + stage + " GROUP BY runId HAVING COUNT(DISTINCT"
			" COALESCE(CAST(checkTime AS VARCHAR), '') || ';' || COALESCE(CAST(startTime AS VARCHAR), '') || ';'"
			" || COALESCE(CAST(finishTime AS VARCHAR), '') || ';' || COALESCE(punches, '')) > 1)",
			"(SELECT COUNT(*) FROM cards WHERE cards.runId=runs.id)",
			[](const auto &q) { return tr("Card read out %1 times with different data").arg(q.value(4).toInt()); });
	addFinishedNotReadOut(findings, stage_id);
	if (is_relays) {
		addRelayFindings(findings, stage_id);
	}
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
	}
	return {};
}

}
