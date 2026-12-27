#include "eventconfig.h"

#include <qf/core/utils.h>

#include <QRegularExpression>

namespace Event {

std::optional<EventConfig::Discipline> EventConfig::disciplineFromInt(int i)
{
	switch (static_cast<Discipline>(i)) {
	case Discipline::LongDistance: return Discipline::LongDistance;
	case Discipline::ShortDistance: return Discipline::ShortDistance;
	case Discipline::Sprint: return Discipline::Sprint;
	case Discipline::Relays: return Discipline::Relays;
	case Discipline::Teams: return Discipline::Teams;
	case Discipline::NightRace: return Discipline::NightRace;
	case Discipline::SprintRelays: return Discipline::SprintRelays;
	case Discipline::UltralongDistance: return Discipline::UltralongDistance;
	case Discipline::FreeOrder: return Discipline::FreeOrder;
	case Discipline::KnocOutSprint: return Discipline::KnocOutSprint;
	case Discipline::TempO: return Discipline::TempO;
	case Discipline::MultiStages: return Discipline::MultiStages;
	case Discipline::MassStart: return Discipline::MassStart;
	case Discipline::Indoor: return Discipline::Indoor;
	}
	return {};
}

EventConfig EventConfig::fromVariantMap(const QVariantMap &values)
{
	EventConfig data;
	data.stageCount = values.value("stageCount", 1).toInt();
	data.name = values.value("name").toString();
	data.date = values.value("date").toDate();
	data.time = values.value("time").toTime();
	data.description = values.value("description").toString();
	data.place = values.value("place").toString();
	data.mainReferee = values.value("mainReferee").toString();
	data.director = values.value("director").toString();
	data.handicapLength = values.value("handicapLength").toInt();
	data.sportId = values.value("sportId").toInt();
	data.disciplineId = values.value("disciplineId").toInt();
	data.importId = values.value("importId").toInt();
	data.orisEventKey = values.value("orisEventKey").toString();
	data.cardCheckTimeSec = values.value("cardChechCheckTimeSec").toInt();
	data.iofRace = values.value("iofRace").toBool();
	data.iofXmlRaceNumber = values.value("iofXmlRaceNumber").toInt();

	data.pointResultsMaxPoints = values.value("pointResultsMaxPoints", 1000).toInt();
	data.pointResultsBestResultsCount = values.value("pointResultsBestResultsCount", 0).toInt();

	data.startGateToleranceMs = values.value("startGateToleranceMs", 3000).toInt();
	data.finishGateToleranceMs = values.value("finishGateToleranceMs", 2000).toInt();

	data.timeMeasurementPrecision = static_cast<TimeMeasurementPrecision>(values.value("timeMeasurementPrecision", 0).toInt());

	data.stationCodes = StationCodes::fromVariant(values.value("stationCodes"));

	data.currentStageId = values.value("currentStageId", 1).toInt();
	return data;
}

std::optional<int> EventConfig::maximumCardCheckAdvanceSec() const
{
	if(auto sec = cardCheckTimeSec; sec > 0)
		return sec;
	return {};
}

bool EventConfig::isRelays() const
{
	return disciplineId == 5 || disciplineId == 6 || disciplineId == 15;
}

QList<int> EventConfig::parseStationCodes(const QString &codes)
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

QString EventConfig::stationCodesToString(const QList<int> &codes)
{
	QStringList ret;
	for (int code : codes) {
		ret << QString::number(code);
	}
	return ret.join(QStringLiteral(", "));
}

siut::SIPunch::StationType EventConfig::stationType(int code) const
{
	using StationType = siut::SIPunch::StationType;
	if (stationCodes.start.contains(code)) {
		return StationType::Start;
	}
	if (stationCodes.finish.contains(code)) {
		return StationType::Finish;
	}
	if (stationCodes.check.contains(code)) {
		return StationType::Check;
	}
	return StationType::Unknown;
}

EventConfig::StationCodes EventConfig::StationCodes::fromVariant(const QVariant &v)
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
	return {.start = codes("start"), .finish = codes("finish"), .check = codes("check")};
}

QVariantMap EventConfig::StationCodes::toVariantMap() const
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
	return ret;
}

QVariantMap EventConfig::toVariantMap() const
{
	QVariantMap values;
	values.insert("stageCount", stageCount);
	values.insert("name", name);
	values.insert("date", date);
	values.insert("time", time);
	values.insert("description", description);
	values.insert("place", place);
	values.insert("mainReferee", mainReferee);
	values.insert("director", director);
	values.insert("handicapLength", handicapLength);
	values.insert("sportId", sportId);
	values.insert("disciplineId", disciplineId);
	values.insert("importId", importId);
	values.insert("orisEventKey", orisEventKey);
	values.insert("cardChechCheckTimeSec", cardCheckTimeSec);
	values.insert("iofRace", iofRace);
	values.insert("iofXmlRaceNumber", iofXmlRaceNumber);

	values.insert("pointResultsMaxPoints", pointResultsMaxPoints);
	values.insert("pointResultsBestResultsCount", pointResultsBestResultsCount);

	values.insert("startGateToleranceMs", startGateToleranceMs);
	values.insert("finishGateToleranceMs", finishGateToleranceMs);

	values.insert("timeMeasurementPrecision", static_cast<int>(timeMeasurementPrecision));

	values.insert("stationCodes", stationCodes.toVariantMap());

	values.insert("currentStageId", currentStageId);
	return values;
}

}
