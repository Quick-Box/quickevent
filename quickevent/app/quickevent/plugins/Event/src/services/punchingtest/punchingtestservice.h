#pragma once

#include "../service.h"

#include <QDateTime>
#include <QHash>
#include <QList>

class QTimer;
class QTcpServer;
class QTcpSocket;

namespace Event {
namespace services {

class PunchingTestServiceSettings : public ServiceSettings
{
	using Super = ServiceSettings;

	QF_VARIANTMAP_FIELD2(int, p, setP, unchInterval, 10) // seconds between ticks
	QF_VARIANTMAP_FIELD(QString, c, setC, lassFilter) // class name wildcard, empty = all classes

	// Per-card imperfections: probability = 1/N
	QF_VARIANTMAP_FIELD2(int, u, setU, nknownCardRate, 100) // wrong SI number
	QF_VARIANTMAP_FIELD2(int, m, setM, issingStartRate, 80) // no start punch
	QF_VARIANTMAP_FIELD2(int, m, setM, issingFinishRate, 250) // no finish punch
	QF_VARIANTMAP_FIELD2(int, e, setE, xtraPunchRate, 30) // extra wrong control
	QF_VARIANTMAP_FIELD2(int, b, setB, adCheckRate, 1800) // check outside window

	// Per-control imperfection: probability = 1/N
	QF_VARIANTMAP_FIELD2(int, m, setM, ispunchRate, 930) // missed control

	// Relays: shame start of the legs still waiting for a handover
	QF_VARIANTMAP_FIELD2(bool, s, setS, hameStartEnabled, true)
	QF_VARIANTMAP_FIELD2(int, s, setS, hameStartOffsetMin, 0) // minutes after the top 3 are decided

	// Radio punches served over the ROC protocol, see RocClient
	QF_VARIANTMAP_FIELD2(bool, r, setR, ocServerEnabled, false)
	QF_VARIANTMAP_FIELD2(int, r, setR, ocServerPort, 8088)
	QF_VARIANTMAP_FIELD(QString, r, setR, adioCodes) // e.g. "31,45,100"
	// ROC code of the start unit, free start classes only, 0 = start is not a radio control
	QF_VARIANTMAP_FIELD2(int, r, setR, adioStartCode, 0)

public:
	PunchingTestServiceSettings(const QVariantMap &o = QVariantMap()) : Super(o) {}
};

class PunchingTestService : public Service
{
	Q_OBJECT
	using Super = Service;
public:
	explicit PunchingTestService(QObject *parent);

	void run() override;
	void stop() override;

	PunchingTestServiceSettings settings() const { return PunchingTestServiceSettings(m_settings); }
	static QString serviceName();
	QString serviceDisplayName() const override;
	QString serviceDescription() const override;

private:
	struct Candidate {
		int run_id;
		int competitor_id;
		int si_id;
		int start_time_ms; // ms relative to stage start
		bool is_free_start;
		QString competitor_name;
	};
	struct PlannedPunch {
		int code;
		int time_ms; // ms since the stage start date midnight
	};
	// Times of a run shared by the radio punches and the card readout
	struct RunPlan {
		int start_ms; // ms since the stage start date midnight
		int finish_ms;
		QList<PlannedPunch> punches; // missed controls left out
		bool radio_start_done = false;
		int next_radio_ix = 0; // first punch not checked for a radio control yet
	};
	struct RocRecord {
		qint64 id;
		int code;
		int si_id;
		QDateTime time;
	};

	void onTimerTick();
	QList<Candidate> queryCandidates(int stage_id, int &waiting_for_handover) const;
	RunPlan planRun(const Candidate &cand) const;
	RunPlan &runPlan(const Candidate &cand);
	void generateRadioPunches(const QList<Candidate> &candidates, int race_time_ms);
	int shameStartTimeMs(int stage_id) const;
	QString classFilterSqlCondition() const;
	bool startRocServer();
	void onRocRequest(QTcpSocket *socket);
	qf::gui::framework::DialogWidget *createDetailWidget() override;

private:
	QTimer *m_timer = nullptr;
	QTcpServer *m_rocServer = nullptr;
	// ponytail: plans and radio punches are kept in memory only, lost on restart
	QHash<int, RunPlan> m_runPlans; // run id -> plan, removed on card readout
	QList<RocRecord> m_rocRecords;
	// Simulated race time, the latest finish read out, radio punches are sent up to it
	int m_raceTimeMs = 0; // ms since the stage start date midnight
	// ms since epoch, the ids keep growing over a restart, RocClient asks for ids above the last one seen
	qint64 m_nextRocId = QDateTime::currentMSecsSinceEpoch();
};

}} // namespace Event::services
