#ifndef __dvb_frontend_h
#define __dvb_frontend_h

#ifndef DTV_SCRAMBLING_SEQUENCE_INDEX
#define DTV_SCRAMBLING_SEQUENCE_INDEX 70
#endif

#include <map>
#include <lib/dvb/idvb.h>
#include <lib/dvb/frontendparms.h>
#include <lib/dvb/si2166readback.h>
#include <lib/dvb/avl62x1readback.h>
#include <lib/dvb/narrowcarriersearch.h>

class eDVBFrontendParameters: public iDVBFrontendParameters
{
	DECLARE_REF(eDVBFrontendParameters);
	union
	{
		eDVBFrontendParametersSatellite sat;
		eDVBFrontendParametersCable cable;
		eDVBFrontendParametersTerrestrial terrestrial;
		eDVBFrontendParametersATSC atsc;
	};
	int m_type;
	int m_flags;
public:
	eDVBFrontendParameters();
	~eDVBFrontendParameters()
	{
	}

	SWIG_VOID(RESULT) getSystem(int &SWIG_OUTPUT) const;
	SWIG_VOID(RESULT) getDVBS(eDVBFrontendParametersSatellite &SWIG_OUTPUT) const;
	SWIG_VOID(RESULT) getDVBC(eDVBFrontendParametersCable &SWIG_OUTPUT) const;
	SWIG_VOID(RESULT) getDVBT(eDVBFrontendParametersTerrestrial &SWIG_OUTPUT) const;
	SWIG_VOID(RESULT) getATSC(eDVBFrontendParametersATSC &SWIG_OUTPUT) const;

	RESULT setDVBS(const eDVBFrontendParametersSatellite &p, bool no_rotor_command_on_tune=false);
	RESULT setDVBC(const eDVBFrontendParametersCable &p);
	RESULT setDVBT(const eDVBFrontendParametersTerrestrial &p);
	RESULT setATSC(const eDVBFrontendParametersATSC &p);
	SWIG_VOID(RESULT) getFlags(unsigned int &SWIG_NAMED_OUTPUT(flags)) const { flags = m_flags; return 0; }
	RESULT setFlags(unsigned int flags) { m_flags = flags; return 0; }
#ifndef SWIG
	RESULT calculateDifference(const iDVBFrontendParameters *parm, int &, bool exact) const;

	RESULT getHash(unsigned long &) const;
	RESULT calcLockTimeout(unsigned int &) const;
#endif
};

#ifndef SWIG

#include <lib/dvb/sec.h>
/* Vu+ Broadcom drivers: vendor delivery system for DVB-S2X (APSK) tuning */
#ifndef SYS_DVBS2X_VUPLUS
#define SYS_DVBS2X_VUPLUS ((fe_delivery_system_t)21)
#endif

class eSecCommandList;

class eDVBFrontend: public iDVBFrontend, public sigc::trackable
{
public:
	enum {
		NEW_CSW,
		NEW_UCSW,
		NEW_TONEBURST,
		CSW,                         // state of the committed switch
		UCSW,                        // state of the uncommitted switch
		TONEBURST,                   // current state of toneburst switch
		NEW_ROTOR_CMD,               // prev sent rotor cmd
		NEW_ROTOR_POS,               // new rotor position (not validated)
		ROTOR_CMD,                   // completed rotor cmd (finalized)
		ROTOR_POS,                   // current rotor position
		SAT_POSITION,                // current frontend satellite position
		ADVANCED_LINKED_ROOT,        // number slot connected frontend
		LINKED_PREV_PTR,             // prev double linked list (for linked FEs)
		LINKED_NEXT_PTR,             // next double linked list (for linked FEs)
		SATPOS_DEPENDS_PTR,          // pointer to FE with configured rotor (with twin/quattro lnb)
		ADVANCED_SATPOSDEPENDS_ROOT, // root frontend with rotor (advanced satpos depending)
		ADVANCED_SATPOSDEPENDS_LINK, // link to FE with configured rotor (with twin/quattro lnb, advanced satpos depending)
		FREQ_OFFSET,                 // current frequency offset
		CUR_VOLTAGE,                 // current voltage
		CUR_TONE,                    // current continuous tone
		SATCR,                       // current SatCR
		DICTION,                     // current "diction" (0 = normal, 1 = Unicable, 2 = JESS)
		ROTOR_MOTOR,                 // motor/positioner number the current ROTOR_CMD/ROTOR_POS belong to (-1 = unknown)
		NUM_DATA_ENTRIES
	};
	sigc::signal<void(iDVBFrontend*)> m_stateChanged;
private:
	DECLARE_REF(eDVBFrontend);
	bool m_simulate;
	bool m_enabled;
	bool m_fbc;
	bool m_is_usbtuner;
	eDVBFrontend *m_simulate_fe; // only used to set frontend type in dvb.cpp
	int m_type;
	int m_dvbid;
	int m_slotid;
	int m_fd;
#define DVB_VERSION(major, minor) ((major << 8) | minor)
	int m_dvbversion;
	bool m_rotor_mode;
	bool m_need_rotor_workaround;
	bool m_blindscan;
	bool m_multitype;
	int m_modcod = -1; // last known-good DVB-S2 MODCOD, -1 = never read successfully
	std::map<fe_delivery_system_t, bool> m_delsys, m_delsys_whitelist;
	std::string m_filename;
	char m_description[128];
	dvb_frontend_info fe_info;
	int satfrequency;
	int m_voltage5_terrestrial; // -1 undefined, 0 off, 1 on
	eDVBFrontendParameters oparm;

	int m_state;
	ePtr<iDVBSatelliteEquipmentControl> m_sec;
	ePtr<eSocketNotifier> m_sn;
	int m_tuning;
	bool m_tune_rejected = false; // driver refused the last FE_SET_PROPERTY: demod is still on the previous transponder
	si2166readback::Reading m_chipReading; // what the demodulator locked, read from the chip once per lock
	int m_chipReadTries = 0;
	void applyChipReadback(struct dtv_property *props, unsigned int count);
	ePtr<eTimer> m_timeout, m_tuneTimer;
	NarrowCarrierSearch m_narrow; // retunes either side of a narrow carrier that does not lock
	ePtr<eTimer> m_narrowTimer;
	bool narrowSearchWanted() const;
	void narrowStep();  // called by m_narrowTimer

	eSecCommandList m_sec_sequence;

	long m_data[NUM_DATA_ENTRIES];
	std::map<long, std::pair<long, long> > m_rotorMemory; // motor number -> (rotor_cmd, rotor_pos)

	int m_idleInputpower[2];  // 13V .. 18V
	int m_runningInputpower;

	int m_timeoutCount; // needed for timeout
	int m_retryCount; // diseqc retry for rotor

	void feEvent(int);
	void timeout();
	void tuneLoop();  // called by m_tuneTimer
	int tuneLoopInt();
	void setFrontend(bool recvEvents=true);
	bool setSecSequencePos(int steps);
	int calculateSignalPercentage(int signalqualitydb);
	void calculateSignalQuality(int snr, int &signalquality, int &signalqualitydb);

	static int PriorityOrder;
	static int PreferredFrontendIndex;
public:
	eDVBFrontend(const char *devidenodename, int fe, int &ok, bool simulate=false, eDVBFrontend *simulate_fe=NULL);
	virtual ~eDVBFrontend();

	int readInputpower();
	int getCurrentType(){return m_type;}
	RESULT getFrontendType(int &type);
	RESULT tune(const iDVBFrontendParameters &where, bool blindscan = false);
	RESULT prepare_sat(const eDVBFrontendParametersSatellite &, unsigned int timeout);
	RESULT prepare_cable(const eDVBFrontendParametersCable &);
	RESULT prepare_terrestrial(const eDVBFrontendParametersTerrestrial &);
	RESULT prepare_atsc(const eDVBFrontendParametersATSC &);
	RESULT connectStateChange(const sigc::slot<void(iDVBFrontend*)> &stateChange, ePtr<eConnection> &connection);
	RESULT getState(int &state);
	RESULT setTone(int tone);
	RESULT setVoltage(int voltage);
	RESULT sendDiseqc(const eDVBDiseqcCommand &diseqc);
	RESULT sendToneburst(int burst);
	RESULT setSEC(iDVBSatelliteEquipmentControl *sec);
	RESULT setSecSequence(eSecCommandList &list);
	RESULT getData(int num, long &data);
	RESULT setData(int num, long val);
	void saveRotorMemory();
	void recallRotorMemory(long motor);
	void clearRotorMemory();

	int readFrontendData(int type); // iFrontendInformation_ENUMS
	void getFrontendStatus(ePtr<iDVBFrontendStatus> &dest);
	void getTransponderData(ePtr<iDVBTransponderData> &dest, bool original);
	void getFrontendData(ePtr<iDVBFrontendData> &dest);

	int isCompatibleWith(ePtr<iDVBFrontendParameters> &feparm, bool is_configured_sat = false);
	int getDVBID() { return m_dvbid; }
	int getSlotID() { return m_slotid; }
	bool setSlotInfo(int id, const char *descr, bool enabled, bool isDVBS2, int frontendid);
	static void setTypePriorityOrder(int val) { PriorityOrder = val; }
	static int getTypePriorityOrder() { return PriorityOrder; }
	static void setPreferredFrontend(int index) { PreferredFrontendIndex = index; }
	static int getPreferredFrontend() { return PreferredFrontendIndex; }
	bool supportsDeliverySystem(const fe_delivery_system_t &sys, bool obeywhitelist);
	void setDeliverySystemWhitelist(const std::vector<fe_delivery_system_t> &whitelist);
	bool setDeliverySystem(const char *type);

	void reopenFrontend();
	int openFrontend();
	int closeFrontend(bool force=false, bool no_delayed=false);
	const char *getDescription() const { return m_description; }
	const dvb_frontend_info getFrontendInfo() const { return fe_info; }
	bool is_simulate() const { return m_simulate; }
	bool is_FBCTuner() { return m_fbc; }
	void set_FBCTuner(bool yesno) { m_fbc = yesno; }
	bool getEnabled() { return m_enabled; }
	void setEnabled(bool enable) { m_enabled = enable; }
	void setUSBTuner(bool yesno) { m_is_usbtuner = yesno; }
	bool is_multistream();
	std::string getCapabilities();
};

#endif // SWIG

#endif
