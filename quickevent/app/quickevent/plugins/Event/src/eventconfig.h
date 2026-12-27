#pragma once

#include <quickevent/core/og/timems.h>

#include <siut/sipunch.h>

#include <QDate>
#include <QList>
#include <QMap>
#include <QString>
#include <QTime>
#include <QVariantMap>

namespace Event {

struct EventConfig
{
	enum class Sport {OB = 1, LOB, MTBO, TRAIL};
	enum class Discipline {LongDistance = 1,
						   ShortDistance = 2,
						   Sprint = 3,
						   UltralongDistance = 4,
						   Relays = 5,
						   Teams = 6,
						   FreeOrder = 7,
						   NightRace = 9,
						   TempO = 11,
						   MultiStages = 13,
						   MassStart = 14,
						   SprintRelays = 15,
						   KnocOutSprint = 16,
						   Indoor = 19,
						  };

	using TimeMeasurementPrecision = quickevent::core::og::TimeMeasurementPrecision;

	static std::optional<Discipline> disciplineFromInt(int i);

	bool isHandicap() const {return handicapLength > 0;}
	std::optional<int> maximumCardCheckAdvanceSec() const;

	bool isRelays() const;

	// codes separated by comma or space, invalid items are ignored
	static QList<int> parseStationCodes(const QString &codes);
	static QString stationCodesToString(const QList<int> &codes);
	// station type of the code, Unknown if the code is not in any of the station codes lists
	siut::SIPunch::StationType stationType(int code) const;

	static EventConfig fromVariantMap(const QVariantMap &values);
	QVariantMap toVariantMap() const;

	int stageCount = 1;
	QString name;
	QDate date;
	QTime time;
	QString description;
	QString place;
	QString mainReferee;
	QString director;
	int handicapLength = 0;
	int sportId = 0;
	int disciplineId = 0;
	int importId = 0;
	QString orisEventKey;
	int cardCheckTimeSec = 0;
	bool iofRace = false;
	int iofXmlRaceNumber = 0;

	int pointResultsMaxPoints = 1000;
	int pointResultsBestResultsCount = 0;

	int startGateToleranceMs = 3000;
	int finishGateToleranceMs = 2000;

	TimeMeasurementPrecision timeMeasurementPrecision = TimeMeasurementPrecision::Second;

	// codes of radio start, finish and check stations, saved as one JSON value {"start": [...], "finish": [...], "check": [...]}
	struct StationCodes
	{
		QList<int> start;
		QList<int> finish;
		QList<int> check;

		static StationCodes fromVariant(const QVariant &v);
		QVariantMap toVariantMap() const;
		bool operator==(const StationCodes &) const = default;
	};
	StationCodes stationCodes;

	int currentStageId = 1;
};

}
