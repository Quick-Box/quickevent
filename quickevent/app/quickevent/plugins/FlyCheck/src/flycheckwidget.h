#pragma once

#include <QDateTime>
#include <QFrame>

class PartWidget;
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

	void settleDownInPartWidget(::PartWidget *part_widget);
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
	QDateTime m_lastCheck;
};

}
