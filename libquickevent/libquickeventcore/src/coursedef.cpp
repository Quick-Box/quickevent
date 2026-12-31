#include "coursedef.h"

namespace quickevent::core {

CourseDef CourseDef::fromVariantMap(const QVariantMap &map)
{
	CourseDef ret {
		.id = map.value(QStringLiteral("id")).toInt(),
		.name = map.value(QStringLiteral("name")).toString(),
		.length = map.value(QStringLiteral("length")).toInt(),
		.climb = map.value(QStringLiteral("climb")).toInt(),
		.startCode = CodeDef::fromVariantMap(map.value(QStringLiteral("startCode")).toMap()),
		.codes = {},
		.finishCode = CodeDef::fromVariantMap(map.value(QStringLiteral("finishCode")).toMap()),
	};
	for (const auto &v : map.value(QStringLiteral("codes")).toList()) {
		ret.codes << CodeDef::fromVariantMap(v.toMap());
	}
	return ret;
}

QVariantMap CourseDef::toVariantMap() const
{
	QVariantList code_list;
	for (const auto &cd : codes) {
		code_list << cd.toVariantMap();
	}
	return {
		{QStringLiteral("id"), id},
		{QStringLiteral("name"), name},
		{QStringLiteral("length"), length},
		{QStringLiteral("climb"), climb},
		{QStringLiteral("startCode"), startCode.toVariantMap()},
		{QStringLiteral("codes"), code_list},
		{QStringLiteral("finishCode"), finishCode.toVariantMap()},
	};
}

} // namespace quickevent::core
