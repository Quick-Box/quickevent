#include "rocclient.h"
#include "rocclientwidget.h"

#include "../../cardreaderplugin.h"

#include <plugins/Event/src/eventplugin.h>
#include <plugins/Event/src/services/oresultsclient.h>
#include <plugins/Event/src/services/punchingtest/punchingtestservice.h>

#include <quickevent/core/codedef.h>

#include <siut/sipunch.h>
#include <siut/sitask.h>

#include <qf/gui/framework/mainwindow.h>
#include <qf/core/log.h>
#include <qf/core/sql/query.h>

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QUrlQuery>

#include <algorithm>
#include <optional>
#include <utility>

using qf::gui::framework::getPlugin;
using Event::EventPlugin;
using Event::services::OResultsClient;

namespace CardReader::services {

namespace {
const auto ORESULTS_ROC_URL = QStringLiteral("https://api.oresults.eu/roc");

struct RocRecord
{
	qint64 id = 0;
	siut::SIPunch punch;
};

// one ROC line: punch_id;control_code;card_number;yyyy-MM-dd hh:mm:ss
std::optional<RocRecord> parseRocLine(const QString &line)
{
	const QStringList fields = line.trimmed().split(';');
	if (fields.size() != 4) {
		return {};
	}
	bool ok_id = false;
	bool ok_code = false;
	bool ok_card = false;
	RocRecord rec;
	rec.id = fields[0].toLongLong(&ok_id);
	rec.punch.code = fields[1].toInt(&ok_code);
	rec.punch.cardNumber = fields[2].toInt(&ok_card);
	const QDateTime date_time = QDateTime::fromString(fields[3], QStringLiteral("yyyy-MM-dd hh:mm:ss"));
	if (!ok_id || !ok_code || !ok_card || !date_time.isValid()) {
		return {};
	}
	rec.punch.time = date_time.time().msecsSinceStartOfDay() / 1000;
	return rec;
}
}

OResultsClient *RocClient::oresultsClient()
{
	return qobject_cast<OResultsClient*>(Event::services::Service::serviceByName(OResultsClient::serviceName()));
}

Event::services::PunchingTestService *RocClient::punchingTestService()
{
	using Event::services::PunchingTestService;
	return qobject_cast<PunchingTestService*>(Event::services::Service::serviceByName(PunchingTestService::serviceName()));
}

QUrl RocClient::punchingTestUrl()
{
	auto *punching_test = punchingTestService();
	if (!punching_test || !punching_test->settings().rocServerEnabled()) {
		return {};
	}
	return QUrl(QStringLiteral("http://localhost:%1/roc").arg(punching_test->settings().rocServerPort()));
}

RocClient::RocClient(QObject *parent)
	: Super(RocClient::serviceName(), parent)
{
	m_networkManager = new QNetworkAccessManager(this);
	m_pollTimer = new QTimer(this);
	connect(m_pollTimer, &QTimer::timeout, this, &RocClient::poll);
	connect(this, &RocClient::settingsChanged, this, [this]() {
		if (isRunning()) {
			stop();
			run();
		}
	}, Qt::QueuedConnection);
	// punch IDs are per OResults event, which can differ between stages
	connect(getPlugin<EventPlugin>(), &EventPlugin::currentStageIdChanged, this, [this]() {
		m_lastId = 0;
	});
}

QString RocClient::serviceName()
{
	return QStringLiteral("RocClient");
}

QString RocClient::serviceDisplayName() const
{
	return tr("ROC client");
}

QString RocClient::serviceDescription() const
{
	return tr("Downloads radio punches over the ROC protocol, for example from OResults.");
}

qf::gui::framework::DialogWidget *RocClient::createDetailWidget()
{
	return new RocClientWidget();
}

void RocClient::moveStationCodes()
{
	RocClientSettings ss = settings();
	if (ss.isStationCodesMoved() || !getPlugin<EventPlugin>()->isEventOpen()) {
		return;
	}
	// used if the start code was not set, it is set for new events too
	constexpr int ORESULTS_DEFAULT_START_CODE = 29;
	CardReaderPlugin::moveServiceStationCode(serviceName(), m_settings.value(QStringLiteral("startCode"), ORESULTS_DEFAULT_START_CODE).toInt(), false);
	CardReaderPlugin::moveServiceStationCode(serviceName(), m_settings.value(QStringLiteral("finishCode")).toInt(), true);
	ss.setStationCodesMoved(true);
	m_settings = ss;
	saveSettings();
}

void RocClient::run()
{
	moveStationCodes();
	m_lastId = 0;
	m_pollTimer->start(std::max(1, settings().pollIntervalSec()) * 1000);
	Super::run();
	poll();
}

void RocClient::stop()
{
	m_pollTimer->stop();
	if (m_reply) {
		// finished() handler clears m_reply
		m_reply->abort();
	}
	Super::stop();
}

void RocClient::redownloadAll(const RocClientSettings &new_settings)
{
	if (!isRunning()) {
		return;
	}
	m_replaceCodes = true;
	if (m_settings == new_settings) {
		stop();
		run();
	}
	else {
		// settingsChanged handler restarts the service
		setSettings(new_settings);
	}
}

void RocClient::poll()
{
	if (m_reply) {
		// previous request is still running
		return;
	}
	const RocClientSettings ss = settings();
	QUrl url;
	int unit_id = 0;
	if (static_cast<RocSource>(ss.source()) == RocSource::OResults) {
		auto *oresults = oresultsClient();
		unit_id = oresults ? oresults->eventId() : 0;
		if (unit_id == 0) {
			resolveOResultsEventId();
			return;
		}
		url = QUrl(ORESULTS_ROC_URL);
	}
	else if (static_cast<RocSource>(ss.source()) == RocSource::PunchingTest) {
		url = punchingTestUrl();
		// the Punching Test server ignores the unit ID
		unit_id = 1;
		if (url.isEmpty()) {
			setStatusMessage(tr("Enable radio punches over ROC in the Punching Test service"), NecroLogLevel::Error);
			return;
		}
	}
	else {
		url = QUrl(ss.url().trimmed());
		unit_id = ss.unitId();
		if (!url.isValid() || url.isEmpty() || unit_id <= 0) {
			setStatusMessage(tr("ROC URL or unit ID is not set"), NecroLogLevel::Error);
			return;
		}
	}

	auto *event_plugin = getPlugin<EventPlugin>();
	QUrlQuery query(url);
	query.addQueryItem(QStringLiteral("unitId"), QString::number(unit_id));
	query.addQueryItem(QStringLiteral("lastId"), QString::number(m_lastId));
	// do not download punches of other stages
	const QDate stage_date = event_plugin->stageStartDateTime(event_plugin->currentStageId()).date();
	if (stage_date.isValid()) {
		query.addQueryItem(QStringLiteral("date"), stage_date.toString(Qt::ISODate));
		query.addQueryItem(QStringLiteral("time"), QStringLiteral("00:00:00"));
	}
	url.setQuery(query);

	m_reply = m_networkManager->get(QNetworkRequest(url));
	connect(m_reply, &QNetworkReply::finished, this, [this]() {
		QNetworkReply *reply = std::exchange(m_reply, nullptr);
		reply->deleteLater();
		if (reply->error() == QNetworkReply::OperationCanceledError) {
			return;
		}
		if (reply->error() != QNetworkReply::NoError) {
			qfWarning() << "ROC request failed:" << reply->url().toString() << reply->errorString();
			setStatusMessage(tr("ROC request failed: %1").arg(reply->errorString()), NecroLogLevel::Error);
			return;
		}
		processRocData(reply->readAll());
	});
}

void RocClient::resolveOResultsEventId()
{
	auto *oresults = oresultsClient();
	const QString api_key = oresults ? oresults->apiKey() : QString();
	if (!oresults || api_key.isEmpty()) {
		setStatusMessage(tr("Set the API key in the OResults service first"), NecroLogLevel::Error);
		return;
	}
	m_reply = oresults->getEventInfo(api_key);
	connect(m_reply, &QNetworkReply::finished, this, [this, oresults]() {
		QNetworkReply *reply = std::exchange(m_reply, nullptr);
		reply->deleteLater();
		if (reply->error() == QNetworkReply::OperationCanceledError) {
			return;
		}
		if (reply->error() != QNetworkReply::NoError) {
			qfWarning() << "OResults event lookup failed:" << reply->errorString();
			setStatusMessage(tr("Cannot get OResults event: %1").arg(reply->errorString()), NecroLogLevel::Error);
			return;
		}
		const QJsonObject event = QJsonDocument::fromJson(reply->readAll()).object();
		const int event_id = event.value(QStringLiteral("id")).toInt();
		if (event_id == 0) {
			setStatusMessage(tr("OResults event lookup returned no event ID"), NecroLogLevel::Error);
			return;
		}
		oresults->setEventInfo(event.value(QStringLiteral("name")).toString(), event_id);
		poll();
	});
}

void RocClient::processRocData(const QByteArray &data)
{
	int count = 0;
	const QStringList lines = QString::fromUtf8(data).split('\n', Qt::SkipEmptyParts);
	for (const QString &line : lines) {
		std::optional<RocRecord> rec = parseRocLine(line);
		if (!rec) {
			if (!line.trimmed().isEmpty()) {
				qfWarning() << "ROC: invalid line:" << line;
			}
			continue;
		}
		m_lastId = std::max(m_lastId, rec->id);
		const siut::SIPunch &punch = rec->punch;
		if (m_replaceCodes) {
			// one card cannot punch two controls in the same second, so the same card and time with another code
			// is this punch saved with an old code mapping
			// ponytail: finish from card readout (900) is never deleted, so a control wrongly mapped to finish stays,
			// check cards.finishTime if it matters
			auto *event_plugin = getPlugin<EventPlugin>();
			const int stage_id = event_plugin->currentStageId();
			const int time_ms = event_plugin->msecToStageStartAM(punch.time, punch.msec);
			// 0 for check and clear punches, they are not saved, so any old punch is deleted
			const int saved_code = CardReaderPlugin::resolveSIPunch(punch, stage_id).code;
			qf::core::sql::Query q;
			q.exec("DELETE FROM punches WHERE stageId=" QF_IARG(stage_id)
				" AND siId=" QF_IARG(punch.cardNumber)
				" AND timeMs=" QF_IARG(time_ms)
				" AND code<>" QF_IARG(saved_code)
				" AND code<>" QF_IARG(quickevent::core::CodeDef::FINISH_PUNCH_CODE));
		}
		getPlugin<CardReaderPlugin>()->emitSiTaskFinished(static_cast<int>(siut::SiTask::Type::Punch), punch.toVariantMap());
		count++;
	}
	m_replaceCodes = false;
	if (count > 0) {
		setStatusMessage(tr("Received %n punch(es), last ID %1", nullptr, count).arg(m_lastId));
	}
}

}
