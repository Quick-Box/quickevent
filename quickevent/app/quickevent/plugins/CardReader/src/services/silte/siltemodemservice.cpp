#include "siltemodemservice.h"
#include "siltemodemwidget.h"

#include "../../cardreaderplugin.h"

#include <plugins/Event/src/eventplugin.h>

#include <siut/sipunch.h>
#include <siut/sitask.h>

#include <qf/gui/framework/mainwindow.h>
#include <qf/core/log.h>

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimeZone>
#include <QTimer>
#include <QUrlQuery>

#include <algorithm>
#include <utility>

using qf::gui::framework::getPlugin;
using Event::EventPlugin;

namespace CardReader::services {

namespace {
// Center returns at most 1000 punches per request
constexpr int MAX_PUNCHES_PER_REQUEST = 1000;
constexpr auto CENTER_API_URL = "https://center-origin.sportident.com/api/rest/v1/punches";

// SPORTident Center punch type: Unknown, Control, Start, Finish, Check, Clear, more can be added in future
siut::SIPunch::StationType stationTypeFromCenterType(const QString &type)
{
	using StationType = siut::SIPunch::StationType;
	if (type == QLatin1String("Control")) { return StationType::Control; }
	if (type == QLatin1String("Start")) { return StationType::Start; }
	if (type == QLatin1String("Finish")) { return StationType::Finish; }
	if (type == QLatin1String("Check")) { return StationType::Check; }
	if (type == QLatin1String("Clear")) { return StationType::Clear; }
	return StationType::Unknown;
}
}

QStringList SiLteModemSettings::modemList() const
{
	QStringList ret;
	const QStringList lst = modems().split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts);
	for (const QString &s : lst) {
		ret << s.trimmed();
	}
	return ret;
}

SiLteModemService::SiLteModemService(QObject *parent)
	: Super(SiLteModemService::serviceName(), parent)
{
	m_networkManager = new QNetworkAccessManager(this);
	m_pollTimer = new QTimer(this);
	connect(m_pollTimer, &QTimer::timeout, this, &SiLteModemService::poll);
	connect(this, &SiLteModemService::settingsChanged, this, [this] {
		if (isRunning()) {
			stop();
			run();
		}
	}, Qt::QueuedConnection);
	connect(getPlugin<EventPlugin>(), &EventPlugin::currentStageIdChanged, this, [this] {
		// download punches of the new stage date from the beginning
		m_lastId = 0;
	});
}

QString SiLteModemService::serviceName()
{
	return QStringLiteral("SiLteModem");
}

QString SiLteModemService::serviceDisplayName() const
{
	return tr("SI LTE modem");
}

QString SiLteModemService::serviceDescription() const
{
	return tr("Downloads punches of SPORTident LTE modems from SPORTident Center.");
}

qf::gui::framework::DialogWidget *SiLteModemService::createDetailWidget()
{
	return new SiLteModemWidget();
}

void SiLteModemService::run()
{
	m_lastId = 0;
	m_receivedCount = 0;
	m_pollTimer->start(std::max(1, settings().pollIntervalSec()) * 1000);
	Super::run();
	poll();
}

void SiLteModemService::stop()
{
	m_pollTimer->stop();
	if (m_reply) {
		// finished() handler clears m_reply
		m_reply->abort();
	}
	Super::stop();
}

void SiLteModemService::poll()
{
	if (m_reply) {
		// previous request is still running
		return;
	}
	const SiLteModemSettings ss = settings();
	const QStringList modems = ss.modemList();
	if (modems.isEmpty()) {
		setStatusMessage(tr("Modem serial number is not set"), NecroLogLevel::Error);
		return;
	}
	QUrl url(QString::fromUtf8(CENTER_API_URL));
	QUrlQuery query;
	query.addQueryItem(QStringLiteral("modem"), modems.join(','));
	query.addQueryItem(QStringLiteral("afterId"), QString::number(m_lastId));
	// do not download punches of other days, Center punch time is local time encoded as UTC msecs since epoch
	auto *event_plugin = getPlugin<EventPlugin>();
	const QDate stage_date = event_plugin->stageStartDateTime(event_plugin->currentStageId()).date();
	if (stage_date.isValid()) {
		const qint64 after = QDateTime(stage_date, QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
		query.addQueryItem(QStringLiteral("after"), QString::number(after));
	}
	url.setQuery(query);

	QNetworkRequest request(url);
	request.setRawHeader("Accept", "application/json");
	m_reply = m_networkManager->get(request);
	connect(m_reply, &QNetworkReply::finished, this, [this] {
		QNetworkReply *reply = std::exchange(m_reply, nullptr);
		reply->deleteLater();
		if (reply->error() == QNetworkReply::OperationCanceledError) {
			return;
		}
		if (reply->error() != QNetworkReply::NoError) {
			qfWarning() << "SI Center request failed:" << reply->url().toString() << reply->errorString();
			setStatusMessage(tr("SPORTident Center request failed: %1").arg(reply->errorString()), NecroLogLevel::Error);
			return;
		}
		const int count = processPunches(reply->readAll());
		if (count >= MAX_PUNCHES_PER_REQUEST && isRunning()) {
			// there can be more punches, download them without waiting
			QTimer::singleShot(0, this, &SiLteModemService::poll);
		}
	});
}

int SiLteModemService::processPunches(const QByteArray &data)
{
	QJsonParseError err;
	const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
	if (err.error != QJsonParseError::NoError || !doc.isArray()) {
		qfWarning() << "SI Center: invalid response:" << err.errorString() << data.left(200);
		setStatusMessage(tr("SPORTident Center returned invalid data"), NecroLogLevel::Error);
		return 0;
	}
	const QJsonArray punches = doc.array();
	for (const auto &v : punches) {
		const QJsonObject o = v.toObject();
		const qint64 id = o.value(QStringLiteral("id")).toInteger();
		m_lastId = std::max(m_lastId, id);
		const QJsonValue card_val = o.value(QStringLiteral("card"));
		// card is documented as string, but number is returned
		const int card = card_val.isString() ? card_val.toString().toInt() : card_val.toInt();
		const QString type = o.value(QStringLiteral("type")).toString();
		const qint64 time = o.value(QStringLiteral("time")).toInteger(-1);
		siut::SIPunch punch;
		punch.cardNumber = card;
		punch.code = o.value(QStringLiteral("code")).toInt();
		punch.stationType = stationTypeFromCenterType(type);
		if (card <= 0 || time < 0) {
			qfWarning() << "SI Center: invalid punch:" << QJsonDocument(o).toJson(QJsonDocument::Compact);
			continue;
		}
		// time is local time in msecs since epoch
		const QTime local_time = QDateTime::fromMSecsSinceEpoch(time, QTimeZone::UTC).time();
		punch.time = local_time.msecsSinceStartOfDay() / 1000;
		punch.msec = local_time.msec();
		// start, finish, check and clear punches are resolved by the card reader according to the station type
		getPlugin<CardReaderPlugin>()->emitSiTaskFinished(static_cast<int>(siut::SiTask::Type::Punch), punch.toVariantMap());
		m_receivedCount++;
	}
	if (!punches.isEmpty()) {
		setStatusMessage(tr("Received %n punch(es), last ID %1", nullptr, m_receivedCount).arg(m_lastId));
	}
	else if (m_receivedCount == 0) {
		setStatusMessage(tr("Connected, no punches yet"));
	}
	return static_cast<int>(punches.size());
}

}
