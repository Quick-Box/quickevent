#pragma once

#include <QList>
#include <QString>
#include <QStringList>

struct ImportCourseDef
{
	QString name;
	int length = 0;
	int climb = 0;
	QStringList classes = {};
	QList<int> codes = {}; // including start and finish if they are imported
};
