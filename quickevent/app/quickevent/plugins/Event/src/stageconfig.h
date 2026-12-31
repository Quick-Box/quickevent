#pragma once

#include <siut/sipunch.h>

#include <QDateTime>
#include <QList>
#include <QString>
#include <QVariantMap>
#include <vector>

namespace Event {

struct StartSlotConfig
{
	static StartSlotConfig fromVariantMap(const QVariantMap &map);
	QVariantMap toVariantMap() const;

	int startOffset = 0;
	bool ignoreClassClashCheck = false;
	bool locked = false;
};

struct DrawingConfig
{
	static DrawingConfig fromString(const QString& str);
	static DrawingConfig fromVariantMap(const QVariantMap &map);
	QVariantMap toVariantMap() const;
	const StartSlotConfig &startSlotConfig(int index) const;
	StartSlotConfig startSlotConfig(int index, const QString &start_code) const;
	void setStartSlots(const QString &start_code, const std::vector<StartSlotConfig> &slots_vec);
	std::vector<StartSlotConfig> startSlots;
	QVariantMap startLayouts;
};

// codes of radio start, finish and check stations, saved as one JSON value {"start": [...], "finish": [...], "check": [...]}
struct StationCodes
{
	static StationCodes fromVariant(const QVariant &v);
	QVariantMap toVariantMap() const;

	// codes separated by comma or space, invalid items are ignored
	static QList<int> parseCodes(const QString &codes);
	static QString codesToString(const QList<int> &codes);
	// station type of the code, Unknown if the code is not in any of the lists
	siut::SIPunch::StationType stationType(int code) const;

	bool operator==(const StationCodes &) const = default;

	QList<int> start;
	QList<int> finish;
	QList<int> check;
};

struct StageConfig
{
	static StageConfig fromVariantMap(const QVariantMap &map);
	QVariantMap toVariantMap() const;

	QDateTime startDateTime;
	bool useAllMaps = false;
	DrawingConfig drawingConfig;
	StationCodes stationCodes;
};

} // namespace Event
