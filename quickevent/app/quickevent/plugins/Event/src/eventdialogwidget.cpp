#include "eventdialogwidget.h"
#include "ui_eventdialogwidget.h"

#include <qf/core/collator.h>
#include <qf/gui/dialogs/messagebox.h>

#include <QDateTimeEdit>
#include <QHeaderView>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QTableWidget>

#include <algorithm>

namespace {
enum StationCodesColumn {StationCodesStage = 0, StationCodesStart, StationCodesFinish, StationCodesCheck, StationCodesRadio, StationCodesOutOfOrder, StationCodesAlt};
}

EventDialogWidget::EventDialogWidget(QWidget *parent) :
	Super(parent),
	ui(new Ui::EventDialogWidget)
{
	setPersistentSettingsId("EventDialogWidget");
	ui->setupUi(this);

	setWindowTitle(tr("Edit event"));

	ui->stageStartTimesTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	ui->stageStartTimesTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	ui->stageStartTimesTable->verticalHeader()->hide();

	ui->stationCodesTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	ui->stationCodesTable->horizontalHeader()->setSectionResizeMode(StationCodesStage, QHeaderView::ResizeToContents);
	ui->stationCodesTable->verticalHeader()->hide();

	connect(ui->ed_stageCount, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int stage_count) {
		ui->pointResultsBestResultsCount->setMaximum(stage_count - 1);
		const auto params = saveParams();
		updateStageStartTimeEditors(params);
		updateStationCodesEditors(params);
	});
	ui->pointResultsBestResultsCount->setMaximum(ui->ed_stageCount->value() - 1);

	connect(ui->ed_iofRace, &QAbstractButton::toggled, ui->frameIofRace, &QWidget::setVisible);
	ui->frameIofRace->hide();

	connect(ui->ed_orisRace, &QAbstractButton::toggled, ui->frameOrisRace, &QWidget::setVisible);
	ui->frameOrisRace->hide();

	using S = Event::EventConfig::Sport;
	for (S sport : {S::OB, S::LOB, S::MTBO, S::TRAIL})
		ui->cbxSportId->addItem(sportName(static_cast<int>(sport)), static_cast<int>(sport));

	using D = Event::EventConfig::Discipline;
	for (D disc : {D::LongDistance, D::ShortDistance, D::UltralongDistance,
		 D::Sprint, D::Relays, D::Teams, D::FreeOrder,
		 D::NightRace, D::SprintRelays, D::KnocOutSprint,
		 D::TempO, D::MultiStages, D::Indoor, D::MassStart}) {
		ui->cbxDisciplineId->addItem(disciplineName(static_cast<int>(disc)),
									 static_cast<int>(disc));
	}

	QRegularExpression rx("[a-z][a-z0-9_]*"); // PostgreSQL schema must start with small letter and it may contain small letters, digits and underscores only.
	QValidator *validator = new QRegularExpressionValidator(rx, this);
	ui->ed_eventId->setValidator(validator);
}

EventDialogWidget::~EventDialogWidget()
{
	delete ui;
}

void EventDialogWidget::setEventId(const QString &event_id)
{
	QByteArray la = qf::core::Collator::toAscii7(QLocale::Czech, event_id, true);
	ui->ed_eventId->setText(QString::fromUtf8(la));
}

QString EventDialogWidget::eventId() const
{
	QString event_id = ui->ed_eventId->text();
	QByteArray la = qf::core::Collator::toAscii7(QLocale::Czech, event_id, true);
	return QString::fromUtf8(la);
}

void EventDialogWidget::setEventIdEditable(bool b)
{
	ui->ed_eventId->setReadOnly(!b);
}

void EventDialogWidget::updateStageStartTimeEditors(const EventDialogWidget::Params &params)
{
	QDateTime event_start(params.eventConfig.date, params.eventConfig.time);

	QTableWidget *table = ui->stageStartTimesTable;
	table->setRowCount(params.eventConfig.stageCount);
	for(int row = 0; row < params.eventConfig.stageCount; ++row) {
		auto stage_id = row + 1;
		auto *stage_item = new QTableWidgetItem(QString::number(stage_id));
		stage_item->setTextAlignment(Qt::AlignCenter);
		table->setItem(row, 0, stage_item);

		auto stage_start = params.stageStarts.value(row, event_start.addDays(row));
		auto *editor = new QDateTimeEdit(stage_start);
		editor->setCalendarPopup(true);
		editor->setDisplayFormat(QStringLiteral("dd.MM.yyyy HH:mm:ss"));
		table->setCellWidget(row, 1, editor);
	}
	table->resizeRowsToContents();
	const int visible_row_count = qMin(table->rowCount(), 5);
	int height = table->horizontalHeader()->height() + 2 * table->frameWidth();
	for(int row = 0; row < visible_row_count; ++row) {
		height += table->rowHeight(row);
	}
	table->setFixedHeight(height);
}

void EventDialogWidget::updateStationCodesEditors(const EventDialogWidget::Params &params)
{
	QTableWidget *table = ui->stationCodesTable;
	table->setRowCount(params.eventConfig.stageCount);
	for(int row = 0; row < params.eventConfig.stageCount; ++row) {
		auto *stage_item = new QTableWidgetItem(QStringLiteral("E%1").arg(row + 1));
		stage_item->setTextAlignment(Qt::AlignCenter);
		table->setItem(row, StationCodesStage, stage_item);

		const auto set_text_editor = [table, row](int column, const QString &text, const QString &placeholder, const QString &tool_tip) {
			auto *editor = new QLineEdit(text);
			editor->setPlaceholderText(placeholder);
			editor->setToolTip(tool_tip);
			table->setCellWidget(row, column, editor);
		};
		const auto set_editor = [set_text_editor](int column, const QList<int> &codes, const QString &tool_tip) {
			set_text_editor(column, Event::StationCodes::codesToString(codes), tr("e.g. 2, 5"), tool_tip);
		};
		const auto station_codes = params.stationCodes.value(row);
		set_editor(StationCodesStart, station_codes.start, tr("Radio punches of these codes are saved as start S1."));
		set_editor(StationCodesFinish, station_codes.finish, tr("Radio punches of these codes are saved as finish."));
		set_editor(StationCodesCheck, station_codes.check, tr("Radio punches of these codes set the run check time, they are not saved as punches."));
		set_editor(StationCodesRadio, station_codes.radio, tr("Course controls with radio, they are used by online results and speaker."));
		set_editor(StationCodesOutOfOrder, station_codes.outOfOrder, tr("Course controls out of order, missing punch is not an error."));
		set_text_editor(StationCodesAlt, Event::StationCodes::altCodesToString(station_codes.alt), tr("e.g. 131=31")
				, tr("Stations replacing course controls. 131=31 means that punch of station 131 is accepted as control 31."));
	}
	table->resizeRowsToContents();
}

void EventDialogWidget::loadParams(const EventDialogWidget::Params &params)
{
	ui->ed_name->setText(params.eventConfig.name);
	ui->ed_date->setDate(params.eventConfig.date.isValid() ? params.eventConfig.date : QDate::currentDate());
	if(params.eventConfig.time.isValid()) {
		ui->ed_time->setTime(params.eventConfig.time);
	}
	{
		const QSignalBlocker blocker(ui->ed_stageCount);
		ui->ed_stageCount->setValue(params.eventConfig.stageCount);
	}
	ui->pointResultsBestResultsCount->setMaximum(ui->ed_stageCount->value() - 1);
	updateStageStartTimeEditors(params);
	updateStationCodesEditors(params);
	m_loadedStationCodes = params.stationCodes;

	ui->ed_description->setText(params.eventConfig.description);
	ui->ed_place->setText(params.eventConfig.place);
	ui->ed_mainReferee->setText(params.eventConfig.mainReferee);
	ui->ed_director->setText(params.eventConfig.director);
	ui->ed_handicapLength->setValue(params.eventConfig.handicapLength);
	if(auto ix = ui->cbxSportId->findData(params.eventConfig.sportId); ix < 0)
		ui->cbxSportId->setCurrentIndex(0);
	else
		ui->cbxSportId->setCurrentIndex(ix);
	if(auto ix = ui->cbxDisciplineId->findData(params.eventConfig.disciplineId); ix < 0)
		ui->cbxDisciplineId->setCurrentIndex(0);
	else
		ui->cbxDisciplineId->setCurrentIndex(ix);
	ui->ed_orisImportId->setText(params.eventConfig.importId > 0 ? QString::number(params.eventConfig.importId) : QString());
	ui->ed_orisRace->setChecked(params.eventConfig.importId > 0);
	ui->ed_orisEventKey->setText(params.eventConfig.orisEventKey);
	ui->ed_cardChecCheckTimeSec->setValue(params.eventConfig.cardCheckTimeSec);
	ui->ed_iofRace->setChecked(params.eventConfig.iofRace);
	ui->ed_xmlRaceNumber->setValue(params.eventConfig.iofXmlRaceNumber);

	ui->pointResultsMaxPoints->setValue(std::max(params.eventConfig.pointResultsMaxPoints, 1000));
	ui->pointResultsBestResultsCount->setValue(std::max(params.eventConfig.pointResultsBestResultsCount, 0));

	ui->cbxTimePrec->setCurrentIndex(static_cast<int>(params.eventConfig.timeMeasurementPrecision));

	ui->edStartGateTolerance->setValue(std::max(params.eventConfig.startGateToleranceMs, 3000));
	ui->edFinishGateTolerance->setValue(std::max(params.eventConfig.finishGateToleranceMs, 2000));
}

EventDialogWidget::Params EventDialogWidget::saveParams()
{
	EventDialogWidget::Params params;
	params.eventConfig.stageCount = ui->ed_stageCount->value();
	for(int row = 0; row < ui->stageStartTimesTable->rowCount(); ++row) {
		if(auto *editor = qobject_cast<QDateTimeEdit *>(ui->stageStartTimesTable->cellWidget(row, 1))) {
			params.stageStarts << editor->dateTime();
		}
	}
	params.eventConfig.name = ui->ed_name->text();
	params.eventConfig.date = ui->ed_date->date();
	params.eventConfig.time = ui->ed_time->time();
	params.eventConfig.description = ui->ed_description->text();
	params.eventConfig.place = ui->ed_place->text();
	params.eventConfig.mainReferee = ui->ed_mainReferee->text();
	params.eventConfig.director = ui->ed_director->text();
	params.eventConfig.handicapLength = ui->ed_handicapLength->value();
	params.eventConfig.sportId = ui->cbxSportId->currentData().isNull()
		? static_cast<int>(Event::EventConfig::Sport::OB)
		: ui->cbxSportId->currentData().toInt();
	params.eventConfig.disciplineId = ui->cbxDisciplineId->currentIndex() <= 0
		? static_cast<int>(Event::EventConfig::Discipline::LongDistance)
		: ui->cbxDisciplineId->currentData().toInt();
	params.eventConfig.importId = ui->ed_orisImportId->text().toInt();
	params.eventConfig.orisEventKey = ui->ed_orisEventKey->text();
	params.eventConfig.cardCheckTimeSec = ui->ed_cardChecCheckTimeSec->value();
	params.eventConfig.iofRace = ui->ed_iofRace->isChecked();
	params.eventConfig.iofXmlRaceNumber = ui->ed_xmlRaceNumber->value();

	params.eventConfig.pointResultsMaxPoints = ui->pointResultsMaxPoints->value();
	params.eventConfig.pointResultsBestResultsCount = ui->pointResultsBestResultsCount->value();

	params.eventConfig.timeMeasurementPrecision = static_cast<Event::EventConfig::TimeMeasurementPrecision>(ui->cbxTimePrec->currentIndex());

	params.eventConfig.startGateToleranceMs = ui->edStartGateTolerance->value();
	params.eventConfig.finishGateToleranceMs = ui->edFinishGateTolerance->value();

	const auto station_codes = [this](int row, int column) {
		auto *editor = qobject_cast<QLineEdit *>(ui->stationCodesTable->cellWidget(row, column));
		// invalid codes are dropped
		return editor ? Event::StationCodes::parseCodes(editor->text()) : QList<int>();
	};
	for(int row = 0; row < ui->stationCodesTable->rowCount(); ++row) {
		auto *alt_editor = qobject_cast<QLineEdit *>(ui->stationCodesTable->cellWidget(row, StationCodesAlt));
		params.stationCodes << Event::StationCodes {
			.start = station_codes(row, StationCodesStart),
			.finish = station_codes(row, StationCodesFinish),
			.check = station_codes(row, StationCodesCheck),
			.radio = station_codes(row, StationCodesRadio),
			.outOfOrder = station_codes(row, StationCodesOutOfOrder),
			.alt = alt_editor ? Event::StationCodes::parseAltCodes(alt_editor->text()).value_or(QMap<int, int>()) : QMap<int, int>(),
		};
	}
	return params;
}

bool EventDialogWidget::acceptDialogDone(int result)
{
	if (result == QDialog::Accepted && !checkStationCodes()) {
		return false;
	}
	return Super::acceptDialogDone(result);
}

bool EventDialogWidget::checkStationCodes()
{
	static const QRegularExpression rx_codes(QStringLiteral("^[0-9,;\\s]*$"));
	const QTableWidget *table = ui->stationCodesTable;
	for (int row = 0; row < table->rowCount(); ++row) {
		for (int column = StationCodesStart; column <= StationCodesAlt; ++column) {
			auto *editor = qobject_cast<QLineEdit *>(table->cellWidget(row, column));
			if (!editor) {
				continue;
			}
			const bool is_valid = column == StationCodesAlt
					? Event::StationCodes::parseAltCodes(editor->text()).has_value()
					: rx_codes.match(editor->text()).hasMatch();
			if (!is_valid) {
				ui->tabWidget->setCurrentWidget(ui->tabRadio);
				editor->setFocus();
				qf::gui::dialogs::MessageBox::showError(this, tr("Invalid station codes in stage E%1, column %2: %3")
						.arg(row + 1).arg(table->horizontalHeaderItem(column)->text(), editor->text()));
				return false;
			}
		}
	}
	if (m_knownCourseCodes.isEmpty()) {
		return true;
	}
	QStringList unknown_codes;
	const auto station_codes = saveParams().stationCodes;
	for (int i = 0; i < station_codes.size(); ++i) {
		const auto &codes = station_codes[i];
		if (codes == m_loadedStationCodes.value(i)) {
			continue;
		}
		QSet<int> unknown;
		for (int code : codes.radio + codes.outOfOrder + codes.alt.values()) {
			if (!m_knownCourseCodes.contains(code)) {
				unknown << code;
			}
		}
		if (!unknown.isEmpty()) {
			QList<int> sorted = unknown.values();
			std::sort(sorted.begin(), sorted.end());
			unknown_codes << QStringLiteral("E%1: %2").arg(i + 1).arg(Event::StationCodes::codesToString(sorted));
		}
	}
	if (unknown_codes.isEmpty()) {
		return true;
	}
	return qf::gui::dialogs::MessageBox::askYesNo(this, tr("These radio, out of order or alt control codes do not exist in this event:\n%1\n\nSave them anyway?")
			.arg(unknown_codes.join('\n')), false);
}

QString EventDialogWidget::disciplineName(int disc_id)
{
	using D = Event::EventConfig::Discipline;
	switch (static_cast<D>(disc_id)) {
	case D::LongDistance:      return tr("Long distance");
	case D::ShortDistance:     return tr("Middle distance");
	case D::UltralongDistance: return tr("Ultralong distance");
	case D::Sprint:            return tr("Sprint");
	case D::Relays:            return tr("Relays");
	case D::Teams:             return tr("Teams");
	case D::FreeOrder:         return tr("Free order");
	case D::NightRace:         return tr("Night");
	case D::SprintRelays:      return tr("Sprint relays");
	case D::KnocOutSprint:     return tr("Knock-out sprint");
	case D::TempO:             return tr("TempO");
	case D::MultiStages:       return tr("Multi stages");
	case D::MassStart:         return tr("Mass start");
	case D::Indoor:            return tr("Indoor");
	}
	return {};
}

QString EventDialogWidget::sportName(int sport_id)
{
	using S = Event::EventConfig::Sport;
	switch (static_cast<S>(sport_id)) {
	case S::OB:    return QStringLiteral("OB");
	case S::LOB:   return QStringLiteral("LOB");
	case S::MTBO:  return QStringLiteral("MTBO");
	case S::TRAIL: return QStringLiteral("TRAIL");
	}
	return {};
}
