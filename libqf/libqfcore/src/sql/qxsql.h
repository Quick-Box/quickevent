#pragma once

#include "qxrecchng.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QSqlDatabase>

#include <optional>

namespace qf::core::sql {

using Record = QVariantMap;

struct DbField
{
	QString name;
};

struct QFCORE_DECL_EXPORT QueryResult
{
	QList<DbField> fields;
	QList<QList<QVariant>> rows;

	std::optional<Record> record(int i) const
	{
		if (i < 0 || i >= rows.size()) {
			return std::nullopt;
		}
		Record r;
		const auto &row = rows[i];
		for (int j = 0; j < fields.size(); ++j) {
			r[fields[j].name] = row.value(j);
		}
		return r;
	}
};

struct QFCORE_DECL_EXPORT ExecResult
{
	qint64 numRowsAffected = 0;
	std::optional<int64_t> lastInsertId = 0;
};

/// Single command of transactionBatch()
struct QFCORE_DECL_EXPORT RecSqlCommand
{
	RecOp op = RecOp::Update;
	QString table;
	/// not used by Insert
	RecId id = {};
	/// not used by Delete
	Record record = {};
	/// Values the record must have before the Update, the command fails when any of them differs.
	/// It prevents overwriting of a change made by somebody else in the meantime. Not used by Insert and Delete.
	std::optional<Record> expected = {};
};

class QFCORE_DECL_EXPORT QxSqlApi
{
public:
	virtual ~QxSqlApi() = default;
	virtual QueryResult query(const QString &query, const QVariantMap &params) = 0;
	virtual ExecResult exec(const QString &query, const QVariantMap &params) = 0;

	QList<Record> listRecords(
			const QString &table,
			const std::optional<QStringList> &fields = std::nullopt,
			const std::optional<RecId> &idsAbove = std::nullopt,
			const std::optional<qint64> &limit = std::nullopt);
	void transaction(const QString &query, const QVariantList &params, QSqlDatabase db);

	RecId createRecord(const QString &table, const Record &record, const QString &issuer);
	std::optional<Record> readRecord(const QString &table, const RecId &id, const std::optional<QStringList> &fields = std::nullopt);
	/// The record is updated only if it still has the expected values
	bool updateRecord(const QString &table, const RecId &id, const Record &record, const QString &issuer, const std::optional<Record> &expected = std::nullopt);
	bool deleteRecord(const QString &table, const RecId &id, const QString &issuer);
protected:
	struct IdFilter
	{
		enum class Op { Equal, Above };
		Op op;
		RecId id;
	};
	QList<Record> listOneOrMoreRecords(
			const QString &table,
			const std::optional<QStringList> &fields,
			const std::optional<IdFilter> &idFilter,
			const std::optional<qint64> &limit);
};

class QxSqlApiImpl : public QxSqlApi
{
public:
	QxSqlApiImpl(QSqlDatabase db) : m_db(db) {}

	QueryResult query(const QString &query, const QVariantMap &params) override;
	ExecResult exec(const QString &query, const QVariantMap &params) override;
	void transaction(const QString &query, const QVariantList &params);
	/// Executes all the commands in order in a single transaction, returns the record ID for each of them.
	/// Throws and changes nothing when any command fails, Update or Delete of a record which does not exist is a failure too,
	/// as well as Update of a record which does not have the expected values.
	QList<RecId> transactionBatch(const QList<RecSqlCommand> &commands, const QString &issuer);
private:
	QSqlDatabase m_db;
};

class QFCORE_DECL_EXPORT QxSql : public QObject
{
	Q_OBJECT
public:
	QxSql(const QString &issuer, const QSqlDatabase &db = {}, QObject *parent = nullptr);
	~QxSql() override = default;

	Q_SIGNAL void recChng(const qf::core::sql::QxRecChng &recchng, QObject *source);

	QueryResult query(const QString &query, const QVariantMap &params);
	ExecResult exec(const QString &query, const QVariantMap &params);
	QList<Record> listRecords(
			const QString &table,
			const std::optional<QStringList> &fields = std::nullopt,
			const std::optional<RecId> &idsAbove = std::nullopt,
			const std::optional<qint64> &limit = std::nullopt);
	void transaction(const QString &query, const QVariantList &params);

	RecId createRecord(const QString &table, const Record &record, QObject *source);
	std::optional<Record> readRecord(const QString &table, const RecId &id, const std::optional<QStringList> &fields = std::nullopt);
	/// The record is updated only if it still has the expected values
	bool updateRecord(const QString &table, const RecId &id, const Record &record, QObject *source, const std::optional<Record> &expected = std::nullopt);
	bool deleteRecord(const QString &table, const RecId &id, QObject *source);
	/// recChng() is emitted for each command after the whole batch is committed, see QxSqlApiImpl::transactionBatch()
	QList<RecId> transactionBatch(const QList<RecSqlCommand> &commands, QObject *source);

	void emitRecInserted(const QString &table, const RecId &id, const QVariantMap &record, QObject *source);
	void emitRecUpdated(const QString &table, const RecId &id, const QVariantMap &record, QObject *source);
	void emitRecDeleted(const QString &table, const RecId &id, QObject *source);
	void emitRecChng(const qf::core::sql::QxRecChng &recchng, QObject *source);
private:
	QString m_issuer;
	QxSqlApiImpl m_sqlApi;
};

} // namespace qf::core::sql
