#include "classnavigationbuttons.h"

#include <QComboBox>
#include <QToolBar>
#include <QToolButton>

ClassNavigationButtons::ClassNavigationButtons(QComboBox *cbx_classes, QToolBar *tool_bar)
	: QObject(cbx_classes)
	, m_cbxClasses(cbx_classes)
{
	m_btPrevClass = new QToolButton();
	m_btPrevClass->setArrowType(Qt::LeftArrow);
	m_btPrevClass->setToolTip(tr("Previous class"));
	connect(m_btPrevClass, &QToolButton::clicked, this, [this]() { stepClass(-1); });
	tool_bar->addWidget(m_btPrevClass);

	m_btNextClass = new QToolButton();
	m_btNextClass->setArrowType(Qt::RightArrow);
	m_btNextClass->setToolTip(tr("Next class"));
	connect(m_btNextClass, &QToolButton::clicked, this, [this]() { stepClass(1); });
	tool_bar->addWidget(m_btNextClass);

	connect(m_cbxClasses, &QComboBox::currentIndexChanged, this, &ClassNavigationButtons::updateButtons);
	updateButtons(); // start disabled until classes are loaded
}

void ClassNavigationButtons::stepClass(int step)
{
	int cnt = m_cbxClasses->count();
	if (cnt <= 1) {
		return; // only the "--- all ---" pseudo-item is present
	}
	int ix = m_cbxClasses->currentIndex();
	// index 0 is "--- all ---", step only through real classes (indices 1 .. cnt-1)
	int new_ix = qBound(1, ix + step, cnt - 1);
	if (new_ix != ix) {
		m_cbxClasses->setCurrentIndex(new_ix);
	}
}

void ClassNavigationButtons::updateButtons()
{
	int cnt = m_cbxClasses->count();
	int ix = m_cbxClasses->currentIndex();
	m_btPrevClass->setEnabled(ix > 1);
	m_btNextClass->setEnabled(cnt > 1 && ix < cnt - 1);
}
