#include "reportoptionsdialog.h"
#include "ui_reportoptionsdialog.h"

#include <qf/gui/framework/mainwindow.h>
#include <qf/gui/framework/plugin.h>

#include <qf/core/string.h>
#include <qf/core/assert.h>
#include <qf/core/sql/query.h>

#include <quickevent/core/codedef.h>
#include <quickevent/core/classdef.h>

#include <QSettings>
#include <QShowEvent>
#include <QSqlDatabase>
#include <QTimer>
#include <algorithm>


namespace quickevent::gui {

namespace {
auto persistent_settings_path_prefix = QStringLiteral("ui/MainWindow/");
auto default_persistent_settings_id =  QStringLiteral("reportOptionsDialog");
}

ReportOptionsDialog::ReportOptionsDialog(int max_stage_count, QWidget *parent)
	: QDialog(parent)
	, qf::gui::framework::IPersistentSettings(this)
	, ui(new Ui::ReportOptionsDialog)
{
	ui->setupUi(this);
	ui->edStagesCount->setMaximum(max_stage_count);
	setPersistentSettingsId(default_persistent_settings_id);

	//ui->edFilter->setText("h1%");
	ui->grpStartOptions->setVisible(false);
	ui->lblStartersLineSpacing->setVisible(false);
	ui->edStartersOptionsLineSpacing->setVisible(false);
	ui->grpStages->setVisible(false);
	ui->grpLegs->setVisible(false);
	ui->grpResultOptions->setVisible(false);
	ui->grpStartTimes->setVisible(false);
	ui->grpStartlistOrderBy->setVisible(false);
	ui->grpRelayOptions->setVisible(false);
	ui->btRegExp->setEnabled(QSqlDatabase::database().driverName().endsWith(QLatin1String("PSQL"), Qt::CaseInsensitive));
	// filtered by effective start mode in RunsPlugin, so no Auto item
	using core::ClassDef;
	ui->cbxStartMode->addItem(tr("All"), QString());
	ui->cbxStartMode->addItem(tr("Start list"), ClassDef::startModeToString(ClassDef::StartMode::StartList));
	ui->cbxStartMode->addItem(tr("Mass start"), ClassDef::startModeToString(ClassDef::StartMode::MassStart));
	ui->cbxStartMode->addItem(tr("Pursuit start"), ClassDef::startModeToString(ClassDef::StartMode::PursuitStart));
	ui->cbxStartMode->addItem(tr("Wave start"), ClassDef::startModeToString(ClassDef::StartMode::WaveStart));
	ui->cbxStartMode->addItem(tr("Free start"), ClassDef::startModeToString(ClassDef::StartMode::FreeStart));
	ui->lblStartMode->setVisible(false);
	ui->cbxStartMode->setVisible(false);
	setStartListPrintRegionVisible(false);
	fillRegionComboBox(ui->cbxRegion);

	setCurrentStageId(0);
	connect(ui->btSaveAsDefault, &QPushButton::clicked, this, [this]() {
		savePersistentSettings();
	});
	connect(this, &ReportOptionsDialog::persistentSettingsIdChanged, [this]() {
		loadPersistentSettings();
	});
	connect(ui->btReset, &QPushButton::clicked, this, &ReportOptionsDialog::resetPersistentSettings);

	connect(this, &ReportOptionsDialog::startListOptionsVisibleChanged, ui->grpStartOptions, &QGroupBox::setVisible);
	connect(this, &ReportOptionsDialog::classFilterVisibleChanged, ui->grpClassFilter, &QGroupBox::setVisible);
	connect(this, &ReportOptionsDialog::startersOptionsVisibleChanged, ui->lblStartersLineSpacing, &QLabel::setVisible);
	connect(this, &ReportOptionsDialog::startersOptionsVisibleChanged, ui->edStartersOptionsLineSpacing, &QSpinBox::setVisible);
	connect(this, &ReportOptionsDialog::startModeVisibleChanged, ui->lblStartMode, &QLabel::setVisible);
	connect(this, &ReportOptionsDialog::startModeVisibleChanged, ui->cbxStartMode, &QComboBox::setVisible);
	connect(this, &ReportOptionsDialog::vacantsVisibleChanged, ui->cbxStartOpts_PrintVacants, &QComboBox::setVisible);
	connect(this, &ReportOptionsDialog::vacantsVisibleChanged, ui->lblPrintVacants, &QLabel::setVisible);
	connect(this, &ReportOptionsDialog::stagesOptionVisibleChanged, ui->grpStages, &QGroupBox::setVisible);
	connect(this, &ReportOptionsDialog::legsOptionVisibleChanged, ui->grpLegs, &QGroupBox::setVisible);
	connect(this, &ReportOptionsDialog::pageLayoutVisibleChanged, ui->grpPageLayout, &QGroupBox::setVisible);
	connect(this, &ReportOptionsDialog::columnCountEnableChanged, ui->edColumnCount, &QGroupBox::setEnabled);
	connect(this, &ReportOptionsDialog::resultOptionsVisibleChanged, ui->grpResultOptions, &QGroupBox::setVisible);
	connect(this, &ReportOptionsDialog::startTimeFormatVisibleChanged, ui->grpStartTimes, &QGroupBox::setVisible);
	connect(this, &ReportOptionsDialog::startlistOrderFirstByVisibleChanged, ui->grpStartlistOrderBy, &QGroupBox::setVisible);
	connect(this, &ReportOptionsDialog::relayOptionsVisibleChanged, ui->grpRelayOptions, &QGroupBox::setVisible);

}

ReportOptionsDialog::~ReportOptionsDialog()
{
	delete ui;
}

QString ReportOptionsDialog::persistentSettingsPath()
{
	return persistent_settings_path_prefix + persistentSettingsId();
}

bool ReportOptionsDialog::setPersistentSettingsId(const QString &id)
{
	bool ret = qf::gui::framework::IPersistentSettings::setPersistentSettingsId(id);
	if(ret)
		emit persistentSettingsIdChanged(id);
	return ret;
}

void ReportOptionsDialog::setClassNamesFilter(const QStringList &class_names)
{
	ui->grpClassFilter->setChecked(true);
	ui->btClassNames->setChecked(true);
	ui->chkClassFilterDoesntMatch->setChecked(false);
	ui->edFilter->setText(class_names.join(','));
}

int ReportOptionsDialog::stagesCount() const
{
	return ui->edStagesCount->value();
}

void ReportOptionsDialog::setStagesCount(int n)
{
	ui->edStagesCount->setValue(n);
}

bool ReportOptionsDialog::resultExcludeDisq() const
{
	return ui->chkExcludeDisq->isChecked();
}

void ReportOptionsDialog::setResultExcludeDisq(bool b)
{
	ui->chkExcludeDisq->setChecked(b);
}

ReportOptionsDialog::BreakType ReportOptionsDialog::breakType() const
{
	return static_cast<BreakType>(ui->cbxBreakAfterClassType->currentIndex());
}

ReportOptionsDialog::VacantsOption ReportOptionsDialog::startListPrintVacantsOption() const
{
	int ix = ui->cbxStartOpts_PrintVacants->currentIndex();
	ix = std::max(ix, 0);
	return static_cast<ReportOptionsDialog::VacantsOption>(ix);
}

bool ReportOptionsDialog::isStartListPrintStartNumbers() const
{
	return ui->chkStartOpts_PrintStartNumbers->isChecked();
}

QString ReportOptionsDialog::sqlWhereExpression(const int stage_id) const
{
	const Options opts = options();
	return sqlWhereExpression(opts,stage_id);
}

QString ReportOptionsDialog::getClassesForStartNumber(const int number, const int stage_id)
{
	QString classes;
	if (number > 0) {
		int start_code = core::CodeDef::startNumberToCode(number);

		QString query_str = "SELECT classes.name FROM classes, classdefs, coursecodes, codes"
							" WHERE classdefs.classId = classes.id AND classdefs.courseId = coursecodes.courseId AND"
							" coursecodes.codeId = codes.id AND classdefs.stageId = %2 AND codes.code = %1";
		qf::core::sql::Query q;
		q.exec(query_str.arg(start_code).arg(stage_id), qf::core::Exception::Throw);
		while (q.next()) {
			if (!classes.isEmpty())
				classes += ",";
			classes += q.value(0).toString();
		}
	}
	return classes;
}

QString ReportOptionsDialog::sqlWhereExpression(const ReportOptionsDialog::Options &opts,const int stage_id)
{
	QStringList conditions;
	if (opts.startNumber() > 0) {
		qf::core::String s = getClassesForStartNumber(opts.startNumber(), stage_id);
		QStringList sl = s.splitAndTrim(',');
		conditions << QString("classes.name IN('%2')").arg(sl.join("','"));
	}
	if(opts.isUseClassFilter()) {
		QString filter_str = opts.classFilter();
		if(!filter_str.isEmpty()) {
			auto filter_type = (FilterType)opts.classFilterType();
			if(filter_type == FilterType::RegExp) {
				QString filter_operator = opts.isInvertClassFilter()? "!~*": "~*";
				QString ret = "classes.name %1 '%2'";
				conditions << ret.arg(filter_operator).arg(filter_str);
			}
			else if(filter_type == FilterType::WildCard) {
				filter_str.replace('*', '%').replace('?', '_');
				QString filter_operator = opts.isInvertClassFilter()? "NOT LIKE": "LIKE";
				QString ret = "classes.name %1 '%2'";
				conditions <<  ret.arg(filter_operator).arg(filter_str);
			}
			else if(filter_type == FilterType::ClassName) {
				qf::core::String s = filter_str;
				QStringList sl = s.splitAndTrim(',');
				QString filter_operator = opts.isInvertClassFilter()? "NOT IN": "IN";
				QString ret = "classes.name %1('%2')";
				conditions << ret.arg(filter_operator).arg(sl.join("','"));
			}
		}
	}
	return conditions.isEmpty()? "": "(" + conditions.join(") AND (") + ")";
}

QString ReportOptionsDialog::sqlRegionWhereExpression(const QString &region)
{
	if (region.isEmpty()) {
		return {};
	}
	return QStringLiteral("clubs.region='%1'").arg(QString(region).replace('\'', QLatin1String("''")));
}

void ReportOptionsDialog::fillRegionComboBox(QComboBox *combo_box)
{
	combo_box->clear();
	combo_box->addItem(tr("All regions"), QString());
	combo_box->setToolTip(tr("Regions are loaded by ORIS clubs import."));
	qf::core::sql::Query q;
	q.exec(QStringLiteral("SELECT DISTINCT region FROM clubs WHERE region IS NOT NULL AND region<>'' ORDER BY region"), qf::core::Exception::Throw);
	while (q.next()) {
		const auto region = q.value(0).toString();
		combo_box->addItem(region, region);
	}
}
/*
void ReportOptionsDialog::showEvent(QShowEvent *event)
{
	Super::showEvent(event);
	if(event->spontaneous())
		return;
	ui->grpClassFilter->setVisible(isClassFilterVisible());
}
*/

int ReportOptionsDialog::exec()
{
	resize(size().width(),minimumSize().height());
	//ui->grpClassFilter->setVisible(isClassFilterVisible());
	return Super::exec();
}

void ReportOptionsDialog::setStartListPrintVacantsVisible(bool b)
{
	if(!b)
		ui->cbxStartOpts_PrintVacants->setCurrentIndex(0);
	ui->cbxStartOpts_PrintVacants->setVisible(b);
	ui->lblPrintVacants->setVisible(b);
}

void ReportOptionsDialog::setStartListPrintRegionVisible(bool b)
{
	ui->chkStartOpts_PrintRegion->setVisible(b);
}

void ReportOptionsDialog::setOptions(const ReportOptionsDialog::Options &options)
{
	//qfLogFuncFrame() << options;
	ui->edStagesCount->setValue(options.stagesCount());
	ui->edLegsCount->setValue(options.legsCount());
	//qfInfo() << "options.stagesCount()" << options.stagesCount() << ui->edStagesCount->value();
	ui->cbxBreakAfterClassType->setCurrentIndex(options.breakType());
	ui->edColumnCount->setValue((options.columns().length() / 2) + 1);
	ui->edPageWidth->setValue(options.pageWidth());
	ui->edPageHeight->setValue(options.pageHeight());
	ui->edHorizontalMargin->setValue(options.horizontalMargin());
	ui->edVerticalMargin->setValue(options.verticalMargin());
	ui->edFontSize->setValue(options.fontSize());
	ui->grpClassFilter->setChecked(options.isUseClassFilter());
	ui->chkClassFilterDoesntMatch->setChecked(options.isInvertClassFilter());
	ui->edFilter->setText(options.classFilter());
	auto filter_type = (FilterType)options.classFilterType();
	ui->btWildCard->setChecked(filter_type == FilterType::WildCard);
	ui->btRegExp->setChecked(filter_type == FilterType::RegExp);
	ui->btClassNames->setChecked(filter_type == FilterType::ClassName);
	auto index = ui->cbxStartNumber->findData(options.startNumber());
	ui->cbxStartNumber->setCurrentIndex(index);
	ui->cbxStartMode->setCurrentIndex(std::max(ui->cbxStartMode->findData(options.startMode()), 0));
	ui->cbxStartOpts_PrintVacants->setCurrentIndex(options.startListPrintVacantsOption());
	ui->chkStartOpts_PrintStartNumbers->setChecked(options.isStartListPrintStartNumbers());
	ui->chkStartOpts_PrintRegion->setChecked(options.isStartListPrintRegion());
	ui->cbxRegion->setCurrentIndex(std::max(ui->cbxRegion->findData(options.regionFilter()), 0));
	ui->edStartersOptionsLineSpacing->setValue(options.startersOptionsLineSpacing());
	ui->edNumPlaces->setValue(options.resultNumPlaces());
	ui->chkExcludeDisq->setChecked(options.isResultExcludeDisq());
	auto start_time_format = (StartTimeFormat)options.startTimeFormat();
	ui->btStartTimes1->setChecked(start_time_format == StartTimeFormat::RelativeToClassStart);
	ui->btStartTimes2->setChecked(start_time_format == StartTimeFormat::DayTime);
	auto start_order_by = (StartlistOrderFirstBy)options.startlistOrderFirstBy();
	ui->btStartOrder1->setChecked(start_order_by == StartlistOrderFirstBy::ClassName);
	ui->btStartOrder2->setChecked(start_order_by == StartlistOrderFirstBy::StartTime);
	ui->btStartOrder3->setChecked(start_order_by == StartlistOrderFirstBy::Names);
	ui->chkRelayOpts_ShowLegs->setChecked(options.isRelayShowLegsDetails());
}

ReportOptionsDialog::Options ReportOptionsDialog::options() const
{
	Options opts;
	opts.setStagesCount(ui->edStagesCount->value());
	opts.setLegsCount(ui->edLegsCount->value());
	opts.setBreakType(ui->cbxBreakAfterClassType->currentIndex());
	opts.setColumnCount(ui->edColumnCount->value());
	QString columns;
	for (int i = 0; i < ui->edColumnCount->value(); ++i)
		columns += i>0? ",%": "%";
	opts.setColumns(columns);
	opts.setPageWidth(ui->edPageWidth->value());
	opts.setPageHeight(ui->edPageHeight->value());
	opts.setHorizontalMargin(ui->edHorizontalMargin->value());
	opts.setVerticalMargin(ui->edVerticalMargin->value());
	opts.setFontSize(ui->edFontSize->value());
	opts.setUseClassFilter(ui->grpClassFilter->isChecked());
	opts.setInvertClassFilter(ui->chkClassFilterDoesntMatch->isChecked());
	opts.setClassFilter(ui->edFilter->text());
	opts.setStartNumber(ui->cbxStartNumber->currentData().toInt());
	opts.setStartMode(ui->cbxStartMode->currentData().toString());
	FilterType filter_type =  ui->btWildCard->isChecked()? FilterType::WildCard: ui->btRegExp->isChecked()? FilterType::RegExp: FilterType::ClassName;
	opts.setClassFilterType((int)filter_type);
	opts.setStartListPrintVacantsOption((int)startListPrintVacantsOption());
	opts.setStartListPrintStartNumbers(isStartListPrintStartNumbers());
	opts.setStartListPrintRegion(ui->chkStartOpts_PrintRegion->isChecked());
	opts.setRegionFilter(ui->cbxRegion->currentData().toString());
	opts.setStartersOptionsLineSpacing(ui->edStartersOptionsLineSpacing->value());
	opts[QStringLiteral("isBreakAfterEachClass")] = isBreakAfterEachClass();
	opts[QStringLiteral("isColumnBreak")] = isColumnBreak();
	opts.setResultNumPlaces(ui->edNumPlaces->value());
	opts.setResultExcludeDisq(ui->chkExcludeDisq->isChecked());
	StartTimeFormat start_time_format =  ui->btStartTimes1->isChecked()? StartTimeFormat::RelativeToClassStart: StartTimeFormat::DayTime;
	opts.setStartTimeFormat((int)start_time_format);
	StartlistOrderFirstBy start_order_by = startlistOrderFirstBy();
	opts.setStartlistOrderFirstBy((int)start_order_by);
	opts.setRelayShowLegsDetails(ui->chkRelayOpts_ShowLegs->isChecked());

	return opts;
}

ReportOptionsDialog::Options ReportOptionsDialog::savedOptions(const QString &persistent_settings_id)
{
	QSettings settings;
	QString id = persistent_settings_id;
	if(id.isEmpty())
		id = default_persistent_settings_id;
	QVariantMap m = settings.value(persistent_settings_path_prefix + id).toMap();
	return Options(m);
}

QVariantMap ReportOptionsDialog::reportProperties() const
{
	Options opts = options();
	QVariantMap props;
	props["isBreakAfterEachClass"] = (opts.breakType() != (int)BreakType::None);
	props["isColumnBreak"] = (opts.breakType() == (int)BreakType::Column);
	props["options"] = opts;
	return props;
}

void ReportOptionsDialog::loadPersistentSettings(const ReportOptionsDialog::Options &default_options)
{
	qfLogFuncFrame() << persistentSettingsPath();
	if(persistentSettingsId().isEmpty())
		return;
	QSettings settings;
	QVariantMap m = settings.value(persistentSettingsPath()).toMap();
	//qfInfo() << persistentSettingsPath() << m;
	Options opts(m);
	QMapIterator<QString, QVariant> it(default_options);
	while(it.hasNext()) {
		it.next();
		if(!opts.contains(it.key()))
			opts[it.key()] = it.value();
	}
	//qfDebug() << opts;
	setOptions(opts);
}

void ReportOptionsDialog::loadPersistentSettings()
{
	loadPersistentSettings(Options());
}

void ReportOptionsDialog::savePersistentSettings()
{
	qfLogFuncFrame() << persistentSettingsPath();
	if(persistentSettingsId().isEmpty())
		return;

	Options opts = options();
	qfInfo() << persistentSettingsPath();// << opts;
	QSettings settings;
	settings.setValue(persistentSettingsPath(), opts);
}

int ReportOptionsDialog::resultNumPlaces() const
{
	return ui->edNumPlaces->value();
}

ReportOptionsDialog::StartTimeFormat ReportOptionsDialog::startTimeFormat() const
{
	return ui->btStartTimes1->isChecked()? StartTimeFormat::RelativeToClassStart: StartTimeFormat::DayTime;
}

ReportOptionsDialog::StartlistOrderFirstBy ReportOptionsDialog::startlistOrderFirstBy() const
{
	StartlistOrderFirstBy start_order_by = StartlistOrderFirstBy::ClassName;
	if (ui->btStartOrder2->isChecked())
		start_order_by = StartlistOrderFirstBy::StartTime;
	else if (ui->btStartOrder3->isChecked())
		start_order_by = StartlistOrderFirstBy::Names;
	return start_order_by;
}

void ReportOptionsDialog::resetPersistentSettings()
{
    Options new_options;
    setOptions(new_options);
    savePersistentSettings();
}

void ReportOptionsDialog::setStartListForRelays()
{
	setStartListOptionsVisible(true);
	setVacantsVisible(true);
	ui->chkStartOpts_PrintStartNumbers->setVisible(false);
	ui->lblStartNumber->setVisible(false);
	ui->cbxStartNumber->setVisible(false);
}

void ReportOptionsDialog::setCurrentStageId(int stageId)
{
	ui->cbxStartNumber->clear();
	ui->cbxStartNumber->addItem(tr("All"), 0);
	QString query_str;
	if (stageId > 0) {
		query_str = QString("SELECT DISTINCT codes.code FROM codes, coursecodes, classdefs"
							" WHERE coursecodes.codeId = codes.id AND classdefs.courseId = coursecodes.courseId"
							" AND classdefs.stageId = %1"
							" ORDER BY codes.code").arg(stageId);
	} else {
		query_str = QStringLiteral("SELECT code FROM codes ORDER BY id");
	}
	qf::core::sql::Query q;
	q.exec(query_str, qf::core::Exception::Throw);
	while (q.next()) {
		auto code = q.value(0).toInt();
		if(auto n = core::CodeDef::codeToStartNumber(code); n.has_value()) {
			ui->cbxStartNumber->addItem(tr("Start %1").arg(n.value()), n.value());
		}
	}
}


}
