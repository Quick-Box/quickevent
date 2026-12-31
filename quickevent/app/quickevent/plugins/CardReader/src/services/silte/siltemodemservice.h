#pragma once

#include <plugins/Event/src/services/service.h>

class QTimer;
class QNetworkAccessManager;
class QNetworkReply;

namespace CardReader::services {

class SiLteModemSettings : public Event::services::ServiceSettings
{
	using Super = Event::services::ServiceSettings;

	// modem serial numbers separated by comma, for example 9000184,9000185
	QF_VARIANTMAP_FIELD(QString, m, setM, odems)
	QF_VARIANTMAP_FIELD2(int, p, setP, ollIntervalSec, 10)
	// ID of the last punch downloaded from Center, punch IDs are increasing over all modems,
	// it must be reset when the modems are changed, older punches of the new modem would not be downloaded
	QF_VARIANTMAP_FIELD2(qint64, l, setL, astPunchId, 0)
public:
	SiLteModemSettings(const QVariantMap &o = QVariantMap()) : Super(o) {}

	QStringList modemList() const;
};

// Downloads punches of SPORTident LTE modems from the SPORTident Center REST API
// https://docs.sportident.com/developers/center-rest-api
class SiLteModemService : public Event::services::Service
{
	Q_OBJECT

	using Super = Service;
public:
	SiLteModemService(QObject *parent);

	void run() override;
	void stop() override;
	SiLteModemSettings settings() const {return SiLteModemSettings(m_settings);}

	static QString serviceName();
	QString serviceDisplayName() const override;
	QString serviceDescription() const override;

private:
	qf::gui::framework::DialogWidget *createDetailWidget() override;
	void poll();
	// returns number of punches in the response
	int processPunches(const QByteArray &data);
	// saves last punch ID without settingsChanged(), it would restart the service
	void saveLastPunchId();
private:
	QTimer *m_pollTimer = nullptr;
	QNetworkAccessManager *m_networkManager = nullptr;
	QNetworkReply *m_reply = nullptr;
	qint64 m_lastId = 0;
	int m_receivedCount = 0;
};

}
