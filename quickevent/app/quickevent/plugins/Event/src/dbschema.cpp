#include "dbschema.h"
#include "eventplugin.h"
#include "plugins/Event/src/appdbconfig.h"
#include "plugins/Event/src/stageconfig.h"

#include <optional>
#include <qf/core/assert.h>
#include <qf/core/log.h>
#include <qf/core/sql/connection.h>
#include <qf/core/sql/transaction.h>
#include <qf/core/utils.h>

#include <quickevent/core/codedef.h>

#include <QDateTime>
#include <QFile>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QSqlError>
#include <QSqlField>
#include <QSqlQuery>
#include <QSqlRecord>

namespace {

using qf::core::sql::Connection;

struct Migration
{
	int version; // DB version reached by this migration
	bool (*apply)(const Connection &conn);
};

/// executes the ';' delimited SQL commands written for the driver of conn, stops on first error
/// commands are split on every ';', so it cannot be used inside of a command (string literal, trigger body)
bool exec_sql(const Connection &conn, const QStringList &psql_commands, std::optional<QStringList> sqlite_commands)
{
	const auto is_sqlite = conn.driverName().endsWith(QLatin1String("SQLITE"));
	const auto &commands = is_sqlite? sqlite_commands.value_or(psql_commands): psql_commands;
	QSqlQuery q(conn);
	for (const auto &sql_command : commands) {
		if (!q.exec(sql_command)) {
			qfError() << "Migration SQL error:" << q.lastError().text() << "command:" << sql_command;
			return false;
		}
		q.finish();
	}
	return true;
}

bool has_column(const Connection &conn, const QString &table, const QString &column)
{
	QSqlQuery q(conn);
	// Connection::record() is cached, ask the database directly
	if (!q.exec(QStringLiteral("SELECT * FROM %1 LIMIT 0").arg(table))) {
		qfError() << "Cannot read table" << table << ":" << q.lastError().text();
		return false;
	}
	return q.record().contains(column);
}

bool migrate_31000(const Connection &conn)
{
	// each step checks the schema itself, some events may already have part of the changes
	if (!has_column(conn, "qxchanges", "paid")) {
		qfInfo() << "Adding paid column to qxchanges";
		auto ok = exec_sql(conn,
				QStringList {
				"ALTER TABLE qxchanges ADD COLUMN paid boolean NOT NULL DEFAULT false",
				},
				QStringList {
				"ALTER TABLE qxchanges ADD COLUMN paid boolean NOT NULL DEFAULT 0",
				});
		if (!ok) {
			return false;
		}
	}
	if (has_column(conn, "config", "ckey")) {
		// config key becomes record id, then config can be accessed by qxsql CRUD API like other tables
		qfInfo() << "Renaming config.ckey to config.id";
		auto ok = exec_sql(conn,
				QStringList {
				"ALTER TABLE config RENAME COLUMN ckey TO id",
				},
				std::nullopt);
		if (!ok) {
			return false;
		}
	}
	{
		// secrets are stored in service settings now, the config table is shared with other clients
		qfInfo() << "Removing secrets from config table";
		auto ok = exec_sql(conn,
				QStringList {
				"DELETE FROM config WHERE id='qx.apiToken' OR id LIKE 'ofeed.%.eventPassword' OR id LIKE 'oresults.%.apiKey'",
				},
				std::nullopt);
		if (!ok) {
			return false;
		}
	}
	return true;
}

bool migrate_31100(const Connection &conn)
{
	// rename column qxchanges.change_id to qxchanges.source_id
	// add index on qxchanges (source, source_id)
	return exec_sql(conn,
			QStringList {
			"ALTER TABLE qxchanges RENAME COLUMN change_id TO source_id",
			"CREATE INDEX qxchanges_ix2 ON qxchanges (source, source_id)",
			},
			std::nullopt);
}

bool migrate_31200(const Connection &conn)
{
	// add surrogate primary key lentcards.id, then lentcards can be accessed by qxsql CRUD API like other tables
	// siId is kept as a unique column
	return exec_sql(conn,
			QStringList {
			"ALTER TABLE lentcards DROP CONSTRAINT lentcards_pkey",
			"ALTER TABLE lentcards ADD COLUMN id serial PRIMARY KEY",
			"ALTER TABLE lentcards ALTER COLUMN siId SET NOT NULL",
			"ALTER TABLE lentcards ADD UNIQUE (siId)",
			},
			// SQLite cannot change primary key of existing table, it must be recreated
			QStringList {
			"ALTER TABLE lentcards RENAME TO lentcards_old",
			"CREATE TABLE lentcards (\n"
			"	id integer PRIMARY KEY,\n"
			"	siId integer NOT NULL UNIQUE,\n"
			"	ignored boolean NOT NULL DEFAULT 0,\n"
			"	note character varying\n"
			")",
			"INSERT INTO lentcards (siId, ignored, note) SELECT siId, ignored, note FROM lentcards_old ORDER BY siId",
			"DROP TABLE lentcards_old",
			});
}

bool migrate_31300(const Connection &conn)
{
	if (!has_column(conn, "clubs", "region")) {
		qfInfo() << "Adding region column to clubs";
		return exec_sql(conn,
				QStringList {
				"ALTER TABLE clubs ADD COLUMN region character varying",
				},
				std::nullopt);
	}
	return true;
}

bool migrate_31400(const Connection &conn)
{
	// codes.altCode, codes.outOfOrder and codes.radio are valid for single stage, but the codes record can be shared
	// by courses of more stages, move them to config stage.<id>.stationCodes of each stage where the code is used
	using quickevent::core::CodeDef;
	struct CodeFlags
	{
		int code = 0;
		int altCode = 0;
		bool outOfOrder = false;
		bool radio = false;
	};
	QMap<int, QList<CodeFlags>> stage_codes;
	QList<CodeFlags> unassigned_codes; // relay courses are found by name, they are not assigned to any stage

	QSqlQuery q(conn);
	const auto exec = [&q](const QString &sql) {
		if (!q.exec(sql)) {
			qfError() << "Migration SQL error:" << q.lastError().text() << "command:" << sql;
			return false;
		}
		return true;
	};
	const auto read_flags = [&q]() {
		return CodeFlags {
			.code = q.value(1).toInt(),
			.altCode = q.value(2).toInt(),
			.outOfOrder = q.value(3).toBool(),
			.radio = q.value(4).toBool(),
		};
	};
	if (!exec("SELECT classdefs.stageId, codes.code, codes.altCode, codes.outOfOrder, codes.radio FROM codes"
			" JOIN coursecodes ON coursecodes.codeId=codes.id"
			" JOIN classdefs ON classdefs.courseId=coursecodes.courseId"
			" UNION "
			"SELECT runs.stageId, codes.code, codes.altCode, codes.outOfOrder, codes.radio FROM codes"
			" JOIN coursecodes ON coursecodes.codeId=codes.id"
			" JOIN runs ON runs.courseId=coursecodes.courseId")) {
		return false;
	}
	while (q.next()) {
		stage_codes[q.value(0).toInt()] << read_flags();
	}
	if (!exec("SELECT 0, codes.code, codes.altCode, codes.outOfOrder, codes.radio FROM codes"
			" WHERE NOT EXISTS (SELECT 1 FROM coursecodes"
				" JOIN classdefs ON classdefs.courseId=coursecodes.courseId WHERE coursecodes.codeId=codes.id)"
			" AND NOT EXISTS (SELECT 1 FROM coursecodes"
				" JOIN runs ON runs.courseId=coursecodes.courseId WHERE coursecodes.codeId=codes.id)"
			" ORDER BY codes.id")) {
		return false;
	}
	while (q.next()) {
		unassigned_codes << read_flags();
	}
	if (!exec("SELECT cvalue FROM config WHERE id='event.stageCount'")) {
		return false;
	}
	const int stage_count = q.next()? q.value(0).toInt(): 1;

	for (int stage_id = 1; stage_id <= stage_count; ++stage_id) {
		QList<CodeFlags> codes = stage_codes.value(stage_id);
		QSet<int> assigned;
		for (const auto &c : codes) {
			assigned << c.code;
		}
		for (const auto &c : unassigned_codes) {
			if (!assigned.contains(c.code)) {
				codes << c;
			}
		}
		const auto config_id = QStringLiteral("stage.%1.stationCodes").arg(stage_id);
		if (!exec(QStringLiteral("SELECT cvalue FROM config WHERE id='%1'").arg(config_id))) {
			return false;
		}
		const bool config_exists = q.next();
		auto station_codes = config_exists? Event::StationCodes::fromVariant(q.value(0).toString()): Event::StationCodes();
		const auto orig_station_codes = station_codes;
		QSet<int> ambiguous_alt_codes;
		for (const auto &c : codes) {
			if (c.code <= 0) {
				continue;
			}
			if (c.radio) {
				Event::StationCodes::setListed(station_codes.radio, c.code, true);
			}
			if (c.outOfOrder) {
				Event::StationCodes::setListed(station_codes.outOfOrder, c.code, true);
			}
			if (c.altCode <= 0 || c.altCode == c.code) {
				continue;
			}
			if (c.code == CodeDef::startNumberToCode(1)) {
				Event::StationCodes::setListed(station_codes.start, c.altCode, true);
			}
			else if (CodeDef::codeToType(c.code) == CodeDef::Type::Finish) {
				Event::StationCodes::setListed(station_codes.finish, c.altCode, true);
			}
			else if (int code = station_codes.alt.value(c.altCode, c.code); code != c.code) {
				qfWarning() << "Stage" << stage_id << "alt code" << c.altCode << "is used by codes" << code << "and" << c.code << ", it is not migrated";
				ambiguous_alt_codes << c.altCode;
			}
			else {
				station_codes.alt[c.altCode] = c.code;
			}
		}
		for (int alt_code : ambiguous_alt_codes) {
			station_codes.alt.remove(alt_code);
		}
		if (station_codes == orig_station_codes) {
			continue;
		}
		qfInfo() << "Moving alt codes, out of order and radio flags to config" << config_id;
		q.prepare(config_exists
				? QStringLiteral("UPDATE config SET cvalue=:cvalue, ctype=:ctype WHERE id=:id")
				: QStringLiteral("INSERT INTO config (id, cvalue, ctype) VALUES (:id, :cvalue, :ctype)"));
		q.bindValue(":id", config_id);
		q.bindValue(":cvalue", qf::core::Utils::qvariantToJson(station_codes.toVariantMap()));
		q.bindValue(":ctype", QStringLiteral("QVariantMap"));
		if (!q.exec()) {
			qfError() << "Migration SQL error:" << q.lastError().text() << "cannot save config" << config_id;
			return false;
		}
	}
	// SQLite cannot alter table while a query is active
	q.finish();
	return exec_sql(conn,
			QStringList {
			"ALTER TABLE codes DROP COLUMN altCode",
			"ALTER TABLE codes DROP COLUMN outOfOrder",
			"ALTER TABLE codes DROP COLUMN radio",
			},
			std::nullopt);
}

// oldest event data version the migrations below can start from
constexpr int MIN_MIGRATABLE_VERSION = 30900;

// migration stack, append new migrations to the end
constexpr Migration MIGRATIONS[] = {
	{.version=31000, .apply=migrate_31000},
	{.version=31100, .apply=migrate_31100},
	{.version=31200, .apply=migrate_31200},
	{.version=31300, .apply=migrate_31300},
	{.version=31400, .apply=migrate_31400},
};

constexpr bool migrations_are_ascending()
{
	int last_version = MIN_MIGRATABLE_VERSION;
	for (const auto &migration : MIGRATIONS) {
		if (migration.version <= last_version) {
			return false;
		}
		last_version = migration.version;
	}
	return true;
}
static_assert(migrations_are_ascending(), "MIGRATIONS must be sorted by ascending version");

const Migration* next_migration(int db_version)
{
	for (const auto &migration : MIGRATIONS) {
		if (migration.version > db_version) {
			return &migration;
		}
	}
	return nullptr;
}

} // namespace

DbSchema::DbSchema(Event::EventPlugin *event_plugin)
	: QObject(event_plugin)
{
	QF_ASSERT_EX(event_plugin != nullptr, "Bad plugin!");
}

QString DbSchema::loadCreateDbSqlFile(const QString &driver_name)
{
	auto dbtype = driver_name.endsWith("PSQL", Qt::CaseInsensitive)? "psql": "sqlite";
	auto file_name = QStringLiteral(":/quickevent/Event/sql/create_db_%1.sql").arg(dbtype);
	QFile f(file_name);
	if (!f.open(QFile::ReadOnly | QIODevice::Text)) {
		qfError() << "Cannot open file:" << f.fileName() << "for reading";
		return {};
	}
	return QString::fromUtf8(f.readAll());
}

QStringList DbSchema::loadCreateDbSqlScript(const CreateDbSqlScriptOptions &create_options)
{
	auto sql = loadCreateDbSqlFile(create_options.driverName());
	if (sql.isEmpty()) {
		return {};
	}
	QVariantMap replacements;
	replacements["eventId"] = create_options.schemaName();
	replacements["minDbVersion"] = Event::EventPlugin::dbVersion();
	sql = qf::core::Utils::replaceCaptions(sql, replacements);
	auto lines = sql.split(";\n");
	return lines;
}

const QStringList& DbSchema::tableNames()
{
	if (m_tableNames.isEmpty()) {
		static const QRegularExpression rx(QStringLiteral(R"(^CREATE TABLE (\w+))"), QRegularExpression::MultilineOption);
		const auto sql = loadCreateDbSqlFile(QStringLiteral("SQLITE"));
		auto it = rx.globalMatch(sql);
		while (it.hasNext()) {
			m_tableNames << it.next().captured(1);
		}
		QF_CHECK(!m_tableNames.isEmpty(), "No tables found in create DB script!");
	}
	return m_tableNames;
}

QSqlRecord DbSchema::sqlRecord(const qf::core::sql::Connection &conn, const QString &table_name)
{
	QSqlRecord ret = conn.record(table_name);
	if (conn.driverName().endsWith(QLatin1String("SQLITE"))) {
		// SQLite has no date-time type, timestamp fields are reported as QString
		QSqlQuery q(conn);
		q.setForwardOnly(true);
		if (!q.exec(QStringLiteral("PRAGMA main.table_xinfo('%1')").arg(table_name))) {
			qfWarning() << "Cannot get table info for:" << table_name;
			return ret;
		}
		while (q.next()) {
			if (q.value(2).toString().compare(QLatin1String("timestamp"), Qt::CaseInsensitive) != 0) {
				continue;
			}
			auto ix = ret.indexOf(q.value(1).toString());
			if (ix >= 0) {
				QSqlField fld = ret.field(ix);
				fld.setMetaType(QMetaType::fromType<QDateTime>());
				ret.replace(ix, fld);
			}
		}
	}
	return ret;
}

bool DbSchema::canMigrate(int db_version)
{
	return db_version >= MIN_MIGRATABLE_VERSION && db_version < Event::EventPlugin::dbVersion();
}

int DbSchema::baseDbVersion()
{
	return MIN_MIGRATABLE_VERSION;
}

bool DbSchema::migrate(const qf::core::sql::Connection &conn)
{
	return migrate(conn, Event::EventPlugin::dbVersion());
}

bool DbSchema::migrate(const qf::core::sql::Connection &conn, int target_version)
{
	auto current_version = Event::AppDbConfig::loadDbVersion(conn);
	if (!canMigrate(current_version) || target_version <= current_version || target_version > Event::EventPlugin::dbVersion()) {
		qfError() << "Cannot migrate event data from version" << current_version << "to" << target_version;
		return false;
	}
	while (current_version < target_version) {
		const auto *migration = next_migration(current_version);
		// app versions without schema change have no migration, only the version number is raised
		if (migration && migration->version > target_version) {
			migration = nullptr;
		}
		auto next_version = migration? migration->version: target_version;
		{
			qf::core::sql::Transaction transaction(conn);
			QSqlQuery q(conn);
			// claim the step first, only the client which still sees the old version succeeds,
			// concurrent client waits here and then finds nothing to do
			// key column is renamed by migrate_31000
			auto config_id_key = current_version < 31000? "ckey": "id";
			const auto claim = QStringLiteral("UPDATE config SET cvalue='%1' WHERE %2='db.version' AND cvalue='%3'")
					.arg(next_version).arg(config_id_key).arg(current_version);
			if (!q.exec(claim)) {
				qfError() << "Cannot update event data version:" << q.lastError().text();
				return false;
			}
			if (q.numRowsAffected() > 0) {
				if (migration && !migration->apply(conn)) {
					return false;
				}
				transaction.commit();
				qfInfo() << "=== Event database migrated from" << current_version << "to" << next_version;
			}
			else {
				transaction.rollback();
			}
		}
		current_version = next_version;
	}
	return true;
}
