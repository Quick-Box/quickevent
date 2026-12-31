#include "stageconfig.h"

#include <qf/core/utils.h>
#include <qf/core/log.h>

#include <quickevent/core/codedef.h>

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QRegularExpression>

#include <algorithm>

namespace Event {

StartSlotConfig StartSlotConfig::fromVariantMap(const QVariantMap& map)
{
	StartSlotConfig config;
	config.startOffset = map.value("startOffset", 0).toInt();
	config.ignoreClassClashCheck = map.value("ignoreClassClashCheck").toBool();
	config.locked = map.value("locked").toBool();
	return config;
}

QVariantMap StartSlotConfig::toVariantMap() const
{
	QVariantMap map;
	map["startOffset"] = startOffset;
	map["ignoreClassClashCheck"] = ignoreClassClashCheck;
	map["locked"] = locked;
	return map;
}

DrawingConfig DrawingConfig::fromString(const QString& str)
{
	DrawingConfig config;
	QJsonParseError parseError;
	QJsonDocument doc = QJsonDocument::fromJson(str.toUtf8(), &parseError);
	if (parseError.error == QJsonParseError::NoError) {
		if (doc.isObject()) {
			config = fromVariantMap(doc.object().toVariantMap());
		}
	} else {
		qfWarning() << "Failed to parse drawing config JSON:" << parseError.errorString();
	}
	return config;
}

DrawingConfig DrawingConfig::fromVariantMap(const QVariantMap& map)
{
	DrawingConfig config;
	const auto lst = map.value("startSlots").toList();
	for (const auto& slot : lst) {
		config.startSlots.push_back(StartSlotConfig::fromVariantMap(slot.toMap()));
	}
	config.startLayouts = map.value("startLayouts").toMap();
	return config;
}

QVariantMap DrawingConfig::toVariantMap() const
{
	QVariantMap map;
	QVariantList lst;
	for (const auto& slot : startSlots) {
		lst.append(slot.toVariantMap());
	}
	map["startSlots"] = lst;
	map["startLayouts"] = startLayouts;
	return map;
}

const StartSlotConfig& DrawingConfig::startSlotConfig(int index) const
{
	if (index < 0 || index >= static_cast<int>(startSlots.size())) {
		static StartSlotConfig defaultSlot;
		return defaultSlot;
	}
	return startSlots[index];
}

namespace {
bool isDefaultStartCode(const QString &start_code)
{
	// legacy start_slots belong to Start 1 (code 11); "S1" and "1" kept for backward compatibility
	return start_code.isEmpty()
		|| start_code == QString::number(quickevent::core::CodeDef::startNumberToCode(1))
		|| start_code == QStringLiteral("S1")
		|| start_code == QStringLiteral("1");
}
}

StartSlotConfig DrawingConfig::startSlotConfig(int index, const QString &start_code) const
{
	if (isDefaultStartCode(start_code)) {
		return startSlotConfig(index);
	}
	const auto start_slots = startLayouts.value(start_code).toList();
	if (index < 0 || index >= start_slots.size()) {
		return StartSlotConfig{};
	}
	return StartSlotConfig::fromVariantMap(start_slots[index].toMap());
}

void DrawingConfig::setStartSlots(const QString &start_code, const std::vector<StartSlotConfig> &slots_vec)
{
	QVariantList list;
	for (const auto &slot : slots_vec) {
		list.append(slot.toVariantMap());
	}
	if (isDefaultStartCode(start_code)) {
		startSlots = slots_vec;
	}
	else {
		startLayouts[start_code] = list;
	}
}

QList<int> StationCodes::parseCodes(const QString &codes)
{
	QList<int> ret;
	for (const auto &s : codes.split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts)) {
		bool ok = false;
		if (int code = s.toInt(&ok); ok && code > 0) {
			ret << code;
		}
	}
	return ret;
}

QString StationCodes::codesToString(const QList<int> &codes)
{
	QStringList ret;
	for (int code : codes) {
		ret << QString::number(code);
	}
	return ret.join(QStringLiteral(", "));
}

siut::SIPunch::StationType StationCodes::stationType(int code) const
{
	using StationType = siut::SIPunch::StationType;
	if (start.contains(code)) {
		return StationType::Start;
	}
	if (finish.contains(code)) {
		return StationType::Finish;
	}
	if (check.contains(code)) {
		return StationType::Check;
	}
	return StationType::Unknown;
}

std::optional<QMap<int, int>> StationCodes::parseAltCodes(const QString &alt_codes)
{
	static const QRegularExpression rx_equals(QStringLiteral("\\s*=\\s*"));
	static const QRegularExpression rx_separator(QStringLiteral("[,;\\s]+"));
	QMap<int, int> ret;
	QString text = alt_codes;
	text.replace(rx_equals, QStringLiteral("="));
	for (const auto &item : text.split(rx_separator, Qt::SkipEmptyParts)) {
		const QStringList codes = item.split('=');
		const int station_code = codes.value(0).toInt();
		const int course_code = codes.value(1).toInt();
		if (codes.size() != 2 || station_code <= 0 || course_code <= 0 || station_code == course_code
				|| ret.value(station_code, course_code) != course_code) {
			return {};
		}
		ret[station_code] = course_code;
	}
	return ret;
}

QString StationCodes::altCodesToString(const QMap<int, int> &alt_codes)
{
	QStringList ret;
	for (const auto &[station_code, course_code] : alt_codes.asKeyValueRange()) {
		ret << QStringLiteral("%1=%2").arg(station_code).arg(course_code);
	}
	return ret.join(QStringLiteral(", "));
}

void StationCodes::setListed(QList<int> &codes, int code, bool is_listed)
{
	codes.removeAll(code);
	if (is_listed) {
		codes << code;
		std::sort(codes.begin(), codes.end());
	}
}

StationCodes StationCodes::fromVariant(const QVariant &v)
{
	// config table value of QVariantMap type is loaded as JSON string
	const QVariantMap m = v.typeId() == QMetaType::QString
			? qf::core::Utils::jsonToQVariant(v.toString()).toMap()
			: v.toMap();
	const auto codes = [&m](const char *key) {
		QList<int> ret;
		for (const auto &c : m.value(QString::fromLatin1(key)).toList()) {
			if (int code = c.toInt(); code > 0) {
				ret << code;
			}
		}
		return ret;
	};
	StationCodes ret {
		.start = codes("start"),
		.finish = codes("finish"),
		.check = codes("check"),
		.radio = codes("radio"),
		.outOfOrder = codes("outOfOrder"),
		.alt = {},
	};
	for (const auto &[station_code, course_code] : m.value(QStringLiteral("alt")).toMap().asKeyValueRange()) {
		if (station_code.toInt() > 0 && course_code.toInt() > 0) {
			ret.alt[station_code.toInt()] = course_code.toInt();
		}
	}
	return ret;
}

QVariantMap StationCodes::toVariantMap() const
{
	QVariantMap ret;
	const auto insert = [&ret](const char *key, const QList<int> &codes) {
		if (!codes.isEmpty()) {
			ret.insert(QString::fromLatin1(key), QVariantList(codes.cbegin(), codes.cend()));
		}
	};
	insert("start", start);
	insert("finish", finish);
	insert("check", check);
	insert("radio", radio);
	insert("outOfOrder", outOfOrder);
	if (!alt.isEmpty()) {
		QVariantMap m;
		for (const auto &[station_code, course_code] : alt.asKeyValueRange()) {
			m[QString::number(station_code)] = course_code;
		}
		ret[QStringLiteral("alt")] = m;
	}
	return ret;
}

StageConfig StageConfig::fromVariantMap(const QVariantMap& map)
{
	StageConfig config;
	config.startDateTime = map.value("startDateTime").toDateTime();
	config.useAllMaps = map.value("useAllMaps").toBool();
	auto v = map.value("drawingConfig");
	if (v.userType() == QMetaType::QVariantMap) {
		config.drawingConfig = DrawingConfig::fromVariantMap(v.toMap());
	}
	else if (v.userType() == QMetaType::QString) {
		config.drawingConfig = DrawingConfig::fromString(v.toString());
	}
	config.stationCodes = StationCodes::fromVariant(map.value("stationCodes"));
	return config;
}

QVariantMap StageConfig::toVariantMap() const
{
	QVariantMap map;
	map["startDateTime"] = startDateTime;
	map["useAllMaps"] = useAllMaps;
	map["drawingConfig"] = drawingConfig.toVariantMap();
	map["stationCodes"] = stationCodes.toVariantMap();
	return map;
}

}
