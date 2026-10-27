#pragma once

#include "eventconfig.h"
#include "plugins/Event/src/stageconfig.h"
#include "services/oresultsconfig.h"
#include "services/ofeed/ofeedconfig.h"
#include "services/punchingtest/punchingtestconfig.h"
#include "services/radiosender/radiosenderconfig.h"
#include <plugins/Receipts/src/receiptsconfig.h>
#include "dnsfinderconfig.h"

#include <QDateTime>
#include <QObject>
#include <QSet>
#include <QVariantMap>

namespace qf::core::sql { class Connection; }
class QSqlDatabase;

namespace Event {

class AppDbConfig {
public:
	explicit AppDbConfig() = default;

public:
	void load();

	int dbVersion() const { return m_dbVersion; }
	const EventConfig &eventConfig() const { return m_eventConfig; }
	void setEventConfig(const EventConfig &config);
	const StageConfig &stageConfig(int stage_id) const;
	void setStageConfig(int stage_id, const StageConfig &config);
	const services::OResultsConfig &oresultsConfig(int stage_id) const;
	void setOresultsConfig(int stage_id, const services::OResultsConfig &config);
	const Receipts::ReceiptsConfig &receiptsConfig(int stage_id) const;
	void setReceiptsConfig(int stage_id, const Receipts::ReceiptsConfig &config);
	const services::OFeedConfig &ofeedConfig(int stage_id) const;
	void setOfeedConfig(int stage_id, const services::OFeedConfig &config);
	const services::PunchingTestConfig &punchingTestConfig(int stage_id) const;
	void setPunchingTestConfig(int stage_id, const services::PunchingTestConfig &config);
	const services::RadioSenderConfig &radioSenderConfig() const { return m_radioSenderConfig; }
	void setRadioSenderConfig(const services::RadioSenderConfig &config);
	const DnsFinderConfig &dnsFinderConfig() const { return m_dnsFinderConfig; }
	void setDnsFinderConfig(const DnsFinderConfig &config);
	/// Reads the DNS finder config again, other clients may have changed it
	void reloadDnsFinderConfig();

	static int loadDbVersion(const qf::core::sql::Connection &conn);
private:
	void save(const QString &prefix, const QVariantMap &data);
	void save(const QString &prefix, int stage_id, const QVariantMap &data);

private:
	std::map<int, StageConfig> m_stagesConfig;
	std::map<int, services::OFeedConfig> m_ofeedConfig;
	std::map<int, Receipts::ReceiptsConfig> m_receiptsConfig;
	std::map<int, services::OResultsConfig> m_oresultsConfig;
	std::map<int, services::PunchingTestConfig> m_punchingTestConfig;
	EventConfig m_eventConfig;
	services::RadioSenderConfig m_radioSenderConfig;
	DnsFinderConfig m_dnsFinderConfig;

	int m_dbVersion = 0;
};

} // namespace Event
