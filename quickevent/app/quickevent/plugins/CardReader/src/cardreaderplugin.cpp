#include "cardreaderplugin.h"
#include "shortcuts.h"
#include "cardcheckerclassiccpp.h"
#include "cardcheckerfreeordercpp.h"
#include "cardreaderwidget.h"
#include "cardreadersettingspage.h"
#include "cardreadersettings.h"
#include "services/racomclient.h"
#include "services/qropunch.h"
#include "services/roc/rocclient.h"
#include "services/silte/siltemodemservice.h"

#include "../../Core/src/coreplugin.h"
#include "../../Core/src/widgets/settingsdialog.h"

#include <plugins/Event/src/eventplugin.h>
#include <plugins/Runs/src/runsplugin.h>

#include <quickevent/core/og/timems.h>
#include <quickevent/core/codedef.h>
#include <quickevent/core/si/punchrecord.h>
#include <quickevent/core/si/checkedcard.h>
#include <quickevent/core/si/readcard.h>

#include <siut/sicard.h>

#include <qf/gui/framework/mainwindow.h>

#include <qf/gui/framework/application.h>
#include <qf/core/log.h>
#include <qf/core/assert.h>
#include <qf/core/exception.h>
#include <qf/core/sql/query.h>
#include <qf/core/sql/qxsql.h>
#include <qf/core/sql/connection.h>
#include <qf/core/sql/transaction.h>

#include <QMetaObject>
#include <QSqlRecord>

//#define QF_TIMESCOPE_ENABLED
#include <qf/core/utils/timescope.h>

namespace qff = qf::gui::framework;
using ::PartWidget;
using qff::getPlugin;
using Event::EventPlugin;
using Runs::RunsPlugin;

namespace CardReader {

CardReaderPlugin::CardReaderPlugin(QObject *parent)
	: Super("CardReader", parent)
{
	connect(this, &CardReaderPlugin::installed, this, &CardReaderPlugin::onInstalled);
}

//QString CardReaderPlugin::settingsPrefix()
//{
//	static const QString s = CardReaderPlugin::SETTINGS_PREFIX;
//	return s;
//}

void CardReaderPlugin::onInstalled()
{
	m_cardCheckers << new CardCheckerClassicCpp(this);
	m_cardCheckers << new CardCheckerFreeOrderCpp(this);

	qff::initPluginWidget<CardReaderWidget, PartWidget>(tr("Card reader"), featureId(), Shortcuts::ModuleCardReader);

	auto *racom_client = new services::RacomClient(this);
	Event::services::Service::addService(racom_client);
	auto *qr_o_punch = new services::QrOPunch(this);
	Event::services::Service::addService(qr_o_punch);
	auto *roc_client = new services::RocClient(this);
	Event::services::Service::addService(roc_client);
	auto *si_lte_modem = new services::SiLteModemService(this);
	Event::services::Service::addService(si_lte_modem);

	auto core_plugin = getPlugin<Core::CorePlugin>();
	core_plugin->settingsDialog()->addPage(new CardReaderSettingsPage());
}

CardChecker *CardReaderPlugin::currentCardChecker()
{
	CardReaderSettings settings;
	for (int i = 0; i < m_cardCheckers.count(); ++i) {
		if(m_cardCheckers[i]->nameId() == settings.cardCheckType())
			return m_cardCheckers[i];
	}
	QF_ASSERT(false, QString("No card checker for name '%1' installed").arg(settings.cardCheckType()), return nullptr);
	return nullptr;
}

int CardReaderPlugin::currentStageId()
{
	return getPlugin<EventPlugin>()->currentStageId();
}

int CardReaderPlugin::cardIdToSiId(int card_id)
{
	qf::core::sql::Query q = qf::core::sql::Query::fromExec("SELECT siId FROM cards WHERE id=" QF_IARG(card_id) , qf::core::Exception::Throw);
	if(q.next())
		return q.value(0).toInt();
	return 0;
}

int CardReaderPlugin::findRunId(int si_id, int si_finish_time, QString *err_msg)
{
	int run_id = 0;
	int prev_run_id = 0;
	if(err_msg)
		*err_msg = QString();
	int si_finish_time_msec = getPlugin<EventPlugin>()->msecToStageStartAM(si_finish_time);
	qf::core::sql::Query q;
	bool is_relays = getPlugin<EventPlugin>()->eventConfig().isRelays();
	if(is_relays) {
		q.exec("SELECT id, leg, startTimeMs, finishTimeMs FROM runs WHERE siId=" QF_IARG(si_id)
			" AND isRunning"
			" ORDER BY leg DESC"
			, qf::core::Exception::Throw);
	}
	else {
		int stage_no = currentStageId();
		q.exec("SELECT id, startTimeMs, finishTimeMs FROM runs WHERE stageId=" QF_IARG(stage_no)
			" AND siId=" QF_IARG(si_id)
			" AND isRunning"
			//" ORDER BY finishTimeMs"
			, qf::core::Exception::Throw);

	}
	while(q.next()) {
		run_id = q.value("id").toInt();
		int run_start = q.value("startTimeMs").toInt();
		int run_finish = q.value("finishTimeMs").toInt();
		if(si_finish_time == siut::SICard::INVALID_SI_TIME) {
			/// No finnishTime given, cannot guess between runners with duplicate SI Card
			return run_id;
		}
		if(run_start > si_finish_time_msec) {
			/// start in future, this run cannot have this siid
			qfInfo() << tr("skipping assign of SI: %1 to run_id: %2; start in future, this run cannot have this siid").arg(si_id).arg(run_id);
			continue;
		}
		if(run_finish == si_finish_time_msec) {
			/// reading the same Si card with no data change
			qfInfo() << tr("Multiple reads of SI: %1").arg(si_id);
		}
		if(run_finish > 0 && run_finish != si_finish_time_msec) {
			/// finnish time is different, manual assign required
			if(err_msg)
				*err_msg = tr("Multiple reads of SI: %1 with different finish time, manual assign required").arg(si_id);
			return 0;
		}
		if(prev_run_id != 0) {
			/// second possible run, give it up
			if(err_msg)
				*err_msg = tr("More competitors with SI: %1, run1 id: %2, run2 id: %3").arg(si_id).arg(prev_run_id).arg(run_id);
			return 0;
		}
		prev_run_id = run_id;
	}
	if(run_id == 0 && err_msg) {
		*err_msg = tr("Cannot find competitor with SI: %1").arg(si_id);
	}
	return run_id;
}

int CardReaderPlugin::findRunIdForPunch(int si_id)
{
	qf::core::sql::Query q;
	q.exec("SELECT id FROM runs WHERE stageId=" QF_IARG(currentStageId())
		" AND siId=" QF_IARG(si_id)
		" AND isRunning"
		" AND COALESCE(finishTimeMs, 0) <= 0"
		" AND NOT EXISTS (SELECT 1 FROM cards WHERE cards.runId=runs.id)"
		, qf::core::Exception::Throw);
	int run_id = 0;
	int run_count = 0;
	while (q.next()) {
		run_id = q.value(0).toInt();
		++run_count;
	}
	if (run_count != 1) {
		qfWarning() << "Live punch of SI:" << si_id << "is not assigned, it has" << run_count << "runs without a card read out";
		return 0;
	}
	return run_id;
}

bool CardReaderPlugin::isCardLent(int si_id, int si_finish_time, int run_id)
{
	bool card_lent = false;
	bool card_returned = false;
	if(run_id == 0)
		run_id = findRunId(si_id, si_finish_time);
	qf::core::sql::Query q;
	if(run_id > 0) {
		q.exec("SELECT cardLent, cardReturned FROM runs WHERE id=" QF_IARG(run_id) );
		if(q.next()) {
			card_lent = q.value(0).toBool();
			card_returned = q.value(1).toBool();
		}
	}
	if(!card_lent && !card_returned) {
		q.exec("SELECT siId FROM lentcards WHERE NOT ignored AND siid=" QF_IARG(si_id) );
		if(q.next())
			card_lent = true;
	}
	return (card_lent && !card_returned);
}

quickevent::core::si::ReadCard CardReaderPlugin::readCard(int card_id)
{
	qfLogFuncFrame() << "card id:" << card_id;
	qf::core::sql::Query q;
	if(q.exec("SELECT * FROM cards WHERE id=" QF_IARG(card_id))) {
		if(q.next()) {
			quickevent::core::si::ReadCard rc(q.record());
			return rc;
		}
	}
	qfWarning() << "Cannot find card record for id:" << card_id;
	return quickevent::core::si::ReadCard();
}

std::pair<quickevent::core::si::ReadCard, quickevent::core::si::CheckedCard> CardReaderPlugin::checkCard(int card_id, int run_id)
{
	qfLogFuncFrame() << "run id:" << run_id << "card id:" << card_id;
	QF_TIME_SCOPE("checkCard()");
	quickevent::core::si::ReadCard rc = readCard(card_id);
	if(!rc.isEmpty()) {
		if(run_id > 0) {
			rc.setRunId(run_id);
		}
		auto cc = checkCard(rc);
		return std::make_pair(std::move(rc), std::move(cc));
	}
	return {};
}

quickevent::core::si::CheckedCard CardReaderPlugin::checkCard(const quickevent::core::si::ReadCard &read_card)
{
	qfLogFuncFrame() << "run id:" << read_card.runId();
	QF_TIME_SCOPE("checkCard()");
	quickevent::core::si::CheckedCard cc;
	CardReader::CardChecker *chk = currentCardChecker();
	QF_ASSERT(chk != nullptr, "CardChecker is NULL", return quickevent::core::si::CheckedCard());
	auto *cpp_chk = qobject_cast<CardReader::CardCheckerCpp*>(chk);
	QF_ASSERT(cpp_chk != nullptr, "Only C++ CardChecker is supported", return quickevent::core::si::CheckedCard());
	cc = cpp_chk->checkCard(read_card);
	cc.setRunId(read_card.runId());
	cc.setCardNumber(read_card.cardNumber());
	qfDebug() << cc.toString();
	return cc;
}

void CardReaderPlugin::showCards(const QString &filter)
{
	qff::MainWindow::frameWork()->setActivePart(featureId());
	emit showCardsRequest(filter);
}

siut::SIPunch CardReaderPlugin::resolveSIPunch(const siut::SIPunch &si_punch, int stage_id)
{
	using StationType = siut::SIPunch::StationType;
	const auto &station_codes = getPlugin<EventPlugin>()->stageConfig(stage_id).stationCodes;
	siut::SIPunch punch = si_punch;
	if (punch.stationType == StationType::Unknown || punch.stationType == StationType::Control) {
		// SI radio punch does not tell the station mode, start, finish and check stations are configured by code for each stage,
		// station in control mode can be used as radio start or finish as well
		if (auto t = station_codes.stationType(punch.code); t != StationType::Unknown) {
			punch.stationType = t;
		}
	}
	switch (punch.stationType) {
	case StationType::Unknown:
	case StationType::Control:
		punch.code = station_codes.resolveAltCode(punch.code);
		break;
	case StationType::Start:
		punch.code = quickevent::core::CodeDef::startNumberToCode(1);
		break;
	case StationType::Finish:
		// same code as finish written on card readout, both are merged by the punch duplicity check
		punch.code = quickevent::core::CodeDef::FINISH_PUNCH_CODE;
		break;
	case StationType::Check:
	case StationType::Clear:
		// not saved as punches
		punch.code = 0;
		break;
	}
	return punch;
}

void CardReaderPlugin::moveServiceStationCode(const QString &service_name, int code, bool is_finish)
{
	using StationType = siut::SIPunch::StationType;
	if (code <= 0) {
		return;
	}
	auto *event_plugin = getPlugin<EventPlugin>();
	for (int stage_id = 1; stage_id <= event_plugin->stageCount(); ++stage_id) {
		auto stage_config = event_plugin->stageConfig(stage_id);
		auto &station_codes = stage_config.stationCodes;
		if (const auto type = station_codes.stationType(code); type != StationType::Unknown) {
			if (type != (is_finish? StationType::Finish: StationType::Start)) {
				qfWarning() << service_name << "station code" << code << "has another station type in stage" << stage_id << ", it is not changed";
			}
			continue;
		}
		Event::StationCodes::setListed(is_finish? station_codes.finish: station_codes.start, code, true);
		event_plugin->appDbConfig().setStageConfig(stage_id, stage_config);
		qfInfo() << service_name << (is_finish? "finish": "start") << "station code" << code << "moved to station codes of stage" << stage_id;
	}
}

int CardReaderPlugin::processSIPunch(const siut::SIPunch &si_punch)
{
	using StationType = siut::SIPunch::StationType;
	if (si_punch.code == 0 && (si_punch.stationType == StationType::Unknown || si_punch.stationType == StationType::Control)) {
		// code is not used for punches of start, finish, check and clear station type only
		qfWarning() << "Invalid punch received, SI:" << si_punch.cardNumber;
		return 0;
	}
	const siut::SIPunch rec = resolveSIPunch(si_punch, currentStageId());
	if (rec.stationType == StationType::Check) {
		// check station punch is not a control punch, it sets the run check time
		processCheckPunch(rec);
		return 0;
	}
	if (rec.stationType == StationType::Clear) {
		return 0;
	}
	quickevent::core::si::PunchRecord punch(rec.toVariantMap());
	punch.setsiid(rec.cardNumber);
	if (CardReaderSettings().readerModeEnum() == CardReaderSettings::ReaderMode::Readout) {
		if (int run_id = findRunIdForPunch(rec.cardNumber); run_id > 0) {
			punch.setrunid(run_id);
		}
	}
	int punch_id = savePunchRecordToSql(punch);
	if (punch_id > 0) {
		punch.setid(punch_id);
		getPlugin<EventPlugin>()->emitDbEvent(Event::EventPlugin::DBEVENT_PUNCH_RECEIVED, punch, true);
	}
	return punch_id;
}

int CardReaderPlugin::processCheckPunch(const siut::SIPunch &punch)
{
	const int run_id = findRunIdForPunch(punch.cardNumber);
	if (run_id == 0) {
		return 0;
	}
	qf::core::sql::Query q;
	q.exec("SELECT checkTimeMs FROM runs WHERE id=" QF_IARG(run_id), qf::core::Exception::Throw);
	if (q.next() && q.value(0).toInt() != 0) {
		// check time from the card readout or an earlier check punch
		return 0;
	}
	const int check_time_ms = getPlugin<EventPlugin>()->msecToStageStartAM(punch.time, punch.msec);
	try {
		auto *app = qf::gui::framework::Application::instance();
		app->qxSql()->updateRecord("runs", run_id, {{"checkTimeMs", check_time_ms}}, this);
		qfInfo() << "Check punch, SI:" << punch.cardNumber << "run ID:" << run_id << "check time:" << check_time_ms << "msec";
		return run_id;
	}
	catch (const std::exception &e) {
		qfError() << "Check punch, SI:" << punch.cardNumber << "cannot update run ID:" << run_id << e.what();
	}
	return 0;
}

int CardReaderPlugin::processSICard(const siut::SICard &card, const QString &reader_message)
{
	if(card.cardNumber == 0) {
		qfWarning() << "SIID == 0 was read!";
		return 0;
	}
	qfDebug() << card.toString();
	qfInfo() << "card:" << card.cardNumber;

	if(CardReaderSettings().readerModeEnum() == CardReaderSettings::ReaderMode::EditOnPunch) {
		getPlugin<RunsPlugin>()->editCompetitorOnPunch(card.cardNumber);
		return 0;
	}

	QString err_msg;
	int run_id = findRunId(card.cardNumber, card.finishTime, &err_msg);

	if(run_id == 0) {
		emit operatorAlertRequest(OperatorAlert::WakeUp);
		qfError() << err_msg;
	}
	else {
		bool card_lent = isCardLent(card.cardNumber, card.finishTime, run_id);
		if(card_lent)
			emit operatorAlertRequest(OperatorAlert::Notify);
	}
	quickevent::core::si::ReadCard read_card(card.toVariantMap());
	read_card.setRunId(run_id);
	auto data = read_card.data();
	if (!reader_message.isEmpty()) {
		err_msg = err_msg.isEmpty()? reader_message
									: reader_message + QStringLiteral("; ") + err_msg;
		data["generatedTestDataNote"] = reader_message;
	}
	if (card.batteryStatus.has_value())
		data["batteryStatus"] = card.batteryStatus->toVariantMap();
	if (card.startReserveTime.has_value())
		data["startReserveTime"] = *card.startReserveTime;
	if (card.finishReserveTime.has_value())
		data["finishReserveTime"] = *card.finishReserveTime;
	if (card.clearTime.has_value()) {
		data["clearTime"] = *card.clearTime;
	}
	read_card.setData(data);
	read_card.setRunIdAssignError(err_msg);
	try {
		qf::core::sql::Transaction transaction;
		int card_id = processReadCard(read_card);
		transaction.commit();
		return card_id;
	}
	catch (qf::core::Exception &e) {
		qfError() << "Process card:" << card.cardNumber << "error:" << e.message();
	}
	return 0;
}

int CardReaderPlugin::processReadCard(const quickevent::core::si::ReadCard &read_card)
{
	int card_id = saveCardToSql(read_card);
	if(card_id && read_card.runId()) {
		assignCardToRun(card_id, read_card.runId());
	}
	if(card_id) {
		/// receipts printer needs this
		/// emitDbEvent is using queued invocation
		getPlugin<EventPlugin>()->emitDbEvent(Event::EventPlugin::DBEVENT_CARD_READ, card_id, true);
	}
	return card_id;
}

int CardReaderPlugin::saveCardToSql(const quickevent::core::si::ReadCard &read_card)
{
	{
		// create fake punch from finish station for speaker if it doesn't exists already
		quickevent::core::si::PunchRecord punch;
		punch.setsiid(read_card.cardNumber());
		punch.setrunid(read_card.runId());
		punch.settime(read_card.finishTime());
		punch.setcode(quickevent::core::CodeDef::FINISH_PUNCH_CODE);
		int punch_id = savePunchRecordToSql(punch);
		if(punch_id > 0) {
			punch.setid(punch_id);
			getPlugin<EventPlugin>()->emitDbEvent(Event::EventPlugin::DBEVENT_PUNCH_RECEIVED, punch, true);
		}
	}
	QStringList punches;
	for(const auto &v : read_card.punches()) {
		quickevent::core::si::ReadPunch p(v.toMap());
		punches << p.toJsonArrayString();
	}
	try {
		auto *app = qf::gui::framework::Application::instance();
		QVariantMap rec {
			{"stationNumber", read_card.stationNumber()},
			{"siId", read_card.cardNumber()},
			{"checkTime", read_card.checkTime()},
			{"startTime", read_card.startTime()},
			{"finishTime", read_card.finishTime()},
			{"punches", '[' + punches.join(", ") + ']'},
			// runId is set by assignCardToRun(), after the run is updated
			// this is needed to correctly implement corrert line updates of cards tab in qxeventweb
			{"stageId", currentStageId()},
			{"readerConnectionId", qf::core::sql::Connection::defaultConnection().connectionId()},
			{"runIdAssignError", read_card.runIdAssignError()},
			{"data", qf::core::Utils::qvariantToJson(read_card.data())},
		};
		auto id = app->qxSql()->createRecord("cards", rec, this);
		return static_cast<int>(id.toInt64());
	}
	catch (const std::exception &e) {
		qfError() << "Update runs error, query:" << e.what();
		return 0;
	}
}

int CardReaderPlugin::savePunchRecordToSql(const quickevent::core::si::PunchRecord &punch_record)
{
	//qfInfo() << "PUNCH:" << punch_record.toString();
	quickevent::core::si::PunchRecord punch = punch_record;
	punch.setstageid(currentStageId());

	int time_msec = getPlugin<EventPlugin>()->msecToStageStartAM(punch_record.time(), punch_record.msec());
	punch.settimems(time_msec);
	qf::core::sql::Query q;
	int run_id = punch.runid();
	if(run_id > 0) {
		q.exec("SELECT startTimeMs FROM runs WHERE id=" QF_IARG(run_id), qf::core::Exception::Throw);
		if(q.next()) {
			QVariant v = q.value(0);
			if(!v.isNull()) {
				punch.setruntimems(time_msec - v.toInt());
			}
		}
	}

	// Check if punch isn't duplicate of existing saved punch
	// The reason is, we don't want have duplicity in punches table. Because of Speaker module, which uses this table.
	// If we don't check for duplicity on inserting in db, we need to check it on every shown in module Speaker.
	// I think it is better to resolve duplicity on write, and not on every read.
	if (q.exec("SELECT * FROM punches WHERE siId=" QF_IARG(punch.siid()) " AND code=" QF_IARG(punch.code())
			   " AND timeMs=" QF_IARG(punch.timems()) " AND stageId=" QF_IARG(punch.stageid()))) {
		if(q.next()) {
			return 0;
		}
	}
	try {
		auto *app = qf::gui::framework::Application::instance();
		QVariantMap rec {
			{"siId", punch.siid()},
			{"code", punch.code()},
			{"time", punch.time()},
			{"msec", punch.msec()},
			{"runId", punch.runid()},
			{"stageId", punch.stageid()},
			{"timeMs", punch.timems()},
			{"runTimeMs", punch.runtimems_isset()? punch.runtimems(): QVariant()},
		};
		auto id = app->qxSql()->createRecord("punches", rec, this);
		return static_cast<int>(id.toInt64());
	}
	catch (const std::exception &e) {
		qfError() << "Update runs error, query:" << e.what();
		return 0;
	}
	// q.prepare(QStringLiteral("INSERT INTO punches (siId, code, time, msec, runId, stageId, timeMs, runTimeMs)"
	// 						 " VALUES (:siId, :code, :time, :msec, :runId, :stageId, :timeMs, :runTimeMs)")
	// 						, qf::core::Exception::Throw);
	// q.bindValue(QStringLiteral(":siId"), punch.siid());
	// q.bindValue(QStringLiteral(":code"), code);
	// q.bindValue(QStringLiteral(":time"), punch.time());
	// q.bindValue(QStringLiteral(":msec"), punch.msec());
	// q.bindValue(QStringLiteral(":runId"), punch.runid());
	// q.bindValue(QStringLiteral(":stageId"), punch.stageid());
	// q.bindValue(QStringLiteral(":timeMs"), punch.timems());
	// q.bindValue(QStringLiteral(":runTimeMs"), punch.runtimems_isset()? punch.runtimems(): QVariant());
	// /// it is not possible to save punch time as date-time to be independent on start00 since it depends on start00 due to 12H time format
	// if(q.exec()) {
	// 	ret = q.lastInsertId().toInt();
	// }
	// else {
	// 	qfError() << tr("Save punch record ERROR: %1").arg(q.lastErrorText());
	// }
	// return ret;
}

void CardReaderPlugin::updateCheckedCardValuesSql(int card_id,
												  const quickevent::core::si::ReadCard &read_card,
												  const quickevent::core::si::CheckedCard &checked_card)
{
	QF_TIME_SCOPE("updateCheckedCardValuesSql()");
	int run_id = checked_card.runId();
	if(run_id <= 0)
		QF_EXCEPTION("Card doesn't contain runId information!");
	auto cc = qf::core::sql::Connection::forName();
	qf::core::sql::Query q(cc);
	{
		QF_TIME_SCOPE("DELETE FROM runlaps");
		q.exec("DELETE FROM runlaps WHERE runId=" + QString::number(run_id), qf::core::Exception::Throw);
	}
	auto punch_list = checked_card.punches();
	if(punch_list.count()) {
		QF_TIME_SCOPE("INSERT INTO runlaps, records cnt: " + QString::number(punch_list.count()));
		// all the laps are inserted by single query, query per lap is slow when SQL server is connected via slow network
		QStringList rows;
		int position = 0;
		for(const auto &v : punch_list) {
			position++;
			quickevent::core::si::CheckedPunch cp(v.toMap());
			//qfInfo() << run_id << position << cp;
			if(cp.stpTimeMs() > 0) {
				rows << QStringLiteral("(%1, %2, %3, %4, %5)")
						.arg(run_id)
						.arg(position)
						.arg(cp.code())
						.arg(cp.stpTimeMs())
						.arg(cp.lapTimeMs());
			}
		}
		if(!rows.isEmpty()) {
			q.exec(QStringLiteral("INSERT INTO runlaps (runId, position, code, stpTimeMs, lapTimeMs) VALUES ") + rows.join(QStringLiteral(", "))
				   , qf::core::Exception::Throw);
		}
	}

	try {
		auto *app = qf::gui::framework::Application::instance();
		{
			QVariantMap rec {
				{"checkTimeMs", checked_card.checkTimeMs()},
				{"finishTimeMs", checked_card.finishTimeMs_isset()? QVariant(checked_card.finishTimeMs()): QVariant()},
				{"misPunch", checked_card.isMisPunch()},
				{"badCheck", checked_card.isBadCheck()},
				{"notStart", false},
				{"notFinish", checked_card.isNotFinish()},
				{"penaltyTimeMs", {}},
			};
			if (read_card.startTime() != 0xEEEE) {
				// update start time if punched
				rec["startTimeMs"] = checked_card.startTimeMs();
			}
			app->qxSql()->updateRecord("runs", run_id, rec, this);
			getPlugin<RunsPlugin>()->computeStageTime(run_id);
		}
		if (auto missing_codes = checked_card.missingCodes(); !missing_codes.isEmpty()) {
			QStringList missing_str;
			for (const auto &vl : missing_codes) {
				auto vll = vl.toList();
				missing_str << QStringLiteral("%1-%2").arg(vll.value(0).toInt()).arg(vll.value(1).toInt());
			}
			// rebuilt from cards.data, never accumulated over repeated checks
			auto note = read_card.data().value(QStringLiteral("generatedTestDataNote")).toString();
			auto missing = tr("Missing codes: %1").arg(missing_str.join(','));
			QVariantMap rec {
				{"runIdAssignError", note.isEmpty()? missing : note + QStringLiteral("; ") + missing},
			};
			app->qxSql()->updateRecord("cards", card_id, rec, this);
		}
	}
	catch (const std::exception &e) {
		qfError() << "Update runs error, query:" << e.what();
	}
}

void CardReaderPlugin::updateCardToRunAssignmentInPunches(int stage_id, int card_id, int run_id)
{
	qfLogFuncFrame();
	int si_id = cardIdToSiId(card_id);
	if(si_id > 0) {
		QString qs = "UPDATE punches SET runId=" QF_IARG(run_id)
					" WHERE stageId=" QF_IARG(stage_id)
					" AND siId=" QF_IARG(si_id)
					" AND (runId IS NULL OR runId=0)";
		qfDebug() << qs;
		qf::core::sql::Query q;
		q.execThrow(qs);
	}
}

bool CardReaderPlugin::saveCardAssignedRunnerIdSql(int card_id, int run_id)
{
	try {
		auto *app = qf::gui::framework::Application::instance();
		QVariantMap rec {
			{"runId", run_id},
			{"runIdAssignTS", QDateTime::currentDateTime()},
		};
		app->qxSql()->updateRecord("cards", card_id, rec, this);
		return true;
	}
	catch (const std::exception &e) {
		qfError() << "Update runs error, query:" << e.what();
		return false;
	}
	// QF_TIME_SCOPE("saveCardAssignedRunnerIdSql()");
	// auto cc = qf::core::sql::Connection::forName();
	// qf::core::sql::Query q(cc);
	// if(cc.driverName().endsWith("SQLITE", Qt::CaseInsensitive))
	// 	now = QStringLiteral("CURRENT_TIMESTAMP");
	// bool ret = q.exec("UPDATE cards SET runId=" QF_IARG(run_id) ", runIdAssignTS=" + now + " WHERE id=" QF_IARG(card_id), !qf::core::Exception::Throw);
	// return ret;
}

bool CardReaderPlugin::reloadTimesFromCard(int card_id, int run_id)
{
	qfLogFuncFrame() << "card id:" << run_id;
	QF_TIME_SCOPE("reloadTimesFromCard()");
	if(card_id == 0)
		return false;
	if(run_id == 0) {
		qf::core::sql::Query q;
		if(q.exec("SELECT runId FROM cards WHERE id=" QF_IARG(card_id))) {
			if(q.next()) {
				run_id = q.value(0).toInt();
			}
			else {
				qfWarning() << "Cannot find card record for id:" << card_id;
			}
		}
	}
	if(run_id == 0) {
		qfWarning() << "Cannot find runs id for card id:" << card_id;
		return false;
	}
	assignCardToRun(card_id, run_id);
	return true;
}

void CardReaderPlugin::assignCardToRun(int card_id, int run_id)
{
	updateCardToRunAssignmentInPunches(currentStageId(), card_id, run_id);
	processCardToRunAssignment(card_id, run_id);
	// published as the last one, so the run result is complete when recchng of the card is received by QX clients
	saveCardAssignedRunnerIdSql(card_id, run_id);
}

void CardReaderPlugin::setStartTime(int relay_id, int leg, int start_time) {
	qf::core::sql::Query q;
	q.execThrow("SELECT id FROM runs WHERE relayId=" + QString::number(relay_id)
		   + " AND leg=" + QString::number(leg)
		   + " AND COALESCE(startTimeMs, 0)=0");
	// q.execThrow("UPDATE runs SET startTimeMs=" + QString::number(start_time)
	// 	   + " WHERE relayId=" + QString::number(relay_id)
	// 	   + " AND leg=" + QString::number(leg)
	// 	   + " AND COALESCE(startTimeMs, 0)=0");
	if (q.next()) {
		try {
			auto *app = qf::gui::framework::Application::instance();
			QVariantMap rec {
				{"startTimeMs", start_time},
			};
			auto run_id = q.value(0).toInt();
			app->qxSql()->updateRecord("runs", run_id, rec, this);
		}
		catch (const std::exception &e) {
			qfError() << "setStartTime(): Update runs error, query:" << e.what();
		}
	}
}

bool CardReaderPlugin::processCardToRunAssignment(int card_id, int run_id)
{
	qfLogFuncFrame();
	bool is_relays = getPlugin<EventPlugin>()->eventConfig().isRelays();
	if(is_relays) {
		qf::core::sql::Query q;
		q.execThrow("SELECT relayId, leg, startTimeMs, finishTimeMs FROM runs WHERE id=" + QString::number(run_id));
		if(!q.next()) {
			qfError() << "Run not found, id:" << run_id;
			return false;
		}
		int relay_id = q.value(0).toInt();
		int leg = q.value(1).toInt();
		QVariant start_time = q.value(2);
		/// finish time before card processing, it can be used as next leg start time (handover)
		int orig_finish_time = q.value(3).toInt();
		/// start time 0 is not a valid handover time for leg > 1, consider it as not set
		if(start_time.toInt() <= 0 && leg > 1) {
			/// if start time not set, take start time from previous leg
			int prev_finish_time = 0;
			q.execThrow("SELECT finishTimeMs FROM runs"
					 " WHERE relayId=" + QString::number(relay_id)
				   + " AND leg=" + QString::number(leg-1));
			if(q.next()) {
				prev_finish_time = q.value(0).toInt();
			}
			if(prev_finish_time > 0) {
				setStartTime(relay_id, leg, prev_finish_time);
			}
			else if(!start_time.isNull()) {
				/// handover time is unknown, clear invalid start time 0 to not count the leg time from 00:00
				auto *app = qf::gui::framework::Application::instance();
				app->qxSql()->updateRecord("runs", run_id, QVariantMap{{"startTimeMs", QVariant()}}, this);
			}
		}
		const auto [read_card, checked_card] = checkCard(card_id, run_id);
		//qfDebug() << checked_card.toString();
		updateCheckedCardValuesSql(card_id, read_card, checked_card);
		getPlugin<EventPlugin>()->emitDbEvent(Event::EventPlugin::DBEVENT_CARD_PROCESSED_AND_ASSIGNED, checked_card, true);

		q.execThrow("SELECT id, startTimeMs, finishTimeMs FROM runs"
					" WHERE relayId=" + QString::number(relay_id) +
					" AND leg=" + QString::number(leg + 1));
		if (q.next()) {
			int next_leg_run_id = q.value(0).toInt();
			QVariant next_leg_start_time = q.value(1);
			int next_leg_finish_time = q.value(2).toInt();
			int new_next_leg_start_time = checked_card.finishTimeMs();
			// next leg start time was set from this leg finish time (handover), which has changed now
			// (e.g. wrong card assigned first), start time set manually to another value (restart) is kept
			bool is_handover_changed = orig_finish_time > 0
					&& next_leg_start_time.toInt() == orig_finish_time
					&& new_next_leg_start_time != orig_finish_time;
			if (next_leg_start_time.toInt() <= 0 || is_handover_changed) {
				if (is_handover_changed) {
					// clear old handover time, it is set again from the new finish time
					auto *app = qf::gui::framework::Application::instance();
					app->qxSql()->updateRecord("runs", next_leg_run_id, QVariantMap{{"startTimeMs", QVariant()}}, this);
				}
				int next_leg_card_id = (next_leg_finish_time > 0)? getPlugin<RunsPlugin>()->cardForRun(next_leg_run_id): 0;
				// if next leg is finished and has not start time set, proces it too
				// This covers cases when next leg is read-out before this one
				if (next_leg_card_id > 0) {
					processCardToRunAssignment(next_leg_card_id, next_leg_run_id);
				}
				// set start time for next leg, and publish the change
				// no finish time (missing finish punch) means unknown handover time, keep next leg start time not set
				else if (new_next_leg_start_time > 0 || is_handover_changed) {
					if (new_next_leg_start_time > 0)
						setStartTime(relay_id, leg + 1, new_next_leg_start_time);
					if (next_leg_finish_time > 0) {
						// next leg finish time entered without card
						getPlugin<RunsPlugin>()->computeStageTime(next_leg_run_id);
					}
					int competitor_id = getPlugin<RunsPlugin>()->competitorForRun(next_leg_run_id);
					getPlugin<EventPlugin>()->emitDbEvent(Event::EventPlugin::DBEVENT_COMPETITOR_EDITED, competitor_id);
					QVariantList param {
						next_leg_run_id,
						QVariantMap{
							{"runs.startTimeMs", (new_next_leg_start_time > 0)? QVariant(new_next_leg_start_time): QVariant()},
						}
					};
					getPlugin<EventPlugin>()->emitDbEvent(Event::EventPlugin::DBEVENT_RUN_CHANGED, param);
				}
			}
		}
	}
	else {
		const auto [read_card, checked_card] = checkCard(card_id, run_id);
		updateCheckedCardValuesSql(card_id, read_card, checked_card);
		getPlugin<EventPlugin>()->emitDbEvent(Event::EventPlugin::DBEVENT_CARD_PROCESSED_AND_ASSIGNED, checked_card, true);
	}
	return true;
}

}
