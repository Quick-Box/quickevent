#pragma once

#include <plugins/Event/src/stageconfig.h>

#include <qf/gui/model/sqltablemodel.h>

#include <optional>

/// Table of codes, the record of the codes table can be shared by courses of more stages, so alt codes, out of order
/// and radio flags are not read from the table, but from StationCodes in the config of the stage.
/// Their columns are virtual, changes are saved to the stage config immediately.
class StageCodesTableModel : public qf::gui::model::SqlTableModel
{
	Q_OBJECT
private:
	using Super = qf::gui::model::SqlTableModel;
public:
	StageCodesTableModel(QObject *parent) : Super(parent) {}

	void setStageId(int stage_id);

	static ColumnDefinition altCodesColumn(const QString &caption);
	static ColumnDefinition outOfOrderColumn(const QString &caption);
	static ColumnDefinition radioColumn(const QString &caption);

	using Super::value;
	using Super::origValue;
	using Super::setValue;
	using Super::isDirty;
	using Super::setDirty;
	Qt::ItemFlags flags(const QModelIndex &index) const override;
	QVariant value(int row_ix, int column_ix) const override;
	QVariant origValue(int row_ix, int column_ix) const override;
	bool setValue(int row_ix, int column_ix, const QVariant &val) override;
	void restoreOrigValue(int row_ix, int column_ix) override;
	bool isDirty(int row_ix, int column_ix) const override;
	bool setDirty(int row_ix, int column_ix, bool d) override;
private:
	enum class StageColumn {AltCodes, OutOfOrder, Radio};
	std::optional<StageColumn> stageColumn(int column_ix) const;
	int codeAt(int row_ix) const;
private:
	int m_stageId = 0;
};
