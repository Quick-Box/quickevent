#include "appdbconfig.h"

#include "eventplugin.h"
#include "eventconfig.h"

#include <qf/core/assert.h>
#include <qf/core/utils.h>
#include <qf/core/sql/connection.h>
#include <qf/core/sql/query.h>
#include <qf/core/sql/qxsql.h>
#include <qf/core/sql/querybuilder.h>
#include <qf/core/log.h>

#include <qf/gui/framework/application.h>
#include <qf/gui/framework/mainwindow.h>
#include <qf/gui/dialogs/messagebox.h>

#include <QDateTime>
#include <QSqlQuery>
#include <QSqlRecord>

using namespace Event;

namespace {

constexpr auto EVENT = "event";
constexpr auto STAGE = "stage";
constexpr auto RECEIPTS = "receipts";
constexpr auto OFEED = "ofeed";
constexpr auto ORESULTS = "oresults";
constexpr auto PUNCHING_TEST = "punchingtest";
constexpr auto RADIO_SENDER = "radioSender";
constexpr auto DNS_FINDER = "dnsFinder";

QVariantMap changedValues(const QVariantMap &old_values, const QVariantMap &new_values)
{
	QVariantMap ret;
	for (const auto &[key, val] : new_values.asKeyValueRange()) {
		if(old_values.value(key) != val)
			ret.insert(key, val);
	}
	return ret;
}

}

int AppDbConfig::loadDbVersion(const qf::core::sql::Connection &conn)
{
	// called before migration too, event data can still have the old key column
	// probe columns by query which cannot fail, failed query would abort current PSQL transaction
	QSqlQuery q(conn);
	if(!q.exec(QStringLiteral("SELECT * FROM config LIMIT 0"))) {
		return 0;
	}
	const auto key_column = q.record().contains(QStringLiteral("ckey"))? QStringLiteral("ckey"): QStringLiteral("id");
	if(!q.exec(QStringLiteral("SELECT cvalue FROM config WHERE %1 = 'db.version'").arg(key_column))) {
		return 0;
	}
	if(q.next()) {
		return q.value(0).toString().toInt();
	}
	return 0;
}

void AppDbConfig::load()
{
	using namespace qf::core::sql;
	Connection conn = Connection::forName();
	Q_ASSERT(conn.isOpen());

	QVariantMap config;
	const auto set_group_value = [&config](const QString &group, const QString &key, const QVariant &value) {
		auto m = config.value(group).toMap();
		m[key] = value;
		config[group] = m;
	};
	const auto set_group_stage_value = [&config](const QString &group, int stage_id, const QString &key, const QVariant &value) {
		auto stage = QString::number(stage_id);
		auto m1 = config.value(group).toMap();
		auto m2 = m1.value(stage).toMap();
		m2[key] = value;
		m1[stage] = m2;
		config[group] = m1;
	};

	Query q(conn);
	QueryBuilder qb;
	qb.select("id, cvalue, ctype").from("config");
	if(q.exec(qb.toString(), qf::core::Exception::Throw)) {
		while(q.next()) {
			QString key = q.value(0).toString();
			QVariant val = q.value(1);
			QString type = q.value(2).toString();
			QVariant v = qf::core::Utils::retypeStringValue(val.toString(), type);
			const auto group = key.section('.', 0, 0);
			if (group == EVENT || group == RADIO_SENDER || group == DNS_FINDER) {
				set_group_value(group, key.section('.', 1), v);
			} else if (group == STAGE || group == RECEIPTS || group == ORESULTS || group == OFEED || group == PUNCHING_TEST) {
				auto stage_id = key.section('.', 1, 1).toInt();
				set_group_stage_value(group, stage_id, key.section('.', 2), v);
			} else {
				config[key] = v;
			}

		}
	}
	m_dbVersion = config.value("db.version", 0).toInt();
	Q_ASSERT(m_dbVersion > 0);

	m_radioSenderConfig = services::RadioSenderConfig::fromVariantMap(config.value(RADIO_SENDER).toMap());
	m_dnsFinderConfig = DnsFinderConfig::fromVariantMap(config.value(DNS_FINDER).toMap());
	m_eventConfig = EventConfig::fromVariantMap(config.value(EVENT).toMap());
	quickevent::core::og::TimeMs::setDefaultTimeMeasurementPrecision(m_eventConfig.timeMeasurementPrecision);

	const auto load_stage_config = [&config](const QString &group, auto &target, auto fromVariantMap) {
		for ( const auto &[stage, val] : config.value(group).toMap().asKeyValueRange()) {
			target[stage.toInt()] = fromVariantMap(val.toMap());
		}
	};
	if(conn.tableExists("stages")) {
		// the stages table exists in events created before the stages config moved to the config table
		auto stages = config.value(STAGE).toMap();
		Query stages_q(conn);
		stages_q.exec("SELECT * FROM stages ORDER BY id", !qf::core::Exception::Throw);
		while(stages_q.next()) {
			const auto stage_id = stages_q.value("id").toString();
			if(stages.contains(stage_id))
				continue;
			set_group_stage_value(STAGE, stage_id.toInt(), "startDateTime", stages_q.value("startDateTime").toDateTime());
			set_group_stage_value(STAGE, stage_id.toInt(), "useAllMaps", stages_q.value("useAllMaps").toBool());
			set_group_stage_value(STAGE, stage_id.toInt(), "drawingConfig", stages_q.value("drawingConfig").toString());
		}
	}
	load_stage_config(STAGE, m_stagesConfig, StageConfig::fromVariantMap);
	load_stage_config(RECEIPTS, m_receiptsConfig, Receipts::ReceiptsConfig::fromVariantMap);
	load_stage_config(ORESULTS, m_oresultsConfig, services::OResultsConfig::fromVariantMap);
	load_stage_config(OFEED, m_ofeedConfig, services::OFeedConfig::fromVariantMap);
	load_stage_config(PUNCHING_TEST, m_punchingTestConfig, services::PunchingTestConfig::fromVariantMap);
}

void AppDbConfig::save(const QString &prefix, int stage_id, const QVariantMap &data)
{
	save(prefix + "." + QString::number(stage_id), data);
}

void AppDbConfig::save(const QString &prefix, const QVariantMap &data)
{
	if(data.isEmpty()) {
		return;
	}

	auto *qxsql = qf::gui::framework::Application::instance()->qxSql();

	for (const auto &[key, val] : data.asKeyValueRange()) {
		auto full_key = prefix.isEmpty() ? key : prefix + "." + key;

		QString val_str;
		if(val.typeId() == qMetaTypeId<QDate>())
			val_str = val.toDate().toString(Qt::ISODate);
		else if(val.typeId() == qMetaTypeId<QTime>())
			val_str = val.toTime().toString(Qt::ISODate);
		else if(val.typeId() == qMetaTypeId<QDateTime>())
			val_str = val.toDateTime().toString(Qt::ISODate);
		else if(val.typeId() == qMetaTypeId<QVariantMap>())
			val_str = qf::core::Utils::qvariantToJson(val);
		else
			val_str = val.toString();
		qf::core::sql::Record record;
		record["cvalue"] = val_str;
		if (qxsql->readRecord("config", full_key, QStringList{"id"}).has_value()) {
			qxsql->updateRecord("config", full_key, record, nullptr);
		} else {
			record["id"] = full_key;
			record["ctype"] = val.typeName();
			qxsql->createRecord("config", record, nullptr);
		}
	}
}

void AppDbConfig::setDnsFinderConfig(const DnsFinderConfig &config)
{
	const QVariantMap changed_values = changedValues(m_dnsFinderConfig.toVariantMap(), config.toVariantMap());
	m_dnsFinderConfig = config;
	save(DNS_FINDER, changed_values);
}

void AppDbConfig::reloadDnsFinderConfig()
{
	using namespace qf::core::sql;
	Query q(Connection::forName());
	q.exec(QStringLiteral("SELECT id, cvalue, ctype FROM config WHERE id LIKE '%1.%'").arg(DNS_FINDER), qf::core::Exception::Throw);
	QVariantMap values;
	while(q.next()) {
		const QString key = q.value(0).toString().section('.', 1);
		values[key] = qf::core::Utils::retypeStringValue(q.value(1).toString(), q.value(2).toString());
	}
	m_dnsFinderConfig = DnsFinderConfig::fromVariantMap(values);
}

void AppDbConfig::setRadioSenderConfig(const services::RadioSenderConfig &config)
{
	const QVariantMap changed_values = changedValues(m_radioSenderConfig.toVariantMap(), config.toVariantMap());
	m_radioSenderConfig = config;
	save(RADIO_SENDER, changed_values);
}

void AppDbConfig::setEventConfig(const EventConfig &config)
{
	quickevent::core::og::TimeMs::setDefaultTimeMeasurementPrecision(config.timeMeasurementPrecision);
	const QVariantMap changed_values = changedValues(m_eventConfig.toVariantMap(), config.toVariantMap());
	m_eventConfig = config;
	save(EVENT, changed_values);
}

const services::OResultsConfig& AppDbConfig::oresultsConfig(int stage_id) const
{
	if (m_oresultsConfig.contains(stage_id)) {
		return m_oresultsConfig.at(stage_id);
	}
	static services::OResultsConfig defaultCfg;
	return defaultCfg;
}

const StageConfig& AppDbConfig::stageConfig(int stage_id) const
{
	if (m_stagesConfig.contains(stage_id)) {
		return m_stagesConfig.at(stage_id);
	}
	static StageConfig defaultCfg;
	return defaultCfg;
}

void AppDbConfig::setStageConfig(int stage_id, const StageConfig &cfg)
{
	const QVariantMap changed_values = changedValues(stageConfig(stage_id).toVariantMap(), cfg.toVariantMap());
	m_stagesConfig[stage_id] = cfg;
	save(STAGE, stage_id, changed_values);
}

void AppDbConfig::setOresultsConfig(int stage_id, const services::OResultsConfig &cfg)
{
	const QVariantMap changed_values = changedValues(oresultsConfig(stage_id).toVariantMap(), cfg.toVariantMap());
	m_oresultsConfig[stage_id] = cfg;
	save(ORESULTS, stage_id, changed_values);
}

const Receipts::ReceiptsConfig& AppDbConfig::receiptsConfig(int stage_id) const
{
	if (m_receiptsConfig.contains(stage_id)) {
		return m_receiptsConfig.at(stage_id);
	}
	static Receipts::ReceiptsConfig defaultCfg;
	return defaultCfg;
}

void AppDbConfig::setReceiptsConfig(int stage_id, const Receipts::ReceiptsConfig &cfg)
{
	const QVariantMap changed_values = changedValues(receiptsConfig(stage_id).toVariantMap(), cfg.toVariantMap());
	m_receiptsConfig[stage_id] = cfg;
	save(RECEIPTS, stage_id, changed_values);
}

const services::OFeedConfig& AppDbConfig::ofeedConfig(int stage_id) const
{
	if (m_ofeedConfig.contains(stage_id)) {
		return m_ofeedConfig.at(stage_id);
	}
	static services::OFeedConfig defaultCfg;
	return defaultCfg;
}

void AppDbConfig::setOfeedConfig(int stage_id, const services::OFeedConfig &cfg)
{
	const QVariantMap changed_values = changedValues(ofeedConfig(stage_id).toVariantMap(), cfg.toVariantMap());
	m_ofeedConfig[stage_id] = cfg;
	save(OFEED, stage_id, changed_values);
}

const services::PunchingTestConfig& AppDbConfig::punchingTestConfig(int stage_id) const
{
	if (m_punchingTestConfig.contains(stage_id)) {
		return m_punchingTestConfig.at(stage_id);
	}
	static services::PunchingTestConfig defaultCfg;
	return defaultCfg;
}

void AppDbConfig::setPunchingTestConfig(int stage_id, const services::PunchingTestConfig &cfg)
{
	const QVariantMap changed_values = changedValues(punchingTestConfig(stage_id).toVariantMap(), cfg.toVariantMap());
	m_punchingTestConfig[stage_id] = cfg;
	save(PUNCHING_TEST, stage_id, changed_values);
}
