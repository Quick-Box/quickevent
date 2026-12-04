#include "sqlapinode.h"
#include "sqlapi.h"

#include <qf/core/exception.h>
#include <qf/core/sql/query.h>
#include <qf/core/log.h>
#include <qf/core/sql/connection.h>

#include <shv/chainpack/rpc.h>
#include <shv/coreqt/rpc.h>
#include <shv/coreqt/data/rpcsqlresult.h>

#include <QSqlField>
#include <QSqlQuery>
#include <QSqlError>

#include <utility>


using namespace shv::chainpack;
using namespace shv::coreqt::data;

namespace Event::services::qx {

SqlApiNode::SqlApiNode(shv::iotqt::node::ShvNode *parent)
	: Super("sql", parent)
	, m_sqlApi(new SqlApi(this))
{
	connect(m_sqlApi, &SqlApi::recChng, this, [this](const qf::core::sql::QxRecChng &recchng, QObject *source) {
		Q_UNUSED(source);
		auto params = shv::coreqt::rpc::qVariantToRpcValue(recchng.toVariantMap());
		if (m_postponedRecChngs) {
			qfInfo() << "postpone recchng:" << recchng.table;
			m_postponedRecChngs->push_back(params);
			return;
		}
		qfInfo() << "emit recchng:" << recchng.table;
		sendRecChngSignal(params);
	});

}

void SqlApiNode::sendRecChngSignal(const shv::chainpack::RpcValue &params)
{
	RpcSignal sig;
	sig.setSignal("recchng");
	sig.setShvPath(shvPath().asString());
	sig.setParams(params);
	emitSendRpcMessage(sig);
}

void SqlApiNode::setRecChngSignalsPostponed(bool is_postponed)
{
	if (m_postponedRecChngs.has_value() == is_postponed) {
		return;
	}
	if (is_postponed) {
		m_postponedRecChngs.emplace();
		return;
	}
	auto postponed = std::move(*m_postponedRecChngs);
	m_postponedRecChngs.reset();
	qfInfo() << "emit postponed recchng signals, count:" << postponed.size();
	for (const auto &params : postponed) {
		sendRecChngSignal(params);
	}
}

namespace {
auto METH_QUERY = "query";
auto METH_EXEC = "exec";
auto METH_TRANSACTION = "transaction";
auto METH_LIST = "list";
auto METH_CREATE = "create";
auto METH_READ = "read";
auto METH_UPDATE = "update";
auto METH_DELETE = "delete";
auto METH_TRANSACTION_BATCH = "transactionBatch";
}

const std::vector<MetaMethod> &SqlApiNode::metaMethods()
{
	static std::vector<MetaMethod> meta_methods {
		methods::DIR,
		methods::LS,
		{METH_QUERY, MetaMethod::Flag::LargeResultHint, "[s:query,{s|i|b|t|n}:params]", "{{s:name}:fields,[[s|i|b|t|n]]:rows}", AccessLevel::Read},
		{METH_EXEC, MetaMethod::Flag::None, "[s:query,{s|i|b|t|n}:params]", "{i:rows_affected,i|n:insert_id}", AccessLevel::Write},
		{METH_TRANSACTION, MetaMethod::Flag::None, "[s:query,[{s|i|b|t|n}]:params]", "n", AccessLevel::Write},
		{METH_LIST, MetaMethod::Flag::LargeResultHint, "{s:table,[s]|n:fields,i|s|n:ids_above,i|n:limit}", "[{s|i|b|t|n}]", AccessLevel::Write},
		{METH_CREATE, MetaMethod::Flag::None, "{s:table,{s|i|b|t|n}:record}", "i|s", AccessLevel::Write},
		{METH_READ, MetaMethod::Flag::None, "{s:table,i|s:id,{s}|n:fields}", "{s|i|b|t|n}|n", AccessLevel::Read},
		{METH_UPDATE, MetaMethod::Flag::None, "{s:table,i|s:id,{s|i|b|t|n}:record}", "b", AccessLevel::Write},
		{METH_DELETE, MetaMethod::Flag::None, "{s:table,i|s:id}", "b", AccessLevel::Write},
		{METH_TRANSACTION_BATCH, MetaMethod::Flag::None, "{[{{s:table,{s|i|b|t|n}:record}|n:Create,{s:table,i|s:id,{s|i|b|t|n}:record,{s|i|b|t|n}|n:expected}|n:Update,{s:table,i|s:id}|n:Delete}]:commands,s|n:issuer}", "[i|s]", AccessLevel::Write},
	};
	return meta_methods;
}

RpcValue SqlApiNode::callMethod(const StringViewList &shv_path, const std::string &method, const shv::chainpack::RpcValue &params, const shv::chainpack::RpcValue &user_id)
{
	qfLogFuncFrame() << shv_path.join('/') << method;
	//eyascore::utils::UserId user_id = eyascore::utils::UserId::makeUserName(QString::fromStdString(rq.userId().toMap().value("userName").toString()));
	if(shv_path.empty()) {
		if(method == METH_EXEC) {
			auto res = m_sqlApi->exec(SqlQueryAndParams::fromRpcValue(params));
			return execResultToRpcValue(res);
		}
		if(method == METH_QUERY) {
			auto res = m_sqlApi->query(SqlQueryAndParams::fromRpcValue(params));
			return queryResultToRpcValue(res);
		}
		if(method == METH_TRANSACTION) {
			auto sql_query = params.asList().valref(0).asString();
			const auto &sql_params = params.asList().valref(1);
			m_sqlApi->transaction(sql_query, sql_params.asList());
			return RpcValue(nullptr);
		}
		if(method == METH_LIST) {
			const auto &map = params.asMap();
			const auto &table = map.value("table").asString();
			std::vector<std::string> fields;
			for (const auto &fn : map.valref("fields").asList()) {
				fields.push_back(fn.asString());
			}
			std::optional<qf::core::sql::RecId> ids_above;
			if (const auto &v = map.valref("ids_above"); v.isValid() && !v.isNull()) {
				ids_above = rpcValueToRecId(v);
			}
			auto limit = map.contains("limit")? std::optional<int64_t>(map.value("limit").toInt64()): std::optional<int64_t>();
			auto res = m_sqlApi->list(table, fields, ids_above, limit);
			return res;
		}
		if(method == METH_CREATE) {
			const auto &map = params.asMap();
			const auto &table = map.value("table").asString();
			const auto &record = map.valref("record").asMap();
			auto res = m_sqlApi->create(table, record);
			return recIdToRpcValue(res);
		}
		if(method == METH_READ) {
			const auto &map = params.asMap();
			const auto &table = map.value("table").asString();
			auto id = rpcValueToRecId(map.valref("id"));
			std::vector<std::string> fields;
			for (const auto &fn : map.valref("fields").asList()) {
				fields.push_back(fn.asString());
			}
			auto res = m_sqlApi->read(table, id, fields);
			if (res.has_value()) {
				return res.value();
			}
			return RpcValue(nullptr);
		}
		if(method == METH_UPDATE) {
			const auto &map = params.asMap();
			const auto &table = map.value("table").asString();
			auto id = rpcValueToRecId(map.valref("id"));
			const auto &record = map.valref("record").asMap();
			auto res = m_sqlApi->update(table, id, record);
			return res;
		}
		if(method == METH_DELETE) {
			const auto &map = params.asMap();
			const auto &table = map.value("table").asString();
			auto id = rpcValueToRecId(map.valref("id"));
			auto res = m_sqlApi->drop(table, id);
			return res;
		}
		if(method == METH_TRANSACTION_BATCH) {
			return m_sqlApi->transactionBatch(params.asMap().valref("commands"));
		}
	}
	return Super::callMethod(shv_path, method, params, user_id);
}

}
