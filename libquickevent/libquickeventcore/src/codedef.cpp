#include "codedef.h"

#include <QRegularExpression>


namespace quickevent::core {
	
const char *CodeDef::typeToString(CodeDef::Type t)
{
	switch (t) {
	case Type::Start: return "Start";
	case Type::Finish: return "Finish";
	case Type::Control: return "Control";
	case Type::Invalid: break;
	}
	return "Invalid";
}

CodeDef CodeDef::fromVariantMap(const QVariantMap &map)
{
	CodeDef ret {
		.code = map.value(QStringLiteral("code")).toInt(),
		.latitude = map.value(QStringLiteral("latitude")).toDouble(),
		.longitude = map.value(QStringLiteral("longitude")).toDouble(),
		.distance = map.value(QStringLiteral("distance")).toInt(),
		.altCodes = {},
		.outOfOrder = map.value(QStringLiteral("outOfOrder")).toBool(),
	};
	for (const auto &v : map.value(QStringLiteral("altCodes")).toList()) {
		ret.altCodes << v.toInt();
	}
	return ret;
}

QVariantMap CodeDef::toVariantMap() const
{
	QVariantList alt_codes;
	for (int alt_code : altCodes) {
		alt_codes << alt_code;
	}
	return {
		{QStringLiteral("code"), code},
		{QStringLiteral("latitude"), latitude},
		{QStringLiteral("longitude"), longitude},
		{QStringLiteral("distance"), distance},
		{QStringLiteral("altCodes"), alt_codes},
		{QStringLiteral("outOfOrder"), outOfOrder},
	};
}

int CodeDef::codeFromString(const QString &code_str)
{
	const static QRegularExpression rx_start(R"RX(S[A-Za-z]*([1-9][0-9]*)?)RX");
	const static QRegularExpression rx_finish(R"RX(F[A-Za-z]*([1-9][0-9]*)?)RX");
	auto get_code = [](const QRegularExpression &rx, const QString &s) {
#if QT_VERSION_MAJOR >= 6
		QRegularExpressionMatch match = rx.match(s, 0, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
#else
		QRegularExpressionMatch match = rx.match(s, 0, QRegularExpression::NormalMatch, QRegularExpression::AnchoredMatchOption);
#endif
		if(match.hasMatch()) {
			QString ns = match.captured(1);
			if(ns.isNull())
				return 0;
			bool ok;
			int code = ns.toInt(&ok);
			if(!ok)
				QF_EXCEPTION(QString("Invalid special code '%1'").arg(ns));
			return code;
		}
		return -1;
	};
	{
		int code = get_code(rx_start, code_str);
		if(code >= 0)
			return (START_PUNCH_CODE + code);
	}
	{
		int code = get_code(rx_finish, code_str);
		if(code >= 0)
			return (FINISH_PUNCH_CODE + code);
	}
	bool ok;
	int code = code_str.toInt(&ok);
	if(!ok || code < 1)
		QF_EXCEPTION(QString("Invalid control code '%1'").arg(code_str));
	return code;
}

QString CodeDef::codeToString(int code)
{
	if(auto n = codeToStartNumber(code); n.has_value())
		return 'S' + QString::number(n.value());
	if(auto n = codeToFinishNumber(code); n.has_value())
		return 'F' + QString::number(n.value());
	return QString::number(code);
}

CodeDef::Type CodeDef::codeToType(int code)
{
	if(code >= FINISH_PUNCH_CODE)
		return Type::Finish;
	if(code >= START_PUNCH_CODE && code < PUNCH_CODE_MIN)
		return Type::Start;
	if(code >= PUNCH_CODE_MIN && code <= PUNCH_CODE_MAX)
		return Type::Control;
	return Type::Invalid;
}

std::optional<int> CodeDef::codeToStartNumber(int code)
{
	if(CodeDef::codeToType(code) == CodeDef::Type::Start)
		return code - START_PUNCH_CODE;
	return {};
}

int CodeDef::startNumberToCode(int start)
{
	return start + START_PUNCH_CODE;
}


std::optional<int> CodeDef::codeToFinishNumber(int code)
{
	if(CodeDef::codeToType(code) == CodeDef::Type::Finish)
		return code - FINISH_PUNCH_CODE;
	return {};
}

QString CodeDef::toString() const
{
	QString ret;
	ret += "code: " + QString::number(code) + " type: " + typeToString(type());
	ret += " latitude: " + QString("%1").arg(latitude, 0, 'f', 8);
	ret += " longitude: " + QString("%1").arg(longitude, 0, 'f', 8);
	return ret;
}

}
