#pragma once

#include "quickeventcoreglobal.h"

#include <qf/core/utils.h>

#include <QList>
#include <QString>
#include <QVariantMap>

#include <optional>

namespace quickevent {
namespace core {
	
// Only functions are exported, not the whole struct. MinGW would import the constexpr members
// from the DLL, but it does not emit them there, so binding them to a reference fails to link.
struct CodeDef
{
	enum class Type {Invalid, Start, Finish, Control};

	static constexpr int START_PUNCH_CODE = 10;
	static constexpr int FINISH_PUNCH_CODE = 900;
	static constexpr int PUNCH_CODE_MIN = 30;
	static constexpr int PUNCH_CODE_MAX = FINISH_PUNCH_CODE - 1;

	int code = 0;
	double latitude = 0;
	double longitude = 0;
	int distance = 0; // from the previous control in meters
	QList<int> altCodes = {}; // station codes accepted instead of the code
	bool outOfOrder = false; // missing punch is not an error

	QUICKEVENTCORE_DECL_EXPORT static CodeDef fromVariantMap(const QVariantMap &map);
	QUICKEVENTCORE_DECL_EXPORT QVariantMap toVariantMap() const;

	Type type() const { return codeToType(code); }
	QUICKEVENTCORE_DECL_EXPORT static const char* typeToString(Type t);

	QUICKEVENTCORE_DECL_EXPORT static int codeFromString(const QString &code_str);
	QUICKEVENTCORE_DECL_EXPORT static QString codeToString(int code);
	QUICKEVENTCORE_DECL_EXPORT static Type codeToType(int code);
	QUICKEVENTCORE_DECL_EXPORT static std::optional<int> codeToStartNumber(int code);
	QUICKEVENTCORE_DECL_EXPORT static std::optional<int> codeToFinishNumber(int code);
	QUICKEVENTCORE_DECL_EXPORT static int startNumberToCode(int start);

	QUICKEVENTCORE_DECL_EXPORT QString toString() const;
};

}}
