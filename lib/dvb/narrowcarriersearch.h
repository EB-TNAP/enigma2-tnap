#ifndef __lib_dvb_narrowcarriersearch_h
#define __lib_dvb_narrowcarriersearch_h

#include <cstring>

/*
 * Frequency steps for satellite carriers too narrow for the demodulator to
 * find on its own.
 *
 * Measured on an Octagon SF8008 (Si2166D, hi-dvb.ko with the kHz tuner PLL)
 * with a 149 ksym/s DVB-S carrier: it locks in 4.7 to 5.3 seconds when the
 * tuning is within 40 kHz of the carrier and never when it is 60 kHz or more
 * away, whatever AFC range the demodulator is given. A 320 ksym/s carrier
 * locks 250 kHz away. An LNB drifts further than 40 kHz with temperature, so
 * a stored narrow transponder stops locking although the carrier is there.
 *
 * While such a tune has no lock, the frontend retunes at offsets either side
 * of the stored frequency. All of it happens inside the lock timeout the tune
 * already has, so a carrier that is absent takes no longer to fail.
 *
 * Offsets are in kHz and are added to the tuner (IF) frequency. The order is
 * the stored frequency, the offset that locked last time on this frontend,
 * then growing steps either side. After the last one the list starts again:
 * the dish may still have been moving during the first round.
 */
class NarrowCarrierSearch
{
public:
	enum {
		maximumRate = 200000, /* sym/s: wider carriers lock without help */
		stepsPerSide = 4,
		maximumOffsets = 2 * stepsPerSide + 2
	};

	NarrowCarrierSearch() : m_count(0), m_index(0), m_rate(0), m_last(0) {}

	/* A new tune. Without "wanted", or for a wider carrier, no search. */
	void start(unsigned int symbol_rate, bool wanted)
	{
		m_count = m_index = 0;
		m_rate = symbol_rate;
		if (!wanted || symbol_rate == 0 || symbol_rate >= (unsigned int)maximumRate)
			return;
		const int step = stepKhz(symbol_rate);
		m_offsets[m_count++] = 0;
		if (m_last)
			m_offsets[m_count++] = m_last;
		for (int k = 1; k <= stepsPerSide; ++k)
			for (int sign = 1; sign >= -1; sign -= 2)
				if (sign * k * step != m_last)
					m_offsets[m_count++] = sign * k * step;
	}

	void stop() { m_count = m_index = 0; }
	bool active() const { return m_count > 0; }

	/* kHz to add to the tuner frequency for the present attempt. */
	int offset() const { return m_count ? m_offsets[m_index % m_count] : 0; }

	/* True until every offset has been tried once. */
	bool firstRound() const { return m_index < m_count; }

	/* Milliseconds to wait for a lock at the present attempt. The stored
	   frequency gets half as long again: it is right most of the time. */
	int dwell() const
	{
		int ms = dwellMs(m_rate);
		return m_index == 0 ? ms + ms / 2 : ms;
	}

	/* The next attempt. False when there is no search. */
	bool next()
	{
		if (!m_count)
			return false;
		++m_index;
		return true;
	}

	/* The present attempt locked: try its offset early next time. */
	void locked()
	{
		if (m_count)
			m_last = offset();
		stop();
	}

	int lastOffset() const { return m_last; }

	/* The Octagon SF4008 (Si21662, linuxtv.ko with the kHz tuner PLL) needs 4.8
	   to 5.0 seconds for the same 149 ksym/s carrier, and its driver reports
	   FE_TIMEDOUT at 5.0 while the demodulator goes on. */
	static bool earlyTimeout(const char *boxtype, const char *description)
	{
		return !strcmp(boxtype, "sf4008") && !strcmp(description, "Si21662");
	}

	/* The lock window is about a quarter of the symbol rate either side
	   (40 kHz at 149 ksym/s). Steps of 47 percent leave adjoining windows
	   overlapping. */
	static int stepKhz(unsigned int symbol_rate)
	{
		int step = (int)(symbol_rate / 1000 * 47 / 100);
		return step < 20 ? 20 : step;
	}

	/* 4.7 to 5.3 seconds were measured at 149 ksym/s; 7 are allowed there,
	   more for narrower carriers. */
	static int dwellMs(unsigned int symbol_rate)
	{
		if (symbol_rate < 1000)
			return 12000;
		int ms = (int)(1043000000u / symbol_rate);
		return ms < 5000 ? 5000 : ms > 12000 ? 12000 : ms;
	}

private:
	int m_offsets[maximumOffsets];
	int m_count, m_index;
	unsigned int m_rate;
	int m_last;
};

#endif
