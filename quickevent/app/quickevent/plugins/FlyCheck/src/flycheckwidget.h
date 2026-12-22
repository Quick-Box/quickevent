#pragma once

#include "flychecks.h"

#include <QDateTime>
#include <QFrame>

class PartWidget;
class QComboBox;
class QLabel;

namespace qf::gui { class TableView; }

namespace FlyCheck {

class FindingsModel;

class FlyCheckWidget : public QFrame
{
	Q_OBJECT
	using Super = QFrame;
public:
	explicit FlyCheckWidget(QWidget *parent = nullptr);

	void settleDownInPartWidget(::PartWidget *part_widget) const;
private:
	void clear();
	void setSummary(const QString &errors, const QString &warnings);
	void updateLastCheckLabel();
	static QString legendHtml();
	void onDoubleClicked(const QModelIndex &index);
	void onCustomContextMenuRequest(const QPoint &pos);
private:
	FindingsModel *m_model = nullptr;
	qf::gui::TableView *m_tableView = nullptr;
	QLabel *m_lblSummary = nullptr;
	QLabel *m_lblLastCheck = nullptr;
	QLabel *m_lblRunHint = nullptr;
	QComboBox *m_cbxSeverity = nullptr;
	QDateTime m_lastCheck;
	QList<Finding> m_findings;
};

}
