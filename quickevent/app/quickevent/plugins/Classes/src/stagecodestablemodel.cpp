#include "stagecodestablemodel.h"

#include <plugins/Event/src/eventplugin.h>

#include <qf/gui/framework/mainwindow.h>

using qf::gui::framework::getPlugin;
using Event::EventPlugin;

namespace {
constexpr auto COL_ALT_CODES = "stageAltCodes";
constexpr auto COL_OUT_OF_ORDER = "stageOutOfOrder";
constexpr auto COL_RADIO = "stageRadio";
}

void StageCodesTableModel::setStageId(int stage_id)
{
	if (m_stageId == stage_id) {
		return;
	}
	m_stageId = stage_id;
	if (rowCount() > 0) {
		emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
	}
}

qf::gui::model::TableModel::ColumnDefinition StageCodesTableModel::altCodesColumn(const QString &caption)
{
	return ColumnDefinition(COL_ALT_CODES, caption)
			.setVirtual(true, QMetaType::QString)
			.setToolTip(tr("Codes of stations replacing the control in this stage, separated by comma"));
}

qf::gui::model::TableModel::ColumnDefinition StageCodesTableModel::outOfOrderColumn(const QString &caption)
{
	return ColumnDefinition(COL_OUT_OF_ORDER, caption)
			.setVirtual(true, QMetaType::Bool)
			.setToolTip(tr("Out of order in this stage"));
}

qf::gui::model::TableModel::ColumnDefinition StageCodesTableModel::radioColumn(const QString &caption)
{
	return ColumnDefinition(COL_RADIO, caption)
			.setVirtual(true, QMetaType::Bool)
			.setToolTip(tr("Radio control in this stage"));
}

std::optional<StageCodesTableModel::StageColumn> StageCodesTableModel::stageColumn(int column_ix) const
{
	const QString name = m_columns.value(column_ix).fieldName();
	if (name == QLatin1String(COL_ALT_CODES)) { return StageColumn::AltCodes; }
	if (name == QLatin1String(COL_OUT_OF_ORDER)) { return StageColumn::OutOfOrder; }
	if (name == QLatin1String(COL_RADIO)) { return StageColumn::Radio; }
	return {};
}

int StageCodesTableModel::codeAt(int row_ix) const
{
	return m_table.isValidRowIndex(row_ix)? tableRow(row_ix).value(QStringLiteral("codes.code")).toInt(): 0;
}

Qt::ItemFlags StageCodesTableModel::flags(const QModelIndex &index) const
{
	Qt::ItemFlags ret = Super::flags(index);
	if (auto col = stageColumn(index.column()); index.isValid() && col) {
		if (*col != StageColumn::AltCodes) {
			ret |= Qt::ItemIsUserCheckable;
		}
		// config is saved by code, it is not known in a new row
		if (m_stageId <= 0 || codeAt(index.row()) <= 0) {
			ret &= ~(Qt::ItemIsEditable | Qt::ItemIsUserCheckable);
		}
	}
	return ret;
}

QVariant StageCodesTableModel::value(int row_ix, int column_ix) const
{
	const auto col = stageColumn(column_ix);
	if (!col) {
		return Super::value(row_ix, column_ix);
	}
	const int code = codeAt(row_ix);
	const auto &station_codes = getPlugin<EventPlugin>()->stageConfig(m_stageId).stationCodes;
	switch (*col) {
	case StageColumn::AltCodes: return Event::StationCodes::codesToString(station_codes.altCodes(code));
	case StageColumn::OutOfOrder: return station_codes.outOfOrder.contains(code);
	case StageColumn::Radio: return station_codes.radio.contains(code);
	}
	return {};
}

QVariant StageCodesTableModel::origValue(int row_ix, int column_ix) const
{
	return stageColumn(column_ix)? value(row_ix, column_ix): Super::origValue(row_ix, column_ix);
}

bool StageCodesTableModel::setValue(int row_ix, int column_ix, const QVariant &val)
{
	const auto col = stageColumn(column_ix);
	if (!col) {
		return Super::setValue(row_ix, column_ix, val);
	}
	const int code = codeAt(row_ix);
	if (m_stageId <= 0 || code <= 0) {
		return false;
	}
	auto *event_plugin = getPlugin<EventPlugin>();
	auto stage_config = event_plugin->stageConfig(m_stageId);
	auto &station_codes = stage_config.stationCodes;
	switch (*col) {
	case StageColumn::AltCodes:
		station_codes.setAltCodes(code, Event::StationCodes::parseCodes(val.toString()));
		break;
	case StageColumn::OutOfOrder:
		Event::StationCodes::setListed(station_codes.outOfOrder, code, val.toBool());
		break;
	case StageColumn::Radio:
		Event::StationCodes::setListed(station_codes.radio, code, val.toBool());
		break;
	}
	event_plugin->appDbConfig().setStageConfig(m_stageId, stage_config);
	// the same code can be in more rows, alt code can be moved from another code
	emit dataChanged(index(0, column_ix), index(rowCount() - 1, column_ix));
	return true;
}

void StageCodesTableModel::restoreOrigValue(int row_ix, int column_ix)
{
	if (!stageColumn(column_ix)) {
		Super::restoreOrigValue(row_ix, column_ix);
	}
}

bool StageCodesTableModel::isDirty(int row_ix, int column_ix) const
{
	return stageColumn(column_ix)? false: Super::isDirty(row_ix, column_ix);
}

bool StageCodesTableModel::setDirty(int row_ix, int column_ix, bool d)
{
	return stageColumn(column_ix)? true: Super::setDirty(row_ix, column_ix, d);
}
