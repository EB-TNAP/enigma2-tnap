#ifndef __lib_dvb_scan_h
#define __lib_dvb_scan_h

#include <stdint.h>
#include <string>
#include <vector>

#include <dvbsi++/service_description_section.h>
#include <dvbsi++/network_information_section.h>
#include <dvbsi++/bouquet_association_section.h>
#include <dvbsi++/program_association_section.h>
#include <dvbsi++/program_map_section.h>

#include <lib/dvb/idemux.h>
#include <lib/dvb/esection.h>
#include <lib/dvb/db.h>
#include <lib/dvb/atsc.h>

struct service
{
	service(unsigned short pmtPid)
		:pmtPid(pmtPid), serviceType(0xFF), scrambled(false), videoType(-1), audioStreams(0)
	{
	}
	unsigned short pmtPid;
	unsigned char serviceType;
	bool scrambled;
	int videoType; /* stream type of the first video stream, -1 without video */
	int audioStreams;
	std::string audioLanguages; /* each language once, separated by commas */
};

class eDVBScan: public sigc::trackable, public iObject
{
	DECLARE_REF(eDVBScan);
		/* chid helper functions: */

		/* heuristically determine if onid/tsid is valid */
	int isValidONIDTSID(int orbital_position, eOriginalNetworkID onid, eTransportStreamID tsid);
		/* build dvb namespace */
	eDVBNamespace buildNamespace(eOriginalNetworkID onid, eTransportStreamID tsid, unsigned long hash);

		/* scale SI table timeouts up for low symbol rate transponders */
	int getSITimeout(int base_timeout) const;

		/* scan resources */
	eUsePtr<iDVBChannel> m_channel;
	ePtr<iDVBDemux> m_demux;

		/* infrastructure */
	void stateChange(iDVBChannel *);
	ePtr<eConnection> m_stateChanged_connection;

		/* state handling */
	RESULT nextChannel();

	RESULT startFilter();
	enum { readyPAT=1, readySDT=2, readyNIT=4, readyBAT=8,
	       validPAT=16, validSDT=32, validNIT=64, validBAT=128, validVCT=256, readySDT_retry=512};

		/* scan state variables */
	int m_channel_state;
	int m_ready, m_ready_all;

	std::map<eDVBChannelID, ePtr<iDVBFrontendParameters> > m_new_channels;
	std::map<eDVBChannelID, int> m_tuner_data; // frequency read from tuner for every new channel

	std::map<eServiceReferenceDVB, ePtr<eDVBService> > m_new_services;
	std::vector<eServiceReferenceDVB> m_new_servicerefs;
	std::map<eServiceReferenceDVB, ePtr<eDVBService> >::iterator m_last_service;

	std::map<unsigned short, service> m_pmts_to_read;
	std::map<unsigned short, service>::iterator m_pmt_in_progress;
	std::set<unsigned short> m_pat_programs; /* all program_numbers from PAT; persists after m_pmts_to_read is drained */
	bool m_pmt_running;
	bool m_abort_current_pmt;
	bool m_vct_succeeded;
	bool m_vct_resolved;      /* true once VCTready() has fired for the current transponder, success or not */
	bool m_vct_grace_pending; /* a short grace timer is running, waiting for the first VCT section to appear */
	ePtr<eTimer> m_vct_grace_timer;

		/* orbital positions where VCT has previously succeeded; once a satellite is known to
		 * carry ATSC PSIP, later transponders on it always get the full VCT wait instead of
		 * just a short grace period. Persists for the life of the process, not just one scan. */
	static std::set<int> m_vct_known_positions;

		/* section CRCs of the VCTs accepted during this scan with the transponder each came from. A demux can hand
		 * out a section left over from an earlier transponder, see vctFromOtherTransponder(). */
	std::vector<std::pair<std::vector<uint32_t>, ePtr<iDVBFrontendParameters> > > m_vct_accepted;
	int m_vct_leftovers; /* leftover VCTs refused on the current transponder */
	bool m_transponder_locked = false; /* the transponder just finished had locked, for the scan report */
	std::string m_ignored_table; /* what was refused and where it came from, for the scan report */

	std::list<ePtr<iDVBFrontendParameters> > m_ch_toScan, m_ch_scanned, m_ch_unavailable, m_ch_blindscan;
	ePtr<iDVBFrontendParameters> m_ch_current, m_ch_blindscan_result;
	eDVBChannelID m_chid_current;
	eTransportStreamID m_pat_tsid;

	ePtr<eTable<ServiceDescriptionSection> > m_SDT;
	ePtr<eTable<NetworkInformationSection> > m_NIT;
	ePtr<eTable<BouquetAssociationSection> > m_BAT;
	ePtr<eTable<ProgramAssociationSection> > m_PAT;
	ePtr<eTable<ProgramMapSection> > m_PMT;
	ePtr<eTable<VirtualChannelTableSection> > m_VCT;

	void SDTready(int err);
	void NITready(int err);
	void BATready(int err);
	void PATready(int err);
	void PMTready(int err);
	void VCTready(int err);
	std::vector<uint32_t> vctCrcs() const;
	ePtr<iDVBFrontendParameters> vctFromOtherTransponder() const;
	void noteIgnoredTable(iDVBFrontendParameters *source);
	void vctGraceTimeout();

	void addKnownGoodChannel(const eDVBChannelID &chid, iDVBFrontendParameters *feparm);
	void addChannelToScan(iDVBFrontendParameters *feparm);

	int sameChannel(iDVBFrontendParameters *ch1, iDVBFrontendParameters *ch2, bool exact=false) const;

	void channelDone();

	sigc::signal<void(int)> m_event;
	RESULT processSDT(eDVBNamespace dvbnamespace, const ServiceDescriptionSection &sdt);
	RESULT processVCT(eDVBNamespace dvbnamespace, const VirtualChannelTableSection &vct, int onid);

	int m_flags;
	int m_networkid;
	bool m_usePAT;
	bool m_scan_debug;
public:
	eDVBScan(iDVBChannel *channel, bool usePAT=true, bool debug=true );
	~eDVBScan();

	enum {
		scanNetworkSearch = 1, scanSearchBAT = 2,
		scanRemoveServices = 4, scanDontRemoveFeeds = 8,
		scanDontRemoveUnscanned = 16,
		clearToScanOnFirstNIT = 32, scanOnlyFree = 64,
		scanBlindSearch = 128 };

	void start(const eSmartPtrList<iDVBFrontendParameters> &known_transponders, int flags, int networkid = 0);

	enum { evtUpdate, evtNewService, evtFinish, evtFail };
	RESULT connectEvent(const sigc::slot<void(int)> &event, ePtr<eConnection> &connection);
	void insertInto(iDVBChannelList *db, bool backgroundscanresult=false);

	void getStats(int &transponders_done, int &transponders_total, int &services);
	void getLastServiceName(std::string &name);
	void getLastServiceRef(std::string &name);
		/* Provider, video format, number of audio streams, audio languages and "CA" when the PMT
		 * signals encryption, separated by tabs. All but the provider are empty when no PMT was
		 * read. Only valid while evtNewService is handled. */
	void getLastServiceDetails(std::string &details);
		/* Hands the note over once. It outlives nextChannel(), because the report asks for it
		 * when it learns that the scan has moved on to the next transponder. */
	void takeIgnoredTable(std::string &table);
	bool isTransponderLocked() const { return m_channel_state == iDVBChannel::state_ok; }
	bool takeTransponderLocked();
	RESULT getFrontend(ePtr<iDVBFrontend> &);
	RESULT getCurrentTransponder(ePtr<iDVBFrontendParameters> &);
	eDVBChannelID getCurrentChannelID() { return m_chid_current; }
};

#endif
