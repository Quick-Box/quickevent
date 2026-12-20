#include "relaysplugin.h"
#include "shortcuts.h"
#include "relaydocument.h"
#include "relaywidget.h"
#include "relayswidget.h"

#include <quickevent/core/og/timems.h>
#include <quickevent/core/si/checkedcard.h>
#include <quickevent/core/utils.h>
#include <quickevent/core/runstatus.h>
#include <quickevent/core/classdef.h>
#include <quickevent/core/exporters/iofresultsdelta.h>

#include <qf/gui/framework/mainwindow.h>
#include <qf/gui/framework/stackedcentralwidget.h>
#include <qf/gui/framework/dockwidget.h>
#include <qf/gui/dialogs/dialog.h>
#include <qf/gui/action.h>
#include <qf/gui/menubar.h>

#include <qf/core/sql/connection.h>
#include <qf/core/utils/treetable.h>
#include <qf/core/utils/htmlutils.h>
#include <qf/gui/model/sqltablemodel.h>
#include <qf/core/log.h>
#include <qf/core/assert.h>
#include <plugins/Event/src/eventplugin.h>
#include <plugins/Runs/src/runsplugin.h>

#include <QFile>
#include <algorithm>

#include <qf/core/utils/timescope.h>

namespace qff = qf::gui::framework;
namespace qfd = qf::gui::dialogs;
namespace qfm = qf::gui::model;
namespace qfs = qf::core::sql;
namespace qog = quickevent::core::og;
using ::PartWidget;
using qff::getPlugin;
using Event::EventPlugin;
using Runs::RunsPlugin;

namespace Relays {
namespace {
using qog::quantizeDatetimeMsec;
using qog::quantizeTimeMsec;
using quickevent::core::SharedPosition;
}

RelaysPlugin::RelaysPlugin(QObject *parent)
	: Super("Relays", parent)
{
	connect(this, &RelaysPlugin::installed, this, &RelaysPlugin::onInstalled, Qt::QueuedConnection);
}

QObject *RelaysPlugin::createRelayDocument(QObject *parent)
{
	auto *ret = new  RelayDocument(parent);
	return ret;
}

int RelaysPlugin::editRelay(int id, int mode)
{
	qfLogFuncFrame() << "id:" << id;
	auto *w = new  RelayWidget();
	w->setWindowTitle(tr("Edit Relay"));
	qfd::Dialog dlg(QDialogButtonBox::Save | QDialogButtonBox::Cancel, m_partWidget);
	dlg.setDefaultButton(QDialogButtonBox::Save);
	dlg.setCentralWidget(w);
	w->load(id, (qfm::DataDocument::RecordEditMode)mode);
	return dlg.exec();
}

void RelaysPlugin::assignFirstLegStartTime(int relay_id)
{
	qfLogFuncFrame() << "relay id:" << relay_id;
	qfs::Query q;
	q.execThrow("SELECT classdefs.startTimeMin FROM relays"
				" JOIN classdefs ON classdefs.classId=relays.classId"
				" WHERE relays.id=" QF_IARG(relay_id)
				" AND classdefs.stageId=1");
	if(q.next()) {
		QVariant start_time_min = q.value(0);
		if(start_time_min.isNull())
			return; // class start time is not set yet
		int start_time = start_time_min.toInt() * 60 * 1000;
		q.execThrow("UPDATE runs SET startTimeMs=" QF_IARG(start_time)
					" WHERE relayId=" QF_IARG(relay_id)
					" AND leg=1"
					" AND startTimeMs IS NULL");
	}
}

void RelaysPlugin::onInstalled()
{
	auto [part_widget, relays_widget] = qff::initPluginWidget<RelaysWidget, PartWidget>(tr("&Relays"), featureId(), Shortcuts::ModuleRelays);
	m_partWidget = part_widget;
	Q_UNUSED(relays_widget)

	auto *scw = qobject_cast<qff::StackedCentralWidget*>(qff::MainWindow::frameWork()->centralWidget());
	if(scw)
		scw->setPartVisible(featureId(), false);

	auto *event_plugin = getPlugin<EventPlugin>();
	connect(event_plugin, &Event::EventPlugin::eventOpenChanged, this, [this]() {
		auto *scw = qobject_cast<qff::StackedCentralWidget*>(qff::MainWindow::frameWork()->centralWidget());
		if(!scw)
			return;
		auto *ep = getPlugin<EventPlugin>();
		bool event_open = ep->isEventOpen();
		bool is_relays = event_open && ep->appDbConfig().eventConfig().isRelays();
		scw->setPartVisible(featureId(), is_relays);
		if(event_open && !is_relays && m_partWidget && m_partWidget->isActive())
			scw->setActivePart(QStringLiteral("Runs"), true);
	});
	connect(event_plugin, &Event::EventPlugin::dbEventNotify, this, &RelaysPlugin::onDbEventNotify);

	emit nativeInstalled();
}

void RelaysPlugin::onDbEventNotify(const QString &domain, int connection_id, const QVariant &data)
{
	Q_UNUSED(connection_id)
	qfLogFuncFrame() << "domain:" << domain << "payload:" << data;
	if(domain == QLatin1String(Event::EventPlugin::DBEVENT_CARD_PROCESSED_AND_ASSIGNED)) {
		processRunnerFinished(quickevent::core::si::CheckedCard(data.toMap()));
	}
	emit dbEventNotify(domain, connection_id, data);
}

void RelaysPlugin::processRunnerFinished(const quickevent::core::si::CheckedCard &checked_card)
{
	Q_UNUSED(checked_card)
	qfLogFuncFrame();// << checked_card;
	/// recalculate team times

}

namespace {

struct Organization {
	int id = 0;
	QString name;
	QString shortName;
};

// IOF XML v3 ResultStatus of relay leg
enum class LegStatus
{
	OK,
	Active,			// runner is on course
	Inactive,		// runner is waiting for start or handover
	DidNotStart,
	DidNotFinish,
	MissingPunch,
	Disqualified,
	NotCompeting,
	OverTime,
};

QString legStatusToString(LegStatus status)
{
	switch (status) {
	case LegStatus::OK: return QStringLiteral("OK");
	case LegStatus::Active: return QStringLiteral("Active");
	case LegStatus::Inactive: return QStringLiteral("Inactive");
	case LegStatus::DidNotStart: return QStringLiteral("DidNotStart");
	case LegStatus::DidNotFinish: return QStringLiteral("DidNotFinish");
	case LegStatus::MissingPunch: return QStringLiteral("MissingPunch");
	case LegStatus::Disqualified: return QStringLiteral("Disqualified");
	case LegStatus::NotCompeting: return QStringLiteral("NotCompeting");
	case LegStatus::OverTime: return QStringLiteral("OverTime");
	}
	return {};
}

LegStatus legStatusFromString(const QString &status)
{
	if (status == "OK") return LegStatus::OK;
	if (status == "Active") return LegStatus::Active;
	if (status == "Inactive") return LegStatus::Inactive;
	if (status == "DidNotStart") return LegStatus::DidNotStart;
	if (status == "DidNotFinish") return LegStatus::DidNotFinish;
	if (status == "MissingPunch") return LegStatus::MissingPunch;
	if (status == "Disqualified") return LegStatus::Disqualified;
	if (status == "NotCompeting") return LegStatus::NotCompeting;
	if (status == "OverTime") return LegStatus::OverTime;
	qfWarning() << "Unknown leg status:" << status;
	return LegStatus::DidNotStart;
}

LegStatus legStatusFromRunStatus(const quickevent::core::RunStatus &run_status)
{	// same priority as RunStatus::toXmlExportString()
	if (run_status.isNotCompeting())
		return LegStatus::NotCompeting;
	if (run_status.isDisqualifiedByOrganizer())
		return LegStatus::Disqualified;
	if (run_status.isMissingPunch())
		return LegStatus::MissingPunch;
	if (run_status.isDidNotStart())
		return LegStatus::DidNotStart;
	if (run_status.isDidNotFinish())
		return LegStatus::DidNotFinish;
	if (run_status.isOverTime())
		return LegStatus::OverTime;
	return LegStatus::OK;
}

struct Leg
{
	QString fullName;
	QString firstName;
	QString lastName;
	QString reg;
	QString iofId;
	Organization org;
	QString country;
	int runId = 0;
	//int courseId = 0;
	int time = 0;
	int pos = 0;
	int loss = 0;
	int lossOverall = 0;
	int stime = 0;
	int spos = 0;
	quickevent::core::RunStatus runStatus;

	bool isFinishedOk() const {
		return ogTime() < quickevent::core::og::TimeMs::MAX_REAL_TIME_MSEC;
	}

	int ogTime() const {
		if(runStatus.isOk()) {
			if(time > 0)
				return time;
			return quickevent::core::og::TimeMs::NOT_FINISH_TIME_MSEC;
		}
		return runStatus.ogTime();
	}
};

struct Relay
{
	QString name;
	Organization org;
	QVector<Leg> legs;
	int relayNumber = 0;
	int relayId = 0;

	int time(int leg_cnt) const
	{
		int ret = 0;
		for (int i = 0; i < qMin(legs.count(), leg_cnt); ++i) {
			const Leg &leg = legs[i];
			if (leg.isFinishedOk())
				ret += leg.time;
			else
				return leg.ogTime();
		}
		return (legs.count() < leg_cnt) ? 0 : ret;
	}
	LegStatus legStatus(int legno) const
	{	// IOF XML status of single leg
		const Leg &leg = legs[legno];
		if(leg.runId == 0)
			return LegStatus::DidNotStart;	// no runner assigned to the leg
		if(!leg.runStatus.isOk())
			return legStatusFromRunStatus(leg.runStatus);
		if(leg.time > 0)
			return LegStatus::OK;
		// leg is not finished yet, runner is on course (Active) or waiting for handover (Inactive)
		bool is_started = (legno == 0)? isStarted: legs[legno - 1].time > 0;
		return is_started? LegStatus::Active: LegStatus::Inactive;
	}
	LegStatus status(int leg_cnt) const
	{	// status after N legs (summary status)
		for (int i = 0; i < qMin(legs.count(), leg_cnt); ++i) {
			const Leg &leg = legs[i];
			if(leg.runId == 0)
				return LegStatus::DidNotStart;	// no runner assigned to the leg
			if(!leg.runStatus.isOk())
				return legStatusFromRunStatus(leg.runStatus);
		}
		if (legs.count() < leg_cnt)
			return LegStatus::DidNotStart;	// relay leg not found
		for (int i = 0; i < leg_cnt; ++i) {
			if(legs[i].time <= 0)
				return legStatus(i);
		}
		return LegStatus::OK;
	}

	bool isStarted = true;
};
}

qf::core::utils::TreeTable RelaysPlugin::nLegsResultsTable(const QString &where_option, int leg_count, int places, bool exclude_not_finish, const QString &relay_filter)
{
	qfLogFuncFrame() << "leg cnt:" << leg_count;
	qf::core::utils::TreeTable tt;
	tt.setValue("event", getPlugin<EventPlugin>()->eventConfig().toVariantMap());
	tt.setValue("stageStart", getPlugin<EventPlugin>()->stageStartDateTime(1));
	tt.appendColumn("className", QMetaType(QMetaType::QString));
	qfs::QueryBuilder qb;
	qb.select2("classes", "id, name")
			.from("classes")
			.orderBy("classes.name");
	if(!where_option.isEmpty()) {
		qb.where(where_option);
	}
	qfs::Query q;
	q.execThrow(qb.toString());
	while(q.next()) {
		qf::core::utils::TreeTable tt2 = nLegsClassResultsTable(q.value("classes.id").toInt(), leg_count, places, exclude_not_finish, relay_filter);
		// relay filter (region) can leave class without relays, such class is not printed
		if(!relay_filter.isEmpty() && tt2.rowCount() == 0) {
			continue;
		}
		int ix = tt.appendRow();
		qf::core::utils::TreeTableRow tt_row = tt.row(ix);
		tt_row.setValue("classId", q.value("classes.id"));
		tt_row.setValue("className", q.value("classes.name"));
		tt_row.appendTable(tt2);
		tt.setRow(ix, tt_row);
		//qfDebug() << tt2.toString();
	}
	auto wt = [tt]() {
		QFile f("/home/fanda/t/relays.json");
		if (f.open(QFile::WriteOnly)) {
			f.write(tt.toString().toUtf8());
		}
		return f.fileName();
	};
	qfDebug() << "nLegsResultsTable table:" << wt();
	return tt;
}
namespace {
QPair <int, QString> getClubFromName(QString name)
{
	qf::core::sql::Query q;
	q.exec(QStringLiteral("SELECT importId, abbr, name FROM clubs WHERE name='%1'").arg(name), qf::core::Exception::Throw);
	if (q.next())
		return qMakePair(q.value(0).toInt(), q.value(1).toString());
	return qMakePair<int, QString>(0,"");
}
}

qf::core::utils::TreeTable RelaysPlugin::nLegsClassResultsTable(int class_id, int leg_count, int max_places, bool exclude_not_finish, const QString &relay_filter)
{
	const auto time_precision = qog::TimeMs::defaultTimeMeasurementPrecision();
	int max_leg = 0;
	qfs::Query q;
	{
		qfs::QueryBuilder qb;
		qb.select("relayLegCount")
			.from("classdefs")
			.where("classId=" QF_IARG(class_id));
		q.execThrow(qb.toString());
		if(q.next())
			max_leg = q.value(0).toInt();
	}
	if(max_leg == 0) {
		qfError() << "Leg count not defined for class id:" << class_id;
		return qf::core::utils::TreeTable();
	}
	leg_count = std::min(leg_count, max_leg);

	QList<Relay> relays;
	//QStringList relay_ids;
	const QDateTime start00 = getPlugin<EventPlugin>()->stageStartDateTime(1);
	const bool is_race_started = !start00.isValid() || QDateTime::currentDateTime() >= start00;
	{
		qfs::QueryBuilder qb;
		qb.select2("relays", "id, club, name, number")
				.select2("clubs", "id, name, abbr, importId")
				.select("COALESCE(relays.club, '') || ' ' || COALESCE(relays.name, '') AS relayName")
				.from("relays")
				.join("relays.club", "clubs.abbr")
				.where("relays.classId=" QF_IARG(class_id))
				.where("relays.isRunning")
				.where(relay_filter);
		q.execThrow(qb.toString());
		while(q.next()) {
			Relay r;
			r.relayId = q.value("relays.id").toInt();
			r.relayNumber = q.value("relays.number").toInt();
			r.name = q.value("relayName").toString();
			r.isStarted = is_race_started;
			r.org = {
				.id = q.value("clubs.importId").toInt(),
				.name = q.value("clubs.name").toString(),
				.shortName = q.value("clubs.abbr").toString()
			};
			for (int i = 0; i < leg_count; ++i) {
				r.legs << Leg();
			}
			relays << r;
			qfDebug() << r.name;
		}
	}
	{
		qfs::QueryBuilder qb;
		qb.select2("competitors", "id, registration, iofId")
				.select2("runs", "id, relayId, leg, isRunning")
				.select2("competitors", "firstName, lastName, club, country")
				.select("COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '') AS competitorName")
				.from("runs")
				.join("runs.competitorId", "competitors.id")
				.joinRestricted("runs.relayId", "relays.id", "relays.classId=" QF_IARG(class_id), qfs::QueryBuilder::INNER_JOIN)
				//.where("runs.relayId IN (" + relay_ids.join(',') + ")")
				.where("runs.leg>0 AND runs.leg<=" + QString::number(leg_count))
				.orderBy("runs.relayId, runs.leg");
		q.execThrow(qb.toString());
		while(q.next()) {
			if (!q.value("isRunning").toBool())
				continue;
			int relay_id = q.value("runs.relayId").toInt();
			for (int i = 0; i < relays.count(); ++i) {
				if(relays[i].relayId == relay_id) {
					Relay &relay = relays[i];
					int legno = q.value("runs.leg").toInt();
					Leg &leg = relay.legs[legno - 1];
					leg.fullName = q.value("competitorName").toString();
					leg.firstName = q.value("firstName").toString();
					leg.lastName = q.value("lastName").toString();
					leg.runId = q.value("runs.id").toInt();
					leg.reg = q.value("competitors.registration").toString();
					leg.iofId = q.value("competitors.iofId").toString();
					//leg.courseId = getPlugin<RunsPlugin>()->courseForRun(leg.runId);
					leg.org.name = q.value("competitors.club").toString();
					auto club = getClubFromName(leg.org.name);
					leg.org.id = club.first;
					leg.org.shortName = club.second;
					leg.country = q.value("competitors.country").toString();
					break;
				}
			}
		}
	}
	for (int legno = 0; legno < leg_count; ++legno) {
		qfs::QueryBuilder qb;
		qb.select2("runs", "id, relayId, timeMs," + quickevent::core::RunStatus::runsTableColumns().join(","))
				.from("runs")
				.joinRestricted("runs.relayId", "relays.id",
								"relays.classId=" QF_IARG(class_id)
								" AND runs.leg=" QF_IARG(legno + 1)
								" AND runs.isRunning"
								, qfs::QueryBuilder::INNER_JOIN)
				.orderBy("runs.disqualified, runs.timeMs");
		q.execThrow(qb.toString());
		int run_pos = 1;
		SharedPosition shared_pos;
		int winner_time = 0;
		while(q.next()) {
			int relay_id = q.value("runs.relayId").toInt();
			for (int i = 0; i < relays.count(); ++i) {
				if(relays[i].relayId == relay_id) {
					if(run_pos == 1) {
						winner_time = quantizeTimeMsec(q.value("timeMs").toInt(), time_precision);
					}
					int run_id = q.value("runs.id").toInt();
					Relay &relay = relays[i];
					Leg &leg = relay.legs[legno];
					if(leg.runId != run_id) {
						qfError() << "internal error, leg:" << legno << "runId check:" << leg.runId << "should equal" << run_id;
					}
					else {
						leg.runStatus = quickevent::core::RunStatus::fromQuery(q);
						leg.time = q.value("timeMs").toInt();
						int time_ms = quantizeTimeMsec(leg.time, time_precision);
						leg.loss = time_ms - winner_time;
						if (leg.runStatus.isOk() && leg.time > 0) {
							leg.pos = shared_pos.next(run_pos, time_ms);
							run_pos++;
						}
					}
					break;
				}
			}
		}
	}
	/// compute overal legs positions
	for (int legno = 0; legno < leg_count; ++legno) {
		struct LegTime {
			int relayId;
			int stime;
		};
		QList<LegTime> relay_stime;
		for (int i = 0; i < relays.count(); ++i) {
			Relay &relay = relays[i];
			Leg &leg = relay.legs[legno];
			if(leg.runStatus.isOk() && leg.time > 0) {
				if(legno == 0)
					leg.stime = leg.time;
				else if(relay.legs[legno-1].stime > 0)
					leg.stime = leg.time + relay.legs[legno-1].stime;
			}
			if(leg.stime > 0)
				relay_stime << LegTime{ .relayId = relay.relayId,  .stime = leg.stime };
		}
		std::sort(relay_stime.begin(), relay_stime.end(), [](const LegTime &a, const LegTime &b) {return a.stime < b.stime;});
		int pos = 0;
		SharedPosition shared_pos;
		int winner_time = (!relay_stime.empty()) ? quantizeTimeMsec(relay_stime.begin()->stime, time_precision) : 0;
		for(const auto &p : relay_stime) {
			int relay_id = p.relayId;
			for (int i = 0; i < relays.count(); ++i) {
				if(relays[i].relayId == relay_id) {
					Relay &relay = relays[i];
					Leg &leg = relay.legs[legno];
					int stime = quantizeTimeMsec(p.stime, time_precision);
					leg.spos = shared_pos.next(++pos, stime);
					leg.lossOverall = stime - winner_time;
					break;
				}
			}
		}
	}
	if(exclude_not_finish) {
		/*
		relays.erase(std::remove_if(relays.begin(),
									  relays.end(),
									  [](const Relay &r){return r.time(leg_count) == TIME_NOT_FINISH;}),
					   relays.end());
		*/
		QMutableListIterator<Relay> i(relays);
		while (i.hasNext()) {
			const Relay &r = i.next();
			if(r.time(leg_count) == qog::TimeMs::NOT_FINISH_TIME_MSEC) {
				i.remove();
			}
		}
	}
	/// sort relays
	std::sort(relays.begin(), relays.end(), [leg_count](const Relay &a, const Relay &b) {
		return a.time(leg_count) < b.time(leg_count);
	});

	qf::core::utils::TreeTable tt;
	tt.appendColumn("pos", QMetaType(QMetaType::Int));
	tt.appendColumn("name", QMetaType(QMetaType::QString));
	tt.appendColumn("relayNumber", QMetaType(QMetaType::Int));
	tt.appendColumn("id", QMetaType(QMetaType::Int));
	tt.appendColumn("time", QMetaType(QMetaType::Int));
	tt.appendColumn("status", QMetaType(QMetaType::QString));
	SharedPosition shared_pos;
	for (int i = 0; i < relays.count() && i < max_places; ++i) {
		int ix = tt.appendRow();
		qf::core::utils::TreeTableRow tt_row = tt.row(ix);
		const Relay &relay = relays[i];
		int time = relay.time(leg_count);
		int pos = shared_pos.next(i+1, quantizeTimeMsec(time, time_precision));
		tt_row.setValue("pos", (time <= qog::TimeMs::MAX_REAL_TIME_MSEC)? pos: 0);
		tt_row.setValue("name", relay.name);
		tt_row.setValue("relayNumber", relay.relayNumber);
		tt_row.setValue("orgId", relay.org.id);
		tt_row.setValue("orgName", relay.org.name);
		tt_row.setValue("orgShortName", relay.org.shortName);
		tt_row.setValue("id", relay.relayId);
		tt_row.setValue("time", time);
		tt_row.setValue("status", legStatusToString(relay.status(relay.legs.count())));
		qfDebug() << tt.rowCount() << relay.name;
		qf::core::utils::TreeTable tt2;
		tt2.appendColumn("competitorName", QMetaType(QMetaType::QString));
		tt2.appendColumn("firstName", QMetaType(QMetaType::QString));
		tt2.appendColumn("lastName", QMetaType(QMetaType::QString));
		tt2.appendColumn("registration", QMetaType(QMetaType::QString));
		tt2.appendColumn("iofId", QMetaType(QMetaType::QString));
		tt2.appendColumn("time", QMetaType(QMetaType::Int));
		tt2.appendColumn("pos", QMetaType(QMetaType::Int));
		tt2.appendColumn("loss", QMetaType(QMetaType::Int));
		tt2.appendColumn("lossOverall", QMetaType(QMetaType::Int));
		tt2.appendColumn("status", QMetaType(QMetaType::QString));
		tt2.appendColumn("stime", QMetaType(QMetaType::Int));
		tt2.appendColumn("spos", QMetaType(QMetaType::Int));
		tt2.appendColumn("runId", QMetaType(QMetaType::Int));
		tt2.appendColumn("courseId", QMetaType(QMetaType::Int));
		tt2.appendColumn("sstatus", QMetaType(QMetaType::QString));
		for (int j = 0; j < relay.legs.count(); ++j) {
			const Leg &leg = relay.legs[j];
			int ix2 = tt2.appendRow();
			qf::core::utils::TreeTableRow tt2_row = tt2.row(ix2);
			tt2_row.setValue("competitorName", leg.fullName);
			tt2_row.setValue("firstName", leg.firstName);
			tt2_row.setValue("lastName", leg.lastName);
			tt2_row.setValue("registration", leg.reg);
			tt2_row.setValue("iofId", leg.iofId);
			tt2_row.setValue("time", leg.ogTime());
			tt2_row.setValue("pos", leg.pos);
			tt2_row.setValue("loss", leg.loss);
			tt2_row.setValue("lossOverall", leg.lossOverall);
			tt2_row.setValue("status", legStatusToString(relay.legStatus(j)));
			tt2_row.setValue("stime", leg.stime);
			tt2_row.setValue("spos", leg.spos);
			tt2_row.setValue("runId", leg.runId);
			tt2_row.setValue("sstatus", legStatusToString(relay.status(j+1)));
			tt2_row.setValue("orgId", leg.org.id);
			tt2_row.setValue("orgName", leg.org.name);
			tt2_row.setValue("orgShortName", leg.org.shortName);
			tt2_row.setValue("country", leg.country);
			//tt2_row.setValue("courseId", leg.courseId);
			tt2.setRow(ix2, tt2_row);
			qfDebug() << '\t' << leg.pos << leg.fullName;
		}
		tt_row.appendTable(tt2);
		tt.setRow(ix, tt_row);
	}
	//qfInfo() << tt.toString();
	return tt;
}

QVariant RelaysPlugin::startListByClassesTableData(const QString &class_filter, bool with_vacants)
{
	qfLogFuncFrame() << class_filter;
	qf::gui::model::SqlTableModel model;
	qf::gui::model::SqlTableModel model2;
	{
		qf::core::sql::QueryBuilder qb;
		qb.select2("classes", "id, name")
			.from("classes")
			.orderBy("classes.name");//.limit(1);
		if(!class_filter.isEmpty()) {
			qb.where(class_filter);
		}
		model.setQueryBuilder(qb, true);
	}
	//console.info("currentStageTable query:", reportModel.effectiveQuery());
	model.reload();
	qf::core::utils::TreeTable tt = model.toTreeTable();
	tt.setValue("event", getPlugin<EventPlugin>()->eventConfig().toVariantMap());
	tt.setValue("stageStart", getPlugin<EventPlugin>()->stageStartDateTime(1));
	{
		qf::core::sql::QueryBuilder qb;
		qb.select2("relays", "id, name, number")
				.select2("clubs", "name")
				.select("clubs.abbr, clubs.name, COALESCE(relays.club, '') || ' ' || COALESCE(relays.name, '') AS relayName")
				.from("relays")
				.join("relays.club", "clubs.abbr")
				.where("relays.classId={{class_id}}")
				.orderBy("relays.number, relayName");
		if (!with_vacants)
			qb.where("relays.isRunning");

		model.setQueryBuilder(qb, true);
	}
	{
		qf::core::sql::QueryBuilder qb;
		qb.select2("competitors", "registration, iofId")
			.select("competitors.firstName, competitors.lastName, COALESCE(competitors.lastName, '') || ' ' || COALESCE(competitors.firstName, '') AS competitorName")
			.select2("runs", "id, leg, siId, startTimeMs")
			.from("runs")
			.join("runs.competitorId", "competitors.id")
			.join("runs.relayId", "relays.id")
			.where("runs.relayId={{relay_id}}")
			.where("runs.isRunning")
			.orderBy("runs.leg");
		model2.setQueryBuilder(qb, true);
	}
	for(int i=0; i<tt.rowCount(); i++) {
		int class_id = tt.row(i).value("classes.id").toInt();
		//console.debug("class id:", class_id);
		QVariantMap qm;
		qm["class_id"] = class_id;
		model.setQueryParameters(qm);
		model.reload();
		qf::core::utils::TreeTable tt2 = model.toTreeTable();
		for (int j = 0; j < tt2.rowCount(); ++j) {
			int relay_id = tt2.row(j).value("relays.id").toInt();
			QVariantMap qm2;
			qm2["relay_id"] = relay_id;
			model2.setQueryParameters(qm2);
			model2.reload();
			qf::core::utils::TreeTable tt3 = model2.toTreeTable();
			tt2.appendTable(j, tt3);
		}
		tt.appendTable(i, tt2);
	}
	//qfInfo() << tt.toString();
	return tt.toVariant();
}
namespace{
void append_list(QVariantList &lst, const QVariantList &new_lst)
{
	lst.insert(lst.count(), new_lst);
}

QString datetime_to_string(const QDateTime &dt)
{
	return quickevent::core::Utils::dateTimeToIsoStringWithUtcOffset(dt);
}
}
QString RelaysPlugin::resultsIofXml30(quickevent::core::exporters::IofResultsDelta *delta)
{
	const QString full_status = RunsPlugin::iofResultListStatus(1); // relays have a single stage
	const bool is_delta = delta && delta->begin(1, full_status);
	bool has_changes = false;
	QDateTime start00 = getPlugin<EventPlugin>()->stageStartDateTime(1);
	qfDebug() << "creating table";
	const auto &event_config = getPlugin<EventPlugin>()->eventConfig();
	const auto time_precision = event_config.timeMeasurementPrecision;
	auto quantize_time = [time_precision](int time_ms) {
		return quantizeTimeMsec(time_ms, time_precision);
	};
	auto quantize_datetime = [time_precision](QDateTime date_time) {
		return quantizeDatetimeMsec(date_time, time_precision);
	};
	bool is_iof_race = event_config.iofRace;
	//auto tt_classes = getPlugin<RelaysPlugin>()->nLegsResultsTable("classes.name='D105'", 999, 999999, false);
	auto tt_classes = getPlugin<RelaysPlugin>()->nLegsResultsTable(QString(), 999, 999999, false);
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
		QVariantMap event = tt_classes.value("event").toMap();
		if (!is_iof_race)
			event_lst.insert(event_lst.count(), QVariantList{"Id", QVariantMap{{"type", "ORIS"}}, event.value("importId")});
		event_lst.insert(event_lst.count(), QVariantList{"Name", event.value("name")});
		event_lst.insert(event_lst.count(), QVariantList{"StartTime",
				   QVariantList{"Date", start00.date().toString(Qt::ISODate)},
				   QVariantList{"Time", start00.time().toString(Qt::ISODate)}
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
		result_list.insert(result_list.count(), event_lst);
	}
	for(int i=0; i<tt_classes.rowCount(); i++) {

		QVariantList class_result{"ClassResult"};
		const qf::core::utils::TreeTableRow tt_classes_row = tt_classes.row(i);
		QF_TIME_SCOPE("exporting class: " + tt_classes_row.value(QStringLiteral("className")).toString());
		append_list(class_result,
			QVariantList{"Class",
				QVariantList{"Id", tt_classes_row.value(QStringLiteral("classId"))},
				QVariantList{"Name", tt_classes_row.value(QStringLiteral("className")) },
			}
		);
		const QVariantList class_info = class_result;
		qf::core::utils::TreeTable tt_teams = tt_classes_row.table();
		for(int j=0; j<tt_teams.rowCount(); j++) {
			QVariantList team_result{"TeamResult"};
			const qf::core::utils::TreeTableRow tt_teams_row = tt_teams.row(j);
			QF_TIME_SCOPE("exporting team: " + tt_teams_row.value(QStringLiteral("name")).toString());
			append_list(team_result,
				QVariantList{"EntryId", tt_teams_row.value(QStringLiteral("id")) }
			);
			append_list(team_result,
				QVariantList{"Name", tt_teams_row.value(QStringLiteral("name")) }
			);

			QString orgName = tt_teams_row.value(QStringLiteral("orgName")).toString();
			if (!orgName.isEmpty()) {
				if (is_iof_race) {
					append_list(team_result,
						QVariantList{"Organisation",
							QVariantList{"Id", QVariantMap{{"type", "IOF"}},tt_teams_row.value(QStringLiteral("orgId"))},
							QVariantList{"Name", tt_teams_row.value(QStringLiteral("orgName"))},
							// relay doesn't have country - Eventor national races use club as country
							QVariantList{"Country", QVariantMap{{"code", tt_teams_row.value(QStringLiteral("orgShortName"))}},tt_teams_row.value(QStringLiteral("orgName"))},
						}
					);
				}
				else {
					append_list(team_result,
						QVariantList{"Organisation",
							QVariantList{"Name", tt_teams_row.value(QStringLiteral("orgName"))},
							QVariantList{"ShortName", tt_teams_row.value(QStringLiteral("orgShortName"))},
						}
					);
				}
			}
			int relay_number = tt_teams_row.value(QStringLiteral("relayNumber")).toInt();
			append_list(team_result,
				QVariantList{"BibNumber", relay_number }
			);

			qf::core::utils::TreeTable tt_legs = tt_teams_row.table();
			int prev_leg_ftime = 0;
			for (int k = 0; k < tt_legs.rowCount(); ++k) {
				int leg = k + 1;
				QF_TIME_SCOPE("exporting leg: " + QString::number(leg));
				const qf::core::utils::TreeTableRow tt_leg_row = tt_legs.row(k);
				if (tt_leg_row.value("runId").toInt() == 0) {
					// empty TeamMemberResult if leg does not exists - defined in IOF XML v3
					// https://github.com/international-orienteering-federation/datastandard-v3/blob/24eb108e4c6b5e2904e5f8f0e49142e45e2c5230/IOF.xsd#L2580
					qfDebug() << "Empty LEG for : Leg " << k+1 << ", Bib " << QString::number(relay_number) + '.' + QString::number(k+1);
					QVariantList member_result{"TeamMemberResult"};
					QVariantList person_result{"Result"};
					append_list(person_result, QVariantList{"Leg", k+1 } );
					append_list(person_result, QVariantList{"BibNumber", QString::number(relay_number) + '.' + QString::number(k+1)});
					quickevent::core::RunStatus dns;
					dns.setDidNotStart(true);
					append_list(person_result, QVariantList{"Status", dns.toXmlExportString()});
					QVariantList overall_result{"OverallResult"};
					{
						quickevent::core::RunStatus dnf;
						dnf.setDidNotFinish(true);
						append_list(overall_result, QVariantList{"Status", dnf.toXmlExportString()});
					}
					append_list(person_result, overall_result);
					append_list(member_result, person_result);
					append_list(team_result, member_result);
					prev_leg_ftime = 0;
					continue;
				}
				// Active - runner is on course, Inactive - runner is waiting for start or handover
				const LegStatus leg_status = legStatusFromString(tt_leg_row.value(QStringLiteral("status")).toString());
				const LegStatus overall_status = legStatusFromString(tt_leg_row.value(QStringLiteral("sstatus")).toString());
				const bool is_inactive = leg_status == LegStatus::Inactive;
				const bool is_dns = leg_status == LegStatus::DidNotStart;
				const bool is_ok = leg_status == LegStatus::OK;
				QVariantList member_result{"TeamMemberResult"};
				QVariantList person{"Person"};
				if (!is_iof_race) {
					append_list(person, QVariantList{"Id", QVariantMap{{"type", "CZE"}}, tt_leg_row.value(QStringLiteral("registration"))});
				}
				append_list(person, QVariantList{"Id", QVariantMap{{"type", "QuickEvent"}}, tt_leg_row.value(QStringLiteral("runId"))});
				auto iof_id = tt_leg_row.value(QStringLiteral("iofId"));
				auto family = tt_leg_row.value(QStringLiteral("lastName"));
				auto given = tt_leg_row.value(QStringLiteral("firstName"));
				if (!iof_id.isNull() && !iof_id.toString().isEmpty() && iof_id.toInt() > 0) {
					append_list(person, QVariantList{"Id", QVariantMap{{"type", "IOF"}}, iof_id});
				}
				else if (is_iof_race) {
					qfWarning() << "Missing IOF ID for runner :" << family << given;
				}
				append_list(person, QVariantList{"Name", QVariantList{"Family", family}, QVariantList{"Given", given}});
				append_list(member_result, person);

				QString club_name = tt_leg_row.value(QStringLiteral("orgName")).toString();
				QString club_abbr = tt_leg_row.value(QStringLiteral("orgShortName")).toString();
				if (is_iof_race && !club_name.isEmpty()){
					append_list(member_result, QVariantList{"Organisation",
							QVariantList{"Id", QVariantMap{{"type", "IOF"}},tt_leg_row.value(QStringLiteral("orgId"))},
							QVariantList{"Name", club_name},
						}
					);
				}
				else if (!club_name.isEmpty() && !club_abbr.isEmpty()) {
					append_list(member_result, QVariantList{"Organisation",
							QVariantList{"Name", club_name},
							QVariantList{"ShortName", club_abbr},
						}
					);
				}
				else {
					append_list(member_result, QVariantList{"Organisation",
							QVariantList{"Name", club_name},
							QVariantList{"ShortName", tt_leg_row.value(QStringLiteral("registration")).toString().left(3)}
						}
					);
				}

				QVariantList person_result{"Result"};
				append_list(person_result, QVariantList{"Leg", k+1 } );
				append_list(person_result, QVariantList{"BibNumber", QString::number(relay_number) + '.' + QString::number(k+1)});
				int run_id = tt_leg_row.value(QStringLiteral("runId")).toInt();
				int stime = 0, ftime = 0, time_msec = 0, si_id = 0;
				bool is_stime_null = true;
				if(run_id > 0) {
					qfs::QueryBuilder qb;
					qb.select2("runs", "startTimeMs, finishTimeMs, timeMs, siId")
							.from("runs").where("id=" + QString::number(run_id));
					qfs::Query q;
					q.execThrow(qb.toString());
					if(q.next()) {
						is_stime_null = q.value(0).isNull();
						stime = q.value(0).toInt();
						ftime = q.value(1).toInt();
						time_msec = q.value(2).toInt();
						si_id = q.value(3).toInt();
					}
					else {
						qfWarning() << "Cannot load run for id:" << run_id;
					}
				}

				// not read out runner can be still on course even with not OK status (NotCompeting, Disqualified, ...)
				const bool is_finished = time_msec > 0 && leg_status != LegStatus::DidNotFinish;
				// start time of leg > 1 is set on card readout, until then take handover time from previous leg
				bool has_stime = true;
				if (is_stime_null && leg > 1) {
					stime = prev_leg_ftime;
					has_stime = prev_leg_ftime > 0;
				}
				prev_leg_ftime = ftime;
				if (has_stime && !is_inactive && !is_dns)
					append_list(person_result, QVariantList{"StartTime", datetime_to_string(quantize_datetime(start00.addMSecs(stime)))});
				if (is_finished) {
					append_list(person_result, QVariantList{"FinishTime", datetime_to_string(quantize_datetime(start00.addMSecs(ftime)))});
					append_list(person_result, QVariantList{"Time", static_cast<double>(quantize_time(time_msec)) / 1000});
				}
				if (is_ok) {
					// Position should only be present when the Status element is set to OK
					append_list(person_result, QVariantList{"TimeBehind", QVariantMap{{"type", "Leg"}}, static_cast<double>(quantize_time(tt_leg_row.value(QStringLiteral("loss")).toInt())) / 1000});
					append_list(person_result, QVariantList{"Position", QVariantMap{{"type", "Leg"}}, tt_leg_row.value(QStringLiteral("pos"))});
				}
				// MISSING position course append_list(person_result, QVariantList{"Position", QVariantMap{{"type", "course"}}, tt_laps_row.value(QStringLiteral("pos"))});
				append_list(person_result, QVariantList{"Status", legStatusToString(leg_status)});
				QVariantList overall_result{"OverallResult"};
				{
					if (overall_status == LegStatus::OK) {
						append_list(overall_result, QVariantList{"Time", static_cast<double>(quantize_time(tt_leg_row.value(QStringLiteral("stime")).toInt())) / 1000});
						append_list(overall_result, QVariantList{"TimeBehind", static_cast<double>(quantize_time(tt_leg_row.value(QStringLiteral("lossOverall")).toInt())) / 1000});
						append_list(overall_result, QVariantList{"Position", tt_leg_row.value(QStringLiteral("spos"))});
					}
					append_list(overall_result, QVariantList{"Status", legStatusToString(overall_status)});
				}
				append_list(person_result, overall_result);
				int course_id = getPlugin<RunsPlugin>()->courseForRelay(relay_number, leg);
				{
					QF_TIME_SCOPE("exporting course: " + QString::number(course_id));
					QVariantList course{"Course"};
					append_list(course, QVariantList{"Id", course_id});
					{
						qfs::QueryBuilder qb;
						qb.select2("courses", "name, length, climb")
								.from("courses").where("id=" + QString::number(course_id));
						qfs::Query q;
						q.execThrow(qb.toString());
						if(q.next()) {
							append_list(course, QVariantList{"Name", q.value(0)});
							if (!q.value(1).toString().isEmpty())
								append_list(course, QVariantList{"Length", q.value(1)});
							if (!q.value(2).toString().isEmpty())
								append_list(course, QVariantList{"Climb", q.value(2)});
						}
						else {
							qfWarning() << "Cannot load course for id:" << course_id;
						}
					}
					append_list(person_result, course);
				}
				if (is_finished || leg_status == LegStatus::DidNotFinish) {
					// no split times for runners who did not start or finish yet
					QF_TIME_SCOPE("exporting laps");
					qf::core::sql::QueryBuilder qb;
					qb.select2("runlaps", "position, stpTimeMs")
							.from("runlaps").where("runId=" + QString::number(run_id))
							.where("code >= " + QString::number(quickevent::core::CodeDef::PUNCH_CODE_MIN))
							.where("code <= " + QString::number(quickevent::core::CodeDef::PUNCH_CODE_MAX))
							.orderBy("position") ;
					//qfInfo() << qb.toString();
					auto q = qf::core::sql::Query::fromExec(qb.toString());
					quickevent::core::CourseDef csd = getPlugin<RunsPlugin>()->courseForCourseId(course_id);
					QVariantList codes = csd.codes();
					int sql_pos = -1;
					for (int ix = 0; ix < codes.count(); ++ix) {
						quickevent::core::CodeDef cd(codes[ix].toMap());
						int pos = ix + 1;
						if(sql_pos < 0) {
							if(q.next()) {
								sql_pos = q.value(0).toInt();
							}
						}
						int time = 0;
						if(pos == sql_pos) {
							sql_pos = -1;
							time = q.value(1).toInt();
						}
						QVariantList split{QStringLiteral("SplitTime")};
						append_list(split, QVariantList{"ControlCode", cd.code()});
						if(time == 0)
							split.insert(1, QVariantMap{ {QStringLiteral("status"), QStringLiteral("Missing")} });
						else
							append_list(split, QVariantList{"Time", static_cast<double>(quantize_time(time)) / 1000});
						append_list(person_result, split);
					}
				}
				if (si_id > 0) {
					append_list(person_result, QVariantList{"ControlCard", si_id});
				}
				append_list(member_result, person_result);
				append_list(team_result, member_result);
			}
			if (delta && !delta->isChanged(tt_teams_row.value(QStringLiteral("id")).toInt(), class_info, team_result)) {
				continue;
			}
			append_list(class_result, team_result);
		}
		if (is_delta && class_result.count() == class_info.count()) {
			continue; // no changes in class
		}
		has_changes = true;
		append_list(result_list, class_result);
	}
	if (is_delta && !has_changes) {
		return QString();
	}
	qf::core::utils::HtmlUtils::FromXmlListOptions opts;
	opts.setDocumentTitle(tr("Relays IOF-XML 3.0 results"));
	return qf::core::utils::HtmlUtils::fromXmlList(result_list, opts);
}

QString RelaysPlugin::startListIofXml30()
{
	QDateTime start00 = getPlugin<EventPlugin>()->stageStartDateTime(1);
	qfDebug() << "creating table";
	const auto &event_config = getPlugin<EventPlugin>()->eventConfig();
	bool is_iof_race = event_config.iofRace;
	qf::core::utils::TreeTable tt_classes = startListByClassesTableData(QString(), false);
	QVariantList start_list{
		"StartList",
		QVariantMap{
			{"xmlns", "http://www.orienteering.org/datastandard/3.0"},
			// IOF XSD requires Extensions children in a non-IOF namespace
			{"xmlns:ofeed", "https://ofeed.live/xml/extensions/1"},
			{"iofVersion", "3.0"},
			{"creator", QStringLiteral("QuickEvent %1").arg(QCoreApplication::applicationVersion())},
			{"createTime", datetime_to_string(QDateTime::currentDateTime())},
		}
	};
	{
		QVariantList event_lst{"Event"};
		QVariantMap event = tt_classes.value("event").toMap();
		if (!is_iof_race)
			event_lst.insert(event_lst.count(), QVariantList{"Id", QVariantMap{{"type", "ORIS"}}, event.value("importId")});
		event_lst.insert(event_lst.count(), QVariantList{"Name", event.value("name")});
		event_lst.insert(event_lst.count(), QVariantList{"StartTime",
				   QVariantList{"Date", start00.date().toString(Qt::ISODate)},
				   QVariantList{"Time", start00.time().toString(Qt::ISODate)}
		});
		event_lst.insert(event_lst.count(),
			QVariantList{"Official",
				QVariantMap{{"type", "director"}},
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
				QVariantMap{{"type", "mainReferee"}},
				QVariantList{"Person",
					QVariantList{"Name",
						QVariantList{"Family", event.value("mainReferee").toString().section(' ', 1, 1)},
						QVariantList{"Given", event.value("mainReferee").toString().section(' ', 0, 0)},
					}
				},
			}
		);
		start_list.insert(start_list.count(), event_lst);
	}
	// max number of teams per class is given by the range of assigned relay start numbers
	QMap<int, int> class_capacity;
	{
		qfs::Query q;
		q.execThrow("SELECT classId, relayStartNumber FROM classdefs"
					" WHERE stageId=1 AND relayStartNumber > 0 ORDER BY relayStartNumber");
		int prev_class_id = 0;
		int prev_start_number = 0;
		while(q.next()) {
			int start_number = q.value(1).toInt();
			if(prev_class_id > 0 && start_number > prev_start_number)
				class_capacity[prev_class_id] = start_number - prev_start_number;
			prev_class_id = q.value(0).toInt();
			prev_start_number = start_number;
		}
		// the last class has no upper bound, falls back to the number of teams
	}
	QMap<int, QString> class_start_mode;
	{
		qfs::Query q;
		q.execThrow("SELECT classId, startMode FROM classdefs WHERE stageId=1 AND startMode IS NOT NULL");
		while(q.next()) {
			class_start_mode[q.value(0).toInt()] = q.value(1).toString();
		}
	}
	for(int i=0; i<tt_classes.rowCount(); i++) {
		QVariantList class_start{"ClassStart"};
		const qf::core::utils::TreeTableRow tt_classes_row = tt_classes.row(i);
		QF_TIME_SCOPE("exporting class: " + tt_classes_row.value(QStringLiteral("classes.name")).toString());
		qf::core::utils::TreeTable tt_teams = tt_classes_row.table();
		int max_competitors = class_capacity.value(tt_classes_row.value(QStringLiteral("classes.id")).toInt(), tt_teams.rowCount());
		// MassStart is the relays default when start mode is not set
		using quickevent::core::ClassDef;
		QString start_mode = class_start_mode.value(tt_classes_row.value(QStringLiteral("classes.id")).toInt(), ClassDef::startModeToString(ClassDef::StartMode::MassStart));
		append_list(class_start,
			QVariantList{"Class",
				(max_competitors > 0) ? QVariantMap{{"maxNumberOfCompetitors", max_competitors}} : QVariantMap{},
				QVariantList{"Id", tt_classes_row.value(QStringLiteral("classes.id"))},
				QVariantList{"Name", tt_classes_row.value(QStringLiteral("classes.name")) },
				QVariantList{"Extensions", QVariantList{"ofeed:StartMode", start_mode}},
			}
		);
		for(int j=0; j<tt_teams.rowCount(); j++) {
			QVariantList team_start{"TeamStart"};
			const qf::core::utils::TreeTableRow tt_teams_row = tt_teams.row(j);
			QF_TIME_SCOPE("exporting team: " + tt_teams_row.value(QStringLiteral("relayName")).toString());
			append_list(team_start,
				QVariantList{"EntryId", tt_teams_row.value(QStringLiteral("id")) }
			);
			append_list(team_start,
				QVariantList{"Name", tt_teams_row.value(QStringLiteral("relayName")) }
			);

			append_list(team_start,
				QVariantList{"Organisation",
					QVariantList{"Name", tt_teams_row.value(QStringLiteral("clubs.name"))},
					QVariantList{"ShortName", tt_teams_row.value(QStringLiteral("abbr"))},
				}
			);

			int relay_number = tt_teams_row.value(QStringLiteral("relays.number")).toInt();
			append_list(team_start,
				QVariantList{"BibNumber", relay_number }
			);

			qf::core::utils::TreeTable tt_legs = tt_teams_row.table();
			for (int k = 0; k < tt_legs.rowCount(); ++k) {
				int leg = k + 1;
				QF_TIME_SCOPE("exporting leg: " + QString::number(leg));
				const qf::core::utils::TreeTableRow tt_leg_row = tt_legs.row(k);
				QVariantList member_start{"TeamMemberStart"};
				QVariantList person{"Person"};
				if (!is_iof_race)
					append_list(person, QVariantList{"Id", QVariantMap{{"type", "CZE"}}, tt_leg_row.value(QStringLiteral("registration"))});
				append_list(person, QVariantList{"Id", QVariantMap{{"type", "QuickEvent"}}, tt_leg_row.value(QStringLiteral("runs.id"))});
				auto iof_id = tt_leg_row.value(QStringLiteral("iofId"));
				auto family = tt_leg_row.value(QStringLiteral("lastName"));
				auto given = tt_leg_row.value(QStringLiteral("firstName"));
				if (!iof_id.isNull() && !iof_id.toString().isEmpty() && iof_id.toInt() > 0) {
					append_list(person, QVariantList{"Id", QVariantMap{{"type", "IOF"}}, iof_id});
				}
				else if (is_iof_race) {
					qfWarning() << "Missing IOF ID for runner :" << family << given;
				}
				append_list(person, QVariantList{"Name", QVariantList{"Family", family}, QVariantList{"Given", given}});
				append_list(member_start, person);

				QVariantList start{"Start"};
				append_list(start, QVariantList{"Leg", k+1 } );
				append_list(start, QVariantList{"BibNumber", QString::number(relay_number) + '.' + QString::number(k+1)});
				QVariant leg_start_time_var = tt_leg_row.value(QStringLiteral("runs.startTimeMs"));
				if (!leg_start_time_var.isNull())
					append_list(start, QVariantList{"StartTime", datetime_to_string(start00.addMSecs(leg_start_time_var.toInt()))});
				int course_id = getPlugin<RunsPlugin>()->courseForRelay(relay_number, leg);
				{
					QF_TIME_SCOPE("exporting course: " + QString::number(course_id));
					QVariantList course{"Course"};
					append_list(course, QVariantList{"Id", course_id});
					{
						qfs::QueryBuilder qb;
						qb.select2("courses", "name, length, climb")
								.from("courses").where("id=" + QString::number(course_id));
						qfs::Query q;
						q.execThrow(qb.toString());
						if(q.next()) {
							append_list(course, QVariantList{"Name", q.value(0)});
							append_list(course, QVariantList{"Length", q.value(1)});
							append_list(course, QVariantList{"Climb", q.value(2)});
						}
						else {
							qfWarning() << "Cannot load course for id:" << course_id;
						}
					}
					append_list(start, course);
				}

				int si_id = tt_leg_row.value(QStringLiteral("runs.siId")).toInt();
				if (si_id > 0) {
					append_list(start, QVariantList{"ControlCard", si_id});
				}
				append_list(member_start, start);
				append_list(team_start, member_start);
			}
			append_list(class_start, team_start);
		}
		append_list(start_list, class_start);
	}
	qf::core::utils::HtmlUtils::FromXmlListOptions opts;
	opts.setDocumentTitle(tr("Relays IOF-XML 3.0 startlist"));
	return qf::core::utils::HtmlUtils::fromXmlList(start_list, opts);
}

}
