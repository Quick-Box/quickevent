#ifndef SIUT_SIPUNCH_H
#define SIUT_SIPUNCH_H

#include <siut/siutglobal.h>

#include <QByteArray>
#include <QVariantMap>

namespace siut {

struct SIUT_DECL_EXPORT SIPunch
{
	enum DayOfWeek {Sunday = 0, Monday, Tuesday, Wednesday, Thursday, Friday, Saturday};
	// mode of the station which made the punch, it is not a part of the SI punch record,
	// Unknown if the punch source cannot tell it
	enum class StationType {Unknown = 0, Control, Start, Finish, Check, Clear};

	int cardNumber = 0;
	int code = 0;
	int time = 0;
	int msec = 0;
	bool pmFlag = false;
	int dayOfWeek = 0;
	int weekCnt = 0;
	StationType stationType = StationType::Unknown;

	SIPunch() = default;
	SIPunch(int code, int time);
	SIPunch(const QByteArray &card_data, int ix);

	static SIPunch fromVariantMap(const QVariantMap &m);
	QVariantMap toVariantMap() const;

	bool operator==(const SIPunch &other) const;

	static unsigned getUnsigned(const QByteArray &ba, int ix, int byte_cnt = 2);
};

} // namespace siut

#endif // SIPUNCH_H
