#pragma once

#include <plugins/Event/src/services/service.h>

#include <QUrl>

class QTimer;
class QNetworkAccessManager;
class QNetworkReply;

namespace Event::services { class OResultsClient; class PunchingTestService; }

namespace CardReader::services {

enum class RocSource { OResults, Custom, PunchingTest };

class RocClientSettings : public Event::services::ServiceSettings
{
	using Super = Event::services::ServiceSettings;

	// RocSource stored as int
	QF_VARIANTMAP_FIELD2(int, s, setS, ource, static_cast<int>(RocSource::OResults))
	// url and unitId are used for RocSource::Custom only
	QF_VARIANTMAP_FIELD(QString, u, setU, rl)
	QF_VARIANTMAP_FIELD2(int, u, setU, nitId, 0)
	QF_VARIANTMAP_FIELD2(int, p, setP, ollIntervalSec, 10)
	// ROC station codes mapped to QE start / finish codes, 0 = no mapping
	// OResults default start code
	QF_VARIANTMAP_FIELD2(int, s, setS, tartCode, 29)
	QF_VARIANTMAP_FIELD2(int, f, setF, inishCode, 0)

public:
	RocClientSettings(const QVariantMap &o = QVariantMap()) : Super(o) {}
};

class RocClient : public Event::services::Service
{
	Q_OBJECT

	using Super = Service;
public:
	RocClient(QObject *parent);

	void run() override;
	void stop() override;
	RocClientSettings settings() const {return RocClientSettings(m_settings);}

	static QString serviceName();
	QString serviceDisplayName() const override;
	QString serviceDescription() const override;

	// applies settings and downloads all punches again, replacing punches stored before with a different code
	void redownloadAll(const RocClientSettings &new_settings);

	static Event::services::OResultsClient *oresultsClient();
	static Event::services::PunchingTestService *punchingTestService();
	// ROC server of the Punching Test service, empty when it is disabled
	static QUrl punchingTestUrl();
private:
	qf::gui::framework::DialogWidget *createDetailWidget() override;
	void poll();
	void resolveOResultsEventId();
	void processRocData(const QByteArray &data);
private:
	QTimer *m_pollTimer = nullptr;
	QNetworkAccessManager *m_networkManager = nullptr;
	QNetworkReply *m_reply = nullptr;
	qint64 m_lastId = 0;
	bool m_replaceCodes = false;
};

}
