#include "ganttruler.h"
#include "ganttscene.h"
#include "ganttitem.h"
#include "startslotitem.h"

#include <qf/gui/style.h>

#include <QPainter>
#include <QPalette>

using namespace drawing;

GanttRuler::GanttRuler(QGraphicsItem *parent)
	: Super(parent), IGanttItem(this)
{
	setPen(QApplication::palette().color(QPalette::Text));

}

void GanttRuler::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
	Super::paint(painter, option, widget);
	const int duration = pxToMin(rect().width());
	const int big_tick_length_min = 10;
	const int min_tick_px = minToPx(1);
	const int du = ganttScene()->displayUnit();
	const int tick_h = du / 3;

	// Count competitors (with vacants) across all
	// categories currently displayed in the selected start.
	QMap<int, int> competitorsPerMinute;
	int max_count = 0;
	for (int slot_ix = 0; slot_ix < ganttItem()->startSlotItemCount(); ++slot_ix) {
		StartSlotItem *slot = ganttItem()->startSlotItemAt(slot_ix);
		for (int class_ix = 0; class_ix < slot->classItemCount(); ++class_ix) {
			const auto &item = slot->classItemAt(class_ix);
			const auto runners = item->runsAndVacantCount();
			const auto interval = item->data().startIntervalMin();
			const auto start_time = item->data().startTimeMin();
			for (int runner_ix = 0; runner_ix < runners; ++runner_ix) {
				const auto minute = start_time + runner_ix * interval;
				max_count = qMax(max_count, ++competitorsPerMinute[minute]);
			}
		}
	}

	// Upper band: the original minute ruler
	QPen p(QApplication::palette().color(QPalette::Text));
	painter->setPen(p);
	for (int i = 0; i <= duration; ++i) {
		QPoint p1(i * min_tick_px, -4.80 * du);
		QPoint p2(p1);
		if(i % big_tick_length_min) {
			p2.setY(p1.y() - tick_h);
		}
		else {
			p2.setY(p1.y() - tick_h * 3);
			QString s = QString::number(i);
			QRectF r = painter->boundingRect(0, 0, 0, 0, Qt::TextDontClip, s);
			r.moveLeft(p1.x() - (r.width() / 2));
			r.moveTop(rect().top());
			//qfInfo() << s << r.left() << r.top() << r.width() << r.height();
			painter->drawText(r, s);
		}
		painter->drawLine(p1, p2);
	}

	// Lower band: count labels in a top row and columns below.
	const QRectF frame(0, -4.70 * du, rect().width(), 4.70 * du);
	painter->drawRect(frame);

	const QColor even_color = qf::gui::isDarkTheme() ? QColor(105, 105, 220) : QColor(64, 64, 160);
	const QColor odd_color = qf::gui::isDarkTheme() ? QColor(105, 220, 105) : QColor(64, 160, 64);
	const qreal label_top = frame.top() + 0.08 * du;
	const qreal label_height = 2 * du;
	const qreal chart_top = label_top + label_height + 0.10 * du;
	const qreal chart_bottom = frame.bottom() - 0.20 * du;
	const qreal chart_height = qMax<qreal>(0, chart_bottom - chart_top);
	const qreal bar_width = qMax(1.0, min_tick_px * 0.62);
	QFont count_font = painter->font();
	count_font.setPointSizeF(qMax(5.0, count_font.pointSizeF() * 0.72));
	painter->setFont(count_font);
	const QFontMetricsF fm(count_font);
	for (int minute = 0; minute < duration; ++minute) {
		const int count = competitorsPerMinute.value(minute, 0);
		const qreal x = minute * min_tick_px + min_tick_px / 2.0;
		const QColor minute_color = (minute % 2 == 0) ? even_color : odd_color;

		const QString label = QString::number(count);
		QRectF label_rect(0, 0, qMax<qreal>(min_tick_px, fm.horizontalAdvance(label) + 2), label_height);
		label_rect.moveCenter(QPointF(x, label_top + label_height / 2.0));
		painter->setPen(QApplication::palette().color(QPalette::Text));
		painter->drawText(label_rect, Qt::AlignCenter, label);

		if (count > 0 && max_count > 0) {
			const qreal h = chart_height * count / max_count;
			const QRectF bar(x - bar_width / 2.0, chart_bottom - h, bar_width, h);
			painter->fillRect(bar, minute_color);
		}
	}
}
