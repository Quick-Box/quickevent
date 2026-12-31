#ifndef CARDREADER_CARDREADERPLUGIN_H
#define CARDREADER_CARDREADERPLUGIN_H

#include <qf/core/utils.h>
#include <qf/gui/framework/plugin.h>


namespace quickevent { namespace core { namespace si { class PunchRecord; class ReadCard; class CheckedCard; }}}

namespace siut { class SIMessageData; struct SICard; struct SIPunch; }

namespace CardReader {

class CardChecker;

class CardReaderPlugin : public qf::gui::framework::Plugin
{
	Q_OBJECT
	//Q_PROPERTY(int currentCardCheckerIndex READ currentCardCheckerIndex WRITE setCurrentCardCheckerIndex NOTIFY currentCardCheckerIndexChanged)
private:
	typedef qf::gui::framework::Plugin Super;
public:
	CardReaderPlugin(QObject *parent = nullptr);

	const QList<CardReader::CardChecker*>& cardCheckers() {return m_cardCheckers;}
	CardReader::CardChecker* currentCardChecker();

	int currentStageId();
	int cardIdToSiId(int card_id);
	int findRunId(int si_id, int si_finish_time, QString *err_msg = nullptr);
	/// Returns the run of the current stage a live punch belongs to, 0 if there is not just one.
	/// Runs with the card read out are skipped, no live punch can come after that, the card can be used by another runner then.
	/// Must match qxeventd find_punch_run().
	int findRunIdForPunch(int si_id);
	bool isCardLent(int si_id, int si_finish_time, int run_id);
	quickevent::core::si::ReadCard readCard(int card_id);
	std::pair<quickevent::core::si::ReadCard, quickevent::core::si::CheckedCard> checkCard(int card_id, int run_id = 0);
	quickevent::core::si::CheckedCard checkCard(const quickevent::core::si::ReadCard &read_card);
	int saveCardToSql(const quickevent::core::si::ReadCard &read_card);
	/// punch code is saved as it is, see resolveSIPunch()
	int savePunchRecordToSql(const quickevent::core::si::PunchRecord &punch_record);

	bool reloadTimesFromCard(int card_id, int run_id);
	void assignCardToRun(int card_id, int run_id);
	bool processCardToRunAssignment(int card_id, int run_id);

	/// Returns the punch with the station type resolved by station codes of the stage, if the punch source does not know it,
	/// and with the code saved to the punches table: S1 for start, finish code for finish, alt code is replaced
	/// by the control code. Code is 0 for check and clear punches, they are not saved.
	static siut::SIPunch resolveSIPunch(const siut::SIPunch &si_punch, int stage_id);
	/// Moves the start or finish station code set in a service by older versions to station codes of all stages,
	/// stages where the code is used already are not changed.
	static void moveServiceStationCode(const QString &service_name, int code, bool is_finish);

	void emitSiTaskFinished(int task_type, QVariant result, QString reader_message = QString()) { emit siTaskFinished(task_type, result, reader_message); }
	Q_SIGNAL void siTaskFinished(int task_type, QVariant result, QString reader_message = QString());
	/// Processes the card read by a station or received from another source in a transaction: the run is found,
	/// the card is saved to the cards table and assigned to the run, receipt is printed by DBEVENT_CARD_READ.
	/// Returns cards.id of the saved card, 0 if the card was not saved.
	int processSICard(const siut::SICard &card, const QString &reader_message = QString());
	/// Saves the card and assigns it to the run, the caller owns the transaction.
	/// Returns cards.id, 0 if the card was not saved, throws on SQL error.
	int processReadCard(const quickevent::core::si::ReadCard &read_card);
	/// Processes the punch of a station in autosend mode received by a station or from another source, like radio,
	/// SPORTident Center or qxeventd. The station type and code are resolved by resolveSIPunch().
	/// The run is assigned in Readout mode, DBEVENT_PUNCH_RECEIVED is emitted for the saved punch.
	/// Returns punches.id of the saved punch, 0 if the punch was not saved (duplicate, check or clear punch, error).
	int processSIPunch(const siut::SIPunch &si_punch);
	/// Sets runs.checkTimeMs of the current stage run of the check station radio punch if the run has no check time yet,
	/// 0 is no check time as well, it is written by a card readout without the check punch.
	/// Returns runs.id of the updated run, 0 if no run was updated.
	int processCheckPunch(const siut::SIPunch &punch);

	enum class OperatorAlert { Notify, WakeUp };
	/// operator should be alerted, e.g. run of the read card was not found
	Q_SIGNAL void operatorAlertRequest(OperatorAlert alert);

	/// switch to the card reader and filter the readouts
	void showCards(const QString &filter);
	Q_SIGNAL void showCardsRequest(const QString &filter);
private:
	void onInstalled();

	void updateCardToRunAssignmentInPunches(int stage_id, int card_id, int run_id);
	bool saveCardAssignedRunnerIdSql(int card_id, int run_id);
	void updateCheckedCardValuesSql(int card_id,
									const quickevent::core::si::ReadCard &read_card,
									const quickevent::core::si::CheckedCard &checked_card);
	void setStartTime(int relay_id, int leg, int start_time);
private:
	QList<CardChecker*> m_cardCheckers;
};

}

#endif
