#ifndef EVENTDIALOGWIDGET_H
#define EVENTDIALOGWIDGET_H

#include "eventconfig.h"
#include "stageconfig.h"

#include <qdatetime.h>
#include <QSet>
#include <qf/gui/framework/dialogwidget.h>

namespace Ui {
class EventDialogWidget;
}

class EventDialogWidget : public qf::gui::framework::DialogWidget
{
	Q_OBJECT

	using Super = qf::gui::framework::DialogWidget;

public:
	struct Params {
		Event::EventConfig eventConfig;
		QList<QDateTime> stageStarts;
		QList<Event::StationCodes> stationCodes; // one item per stage
	};

public:
	explicit EventDialogWidget(QWidget *parent = nullptr);
	~EventDialogWidget() Q_DECL_OVERRIDE;

	void setEventId(const QString &event_id);
	QString eventId() const;
	void setEventIdEditable(bool b);

	void loadParams(const EventDialogWidget::Params &params);
	EventDialogWidget::Params saveParams();
	/// codes used by the course codes check, nothing is checked if they are empty
	void setKnownCourseCodes(const QSet<int> &codes) { m_knownCourseCodes = codes; }
	bool acceptDialogDone(int result) override;

	static QString disciplineName(int disc_id);
	static QString sportName(int sport_id);
private:
	void updateStageStartTimeEditors(const EventDialogWidget::Params &params);
	void updateStationCodesEditors(const EventDialogWidget::Params &params);

	bool checkStationCodes();

	Ui::EventDialogWidget *ui;
	QSet<int> m_knownCourseCodes;
	QList<Event::StationCodes> m_loadedStationCodes;
};

#endif // EVENTDIALOGWIDGET_H
