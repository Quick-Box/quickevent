#pragma once

#include <QDialog>

class QTextBrowser;

namespace Core {

class ShortcutsDialog : public QDialog
{
	Q_OBJECT
private:
	typedef QDialog Super;
public:
	explicit ShortcutsDialog(QWidget *parent = nullptr);
private:
	struct Row
	{
		QString module;
		QString keys;
		QString action;
	};
	QString rowsHtml(const QString &filter) const;
private:
	QList<Row> m_rows;
	QTextBrowser *m_browser = nullptr;
};

}
