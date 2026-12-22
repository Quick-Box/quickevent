#include "punchingtestservice.h"
#include "punchingtestservicewidget.h"

#include "../../eventplugin.h"

#include <plugins/CardReader/src/cardreaderplugin.h>
#include <plugins/Runs/src/runsplugin.h>

#include <siut/sicard.h>
#include <siut/sipunch.h>
#include <siut/sitask.h>

#include <quickevent/core/codedef.h>
#include <quickevent/core/coursedef.h>
#include <quickevent/gui/reportoptionsdialog.h>

#include <qf/gui/framework/mainwindow.h>
#include <qf/core/sql/query.h>
#include <qf/core/log.h>

#include <QMessageBox>
#include <QTimer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrlQuery>

#include <algorithm>

using qf::gui::framework::getPlugin;

namespace Event::services {

PunchingTestService::PunchingTestService(QObject *parent)
	: Super(serviceName(), parent)
{
	m_rocServer = new QTcpServer(this);
	connect(m_rocServer, &QTcpServer::newConnection, this, [this]() {
		while (QTcpSocket *socket = m_rocServer->nextPendingConnection()) {
			connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
				onRocRequest(socket);
			});
			connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
		}
	});
	connect(this, &PunchingTestService::settingsChanged, this, [this]() {
		if (isRunning() && !startRocServer()) {
			stop();
		}
	});
}

QString PunchingTestService::serviceDescription() const
{
	return tr("For learning the program and testing. Generates random punch data simulating situations that can occur during a real race. Generated data has TEST written in the last column.\nDo not run it in a live race!");
}

QString PunchingTestService::serviceName()
{
	return QStringLiteral("PunchingTest");
}

QString PunchingTestService::serviceDisplayName() const
{
	return tr("Punching Test");
}

void PunchingTestService::run()
{
	// Asked also on auto start, the service must never resume silently on a real event.
	if (!isRunning()) {
		QMessageBox mbx(QMessageBox::Warning,
						serviceDisplayName(),
						tr("Do you really want to start the %1 service?").arg(serviceDisplayName()),
						QMessageBox::Yes | QMessageBox::No,
						qf::gui::framework::MainWindow::frameWork());
		mbx.setInformativeText(tr("The service generates test readout data into the currently open event."
								  " It is dedicated for testing and development purposes only"
								  " and must not be started for a real event."));
		mbx.setDefaultButton(QMessageBox::No);
		if (mbx.exec() != QMessageBox::Yes) {
			return;
		}
	}
	if (!startRocServer()) {
		return;
	}
	// Rebuilt by the next readout, the stage could have been switched
	m_raceTimeMs = 0;

	PunchingTestServiceSettings ss = settings();
	int interval_sec = ss.punchInterval();
	if (interval_sec <= 0)
		interval_sec = 10;

	if (!m_timer) {
		m_timer = new QTimer(this);
		connect(m_timer, &QTimer::timeout, this, &PunchingTestService::onTimerTick);
	}
	m_timer->start(interval_sec * 1000);
	setStatusMessage(tr("Running, interval: %1 s").arg(interval_sec));
	Super::run();
}

void PunchingTestService::stop()
{
	if (m_timer)
		m_timer->stop();
	m_rocServer->close();
	Super::stop();
}

QString PunchingTestService::classFilterSqlCondition() const
{
	// Same wildcard syntax as the class filter in the report options, '*' means anything
	using quickevent::gui::ReportOptionsDialog;
	ReportOptionsDialog::Options opts;
	opts.setUseClassFilter(true);
	opts.setClassFilterType(static_cast<int>(ReportOptionsDialog::FilterType::WildCard));
	opts.setClassFilter(settings().classFilter().trimmed());
	QString condition = ReportOptionsDialog::sqlWhereExpression(opts, 0);
	return condition.isEmpty()? QString(): QStringLiteral(" AND ") + condition;
}

int PunchingTestService::shameStartTimeMs(int stage_id) const
{
	// The shame start is announced for the whole event once the top 3 positions are decided
	// in every relay class. Legs with no SI assigned are left out of the counting, such a
	// relay can never finish and would block the announcement forever. The same applies
	// to the classes left out by the class filter.
	qf::core::sql::Query q;
	if (!q.exec(QStringLiteral(
			"SELECT relays.classId, MAX(runs.finishTimeMs) AS lastFinishMs, COUNT(*) AS legCount,"
			" SUM(CASE WHEN COALESCE(runs.finishTimeMs, 0)>0 THEN 1 ELSE 0 END) AS finishedCount"
			" FROM runs"
			" JOIN relays ON relays.id=runs.relayId"
			" JOIN classes ON classes.id=relays.classId"
			" WHERE runs.stageId=%1"
			" AND runs.isRunning"
			" AND relays.isRunning"
			" AND runs.siId>0"
			" AND NOT runs.notStart"
			"%2"
			" GROUP BY relays.classId, runs.relayId").arg(QString::number(stage_id), classFilterSqlCondition()))) {
		qfWarning() << "PunchingTestService: cannot query relay finish times";
		return 0;
	}

	QMap<int, int> relay_counts; // class id -> number of relays
	QMap<int, QList<int>> finish_times; // class id -> finish times of the finished relays
	while (q.next()) {
		int class_id = q.value(QStringLiteral("classId")).toInt();
		relay_counts[class_id]++;
		if (q.value(QStringLiteral("legCount")).toInt() == q.value(QStringLiteral("finishedCount")).toInt())
			finish_times[class_id] << q.value(QStringLiteral("lastFinishMs")).toInt();
	}

	int shame_start_ms = 0;
	for (auto it = relay_counts.cbegin(); it != relay_counts.cend(); ++it) {
		// Classes with less than 3 relays are decided by their last finisher
		int needed = qMin(3, it.value());
		QList<int> &times = finish_times[it.key()];
		if (times.count() < needed)
			return 0;
		std::sort(times.begin(), times.end());
		shame_start_ms = qMax(shame_start_ms, times[needed - 1]);
	}
	if (shame_start_ms == 0)
		return 0;
	return shame_start_ms + settings().shameStartOffsetMin() * 60 * 1000;
}

QList<PunchingTestService::Candidate> PunchingTestService::queryCandidates(int stage_id, int &waiting_for_handover) const
{
	auto *event_plugin = getPlugin<EventPlugin>();
	bool is_relays = event_plugin->eventConfig().isRelays();
	auto &rng = *QRandomGenerator::global();
	const PunchingTestServiceSettings ss = settings();

	// A relay leg starts at the handover, that is at the previous leg finish, so the legs
	// must be generated in the leg order.
	QString relay_cols = is_relays
		? QStringLiteral(", COALESCE(runs.leg, 1) AS leg"
			", (SELECT COALESCE(MAX(prev.finishTimeMs), 0) FROM runs prev"
			" WHERE prev.relayId=runs.relayId AND prev.leg=runs.leg-1) AS prevLegFinishMs")
		: QString();
	int shame_start_ms = (is_relays && ss.shameStartEnabled())? shameStartTimeMs(stage_id): 0;

	qf::core::sql::Query q;
	// Classes with free start have no drawn start times, their competitors punch
	// the start unit. Competitors of classes with drawn start times start on a signal and
	// have no start punch in the card.
	if (!q.exec(QStringLiteral(
			"SELECT runs.id, runs.competitorId, runs.siId, runs.startTimeMs,"
			" %3 AS isFreeStart,"
			" COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '') || ' ' || COALESCE(competitors.registration, '') AS competitorName"
			"%2"
			" FROM runs"
			" LEFT JOIN competitors ON competitors.id=runs.competitorId"
			" LEFT JOIN relays ON relays.id=runs.relayId"
			" LEFT JOIN classdefs ON (classdefs.classId=competitors.classId OR classdefs.classId=relays.classId)"
			" AND classdefs.stageId=runs.stageId"
			" LEFT JOIN classes ON classes.id=COALESCE(relays.classId, competitors.classId)"
			" WHERE runs.stageId=%1"
			" AND runs.isRunning"
			" AND NOT runs.notStart"
			"%4"
			" AND (runs.finishTimeMs IS NULL OR runs.finishTimeMs=0)").arg(stage_id).arg(relay_cols).arg(event_plugin->freeStartSqlCondition(), classFilterSqlCondition()))) {
		qfWarning() << "PunchingTestService: cannot query runs";
		return {};
	}

	QList<Candidate> candidates;
	waiting_for_handover = 0;
	const PunchingTestConfig punching_test_cfg = event_plugin->appDbConfig().punchingTestConfig(stage_id);
	while (q.next()) {
		Candidate cand;
		cand.run_id = q.value(QStringLiteral("id")).toInt();
		cand.competitor_id = q.value(QStringLiteral("competitorId")).toInt();
		// Every competitor reads out once, the card can stay unassigned (unknown or duplicate SI)
		if (punching_test_cfg.generatedCards.contains(cand.competitor_id)) {
			continue;
		}
		cand.si_id = q.value(QStringLiteral("siId")).toInt();
		cand.start_time_ms = q.value(QStringLiteral("startTimeMs")).toInt();
		// In relays the leg start time is taken over from the previous leg finish (handover),
		// a start punch in the card would overwrite it, see CardReaderPlugin::processCardToRunAssignment().
		cand.is_free_start = q.value(QStringLiteral("isFreeStart")).toBool() && !is_relays;
		cand.competitor_name = q.value(QStringLiteral("competitorName")).toString().trimmed();
		if (is_relays && q.value(QStringLiteral("leg")).toInt() > 1) {
			// Handover, or the shame start for the legs whose previous leg is still on the course
			int prev_leg_finish_ms = q.value(QStringLiteral("prevLegFinishMs")).toInt();
			cand.start_time_ms = (prev_leg_finish_ms > 0)? prev_leg_finish_ms: shame_start_ms;
			if (cand.start_time_ms <= 0) {
				waiting_for_handover++;
				continue;
			}
		}
		// Relay first legs have a mass start in waves, their start time is always known,
		// 0 means the stage start.
		// Drawn start time can be 0 or negative (official start before start00).
		if (!is_relays && (cand.is_free_start || q.value(QStringLiteral("startTimeMs")).isNull())) {
			// Runner has no drawn start — place randomly within the past 60 minutes
			cand.start_time_ms = static_cast<int>(rng.bounded(60U * 60U * 1000U));
		}
		candidates << cand;
	}
	return candidates;
}

PunchingTestService::RunPlan PunchingTestService::planRun(const Candidate &cand) const
{
	auto *event_plugin = getPlugin<EventPlugin>();
	auto &rng = *QRandomGenerator::global();
	auto *runs_plugin = getPlugin<Runs::RunsPlugin>();
	quickevent::core::CourseDef course = runs_plugin->courseCodesForRunId(cand.run_id);
	QVariantList codes = course.codes();

	RunPlan plan;
	plan.start_ms = event_plugin->stageStartMsec(event_plugin->currentStageId()) + cand.start_time_ms;
	// Finish 20..30 minutes after start
	int running_ms = (20 * 60 + static_cast<int>(rng.bounded(10U * 60U))) * 1000;
	plan.finish_ms = plan.start_ms + running_ms;

	quickevent::core::CodeDef start_cd = course.startCode();
	quickevent::core::CodeDef finish_cd = course.finishCode();
	int n_controls = codes.size();

	// Build per-leg distances: [start→ctrl0, ctrl0→ctrl1, …, ctrl[n-1]→finish]
	// Fall back to unit weights when GPS coordinates are absent.
	double prev_lat = start_cd.latitude(), prev_lon = start_cd.longitude();
	bool has_coords = (prev_lat != 0.0 || prev_lon != 0.0);

	QVector<double> leg_dist;
	leg_dist.reserve(n_controls + 1);
	for (int k = 0; k < n_controls; ++k) {
		quickevent::core::CodeDef cd(codes[k].toMap());
		if (has_coords) {
			double clat = cd.latitude(), clon = cd.longitude();
			leg_dist << Runs::RunsPlugin::latlng_distance(prev_lat, prev_lon, clat, clon);
			prev_lat = clat;
			prev_lon = clon;
		} else {
			leg_dist << 1.0;
		}
	}
	if (has_coords)
		leg_dist << Runs::RunsPlugin::latlng_distance(prev_lat, prev_lon, finish_cd.latitude(), finish_cd.longitude());
	else
		leg_dist << 1.0;

	// Noisy weights: leg_distance × U[0.8, 1.2] — simulates uneven terrain/navigation
	QVector<double> weights;
	weights.reserve(leg_dist.size());
	double total_weight = 0.0;
	for (double d : leg_dist) {
		double w = (d > 0.0 ? d : 1.0) * (0.8 + rng.generateDouble() * 0.4);
		weights << w;
		total_weight += w;
	}

	double cumulative_w = 0.0;
	for (int k = 0; k < n_controls; ++k) {
		cumulative_w += weights[k];
		if (rng.bounded(static_cast<quint32>(settings().mispunchRate())) == 0)
			continue;
		quickevent::core::CodeDef cd(codes[k].toMap());
		double t = cumulative_w / total_weight;
		plan.punches << PlannedPunch{cd.code(), plan.start_ms + static_cast<int>(t * running_ms)};
	}
	return plan;
}

PunchingTestService::RunPlan &PunchingTestService::runPlan(const Candidate &cand)
{
	auto it = m_runPlans.find(cand.run_id);
	if (it == m_runPlans.end()) {
		it = m_runPlans.insert(cand.run_id, planRun(cand));
	}
	return it.value();
}

void PunchingTestService::generateRadioPunches(const QList<Candidate> &candidates, int race_time_ms)
{
	const PunchingTestServiceSettings ss = settings();
	QSet<int> radio_codes;
	const QStringList code_list = ss.radioCodes().split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts);
	for (const QString &code : code_list) {
		radio_codes << code.toInt();
	}
	const int start_code = ss.radioStartCode();
	if (radio_codes.isEmpty() && start_code <= 0) {
		return;
	}
	auto *event_plugin = getPlugin<EventPlugin>();
	const QDateTime stage_midnight(event_plugin->stageStartDateTime(event_plugin->currentStageId()).date(), QTime(0, 0));
	// The runners in the forest punch the radio controls they have reached by the race time
	for (const Candidate &cand : candidates) {
		// A runner without SI has nothing to punch with
		if (cand.si_id <= 0) {
			continue;
		}
		RunPlan &plan = runPlan(cand);
		if (!plan.radio_start_done && plan.start_ms <= race_time_ms) {
			plan.radio_start_done = true;
			// Only the free start classes punch the start unit
			if (cand.is_free_start && start_code > 0) {
				m_rocRecords << RocRecord{m_nextRocId++, start_code, cand.si_id, stage_midnight.addMSecs(plan.start_ms)};
			}
		}
		while (plan.next_radio_ix < plan.punches.size() && plan.punches[plan.next_radio_ix].time_ms <= race_time_ms) {
			const PlannedPunch &planned = plan.punches[plan.next_radio_ix++];
			if (radio_codes.contains(planned.code)) {
				m_rocRecords << RocRecord{m_nextRocId++, planned.code, cand.si_id, stage_midnight.addMSecs(planned.time_ms)};
			}
		}
	}
}

void PunchingTestService::onTimerTick()
{
	auto *event_plugin = getPlugin<EventPlugin>();
	if (!event_plugin->isEventOpen()) {
		setStatusMessage(tr("No event open"), NecroLogLevel::Warning);
		return;
	}
	int stage_id = event_plugin->currentStageId();
	auto &rng = *QRandomGenerator::global();
	const PunchingTestServiceSettings ss = settings();

	int waiting_for_handover = 0;
	QList<Candidate> candidates = queryCandidates(stage_id, waiting_for_handover);

	if (candidates.isEmpty()) {
		if (waiting_for_handover > 0) {
			setStatusMessage(tr("Waiting for handover, %1 legs").arg(waiting_for_handover));
			return;
		}
		// Stopped first, the message box would pop up again on every tick otherwise
		stop();
		setStatusMessage(tr("No eligible runners left"));
		QString class_filter = ss.classFilter().trimmed();
		QMessageBox::information(qf::gui::framework::MainWindow::frameWork(),
								 serviceDisplayName(),
								 class_filter.isEmpty()
								 ? tr("Punches have been generated for all runners, the service was stopped.")
								 : tr("Punches have been generated for all runners in classes %1, the service was stopped.").arg(class_filter));
		return;
	}

	// Cards are read out roughly in the start order, a random pick among the earliest
	// starters simulates different running times.
	std::sort(candidates.begin(), candidates.end(), [](const Candidate &a, const Candidate &b) {
		return a.start_time_ms < b.start_time_ms;
	});
	static constexpr int START_ORDER_WINDOW = 5;
	int window = qMin(START_ORDER_WINDOW, static_cast<int>(candidates.size()));
	int ix = static_cast<int>(rng.bounded(static_cast<quint32>(window)));
	const Candidate &cand = candidates[ix];
	int run_id = cand.run_id;
	int competitor_id = cand.competitor_id;
	int si_id = cand.si_id;
	bool is_free_start = cand.is_free_start;
	QString competitor_name = cand.competitor_name;

	// The same times as the radio punches sent before, the plan is not needed after the readout
	const RunPlan plan = runPlan(cand);
	const qsizetype radio_count_before = m_rocRecords.size();
	if (ss.rocServerEnabled()) {
		// The readout moves the race on, the others in the forest punch the radio controls up to its finish
		m_raceTimeMs = std::max(m_raceTimeMs, plan.finish_ms);
		generateRadioPunches(candidates, m_raceTimeMs);
	}
	m_runPlans.remove(run_id);
	int abs_start_ms = plan.start_ms;
	int abs_finish_ms = plan.finish_ms;

	// SI card times are in seconds within 12-hour AM window (0..43199)
	static constexpr int SI_HALF_DAY_SEC = 12 * 3600;
	auto toSiSec = [](int abs_ms) {
		// Use positive modulo to handle pre-midnight edge cases
		return ((abs_ms / 1000) % SI_HALF_DAY_SEC + SI_HALF_DAY_SEC) % SI_HALF_DAY_SEC;
	};

	// Start punch exists only in classes with a free start, otherwise the card start time
	// must stay empty, so that the drawn start time in runs is not overwritten.
	int si_start_sec = is_free_start ? toSiSec(abs_start_ms) : siut::SICard::INVALID_SI_TIME;
	int si_finish_sec = toSiSec(abs_finish_ms);

	// Original SI and name are read before the swap below, they tell the operator whom the
	// punches belong to on a manual assign.
	QString generated_test_data_note = si_id > 0
		? tr("TEST, data for: %1, SI %2").arg(competitor_name).arg(si_id)
		: tr("TEST, data for: %1, no SI").arg(competitor_name);
	// A runner without SI reads out a card unknown to the event, like an unreported card
	if (si_id <= 0 || rng.bounded(static_cast<quint32>(ss.unknownCardRate())) == 0) {
		si_id = 1000000 + static_cast<int>(rng.bounded(8000000U));
	}

	if (rng.bounded(static_cast<quint32>(ss.missingStartRate())) == 0)
		si_start_sec = siut::SICard::INVALID_SI_TIME;

	if (rng.bounded(static_cast<quint32>(ss.missingFinishRate())) == 0)
		si_finish_sec = siut::SICard::INVALID_SI_TIME;

	// Check time: respect the event's "Card check" max-advance setting.
	// When enabled: 1/badCheckRate chance the runner checked too early (triggers bad-check).
	// When disabled: natural 1–2 minute window, no bad-check possible.
	int check_offset_sec;
	if (auto cfg = event_plugin->appDbConfig().eventConfig().maximumCardCheckAdvanceSec(); cfg.has_value()) {
		int max_sec = cfg.value();
		if (rng.bounded(static_cast<quint32>(ss.badCheckRate())) == 0) {
			// Bad check: checked too early — [max+1, max*3] seconds before start
			check_offset_sec = max_sec + 1 + static_cast<int>(rng.bounded(static_cast<quint32>(max_sec * 2)));
		} else {
			check_offset_sec = 1 + static_cast<int>(rng.bounded(static_cast<quint32>(max_sec)));
		}
	} else {
		check_offset_sec = 60 + static_cast<int>(rng.bounded(60U)); // 1–2 minutes
	}
	int si_check_sec = toSiSec(abs_start_ms - check_offset_sec * 1000);

	siut::SICard::PunchList punches;
	for (const PlannedPunch &planned : plan.punches) {
		punches << siut::SIPunch(planned.code, (planned.time_ms / 1000) % SI_HALF_DAY_SEC);
	}

	// Extra punch: a wrong control inserted at a chronologically correct position
	if (rng.bounded(static_cast<quint32>(ss.extraPunchRate())) == 0) {
		QSet<int> course_codes;
		for (const auto &v : punches)
			course_codes.insert(v.code);
		int extra_code = 0;
		const int code_range = quickevent::core::CodeDef::PUNCH_CODE_MAX
			- quickevent::core::CodeDef::PUNCH_CODE_MIN + 1;
		for (int attempt = 0; attempt < 20 && extra_code == 0; ++attempt) {
			int candidate = quickevent::core::CodeDef::PUNCH_CODE_MIN
				+ static_cast<int>(rng.bounded(static_cast<quint32>(code_range)));
			if (!course_codes.contains(candidate))
				extra_code = candidate;
		}
		if (extra_code > 0) {
			double t = rng.generateDouble();
			int extra_ms = abs_start_ms + static_cast<int>(t * (abs_finish_ms - abs_start_ms));
			int extra_sec = (extra_ms / 1000) % SI_HALF_DAY_SEC;
			siut::SIPunch extra_punch(extra_code, extra_sec);
			// Insert at the position that keeps the list in chronological order
			int insert_at = punches.size();
			for (int i = 0; i < punches.size(); ++i) {
				if (extra_sec < punches[i].time) {
					insert_at = i;
					break;
				}
			}
			punches.insert(insert_at, extra_punch);
		}
	}

	siut::SICard card;
	card.cardNumber = si_id;
	card.checkTime  = si_check_sec;
	card.startTime  = si_start_sec;
	card.finishTime = si_finish_sec;
	card.punches    = punches;

	if (ss.rocServerEnabled()) {
		setStatusMessage(tr("Card SI %1, %2 controls, radio punches: +%3 / %4").arg(si_id).arg(punches.size())
			.arg(m_rocRecords.size() - radio_count_before).arg(m_rocRecords.size()));
	}
	else {
		setStatusMessage(tr("Card SI %1, %2 controls").arg(si_id).arg(punches.size()));
	}

	getPlugin<CardReader::CardReaderPlugin>()->emitSiTaskFinished(
		static_cast<int>(siut::SiTask::Type::CardRead),
		card.toVariantMap(),
		generated_test_data_note);

	// ponytail: whole id list rewritten on every card, fine for a test tool with ~1000 competitors
	auto &app_db_config = event_plugin->appDbConfig();
	PunchingTestConfig punching_test_cfg = app_db_config.punchingTestConfig(stage_id);
	punching_test_cfg.generatedCards.insert(competitor_id);
	app_db_config.setPunchingTestConfig(stage_id, punching_test_cfg);
}

bool PunchingTestService::startRocServer()
{
	m_rocServer->close();
	const PunchingTestServiceSettings ss = settings();
	if (!ss.rocServerEnabled()) {
		return true;
	}
	if (!m_rocServer->listen(QHostAddress::Any, static_cast<quint16>(ss.rocServerPort()))) {
		setStatusMessage(tr("Cannot start ROC server on port %1: %2").arg(ss.rocServerPort()).arg(m_rocServer->errorString()), NecroLogLevel::Error);
		return false;
	}
	return true;
}

void PunchingTestService::onRocRequest(QTcpSocket *socket)
{
	// The whole request head is read before answering, closing a socket with unread data resets the connection
	const QByteArray head = socket->peek(socket->bytesAvailable());
	if (!head.contains("\r\n\r\n")) {
		return;
	}
	socket->readAll();
	// GET /roc?unitId=1&lastId=0&date=2026-12-13&time=00:00:00 HTTP/1.1, unitId is ignored
	const QList<QByteArray> request_line = head.left(head.indexOf("\r\n")).split(' ');
	const QUrlQuery query(QUrl(QString::fromLatin1(request_line.value(1))));
	const qint64 last_id = query.queryItemValue(QStringLiteral("lastId")).toLongLong();
	const QDateTime from(QDate::fromString(query.queryItemValue(QStringLiteral("date")), Qt::ISODate),
						 QTime::fromString(query.queryItemValue(QStringLiteral("time")), QStringLiteral("hh:mm:ss")));
	QByteArray body;
	for (const RocRecord &rec : std::as_const(m_rocRecords)) {
		if (rec.id <= last_id || (from.isValid() && rec.time < from)) {
			continue;
		}
		body += QStringLiteral("%1;%2;%3;%4\n").arg(rec.id).arg(rec.code).arg(rec.si_id)
			.arg(rec.time.toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"))).toUtf8();
	}
	socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nConnection: close\r\nContent-Length: "
		+ QByteArray::number(body.size()) + "\r\n\r\n" + body);
	socket->disconnectFromHost();
}

qf::gui::framework::DialogWidget *PunchingTestService::createDetailWidget()
{
	return new PunchingTestServiceWidget();
}

} // namespace Event::services
