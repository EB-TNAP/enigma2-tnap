#ifndef __lib_dvb_si2166readback_h
#define __lib_dvb_si2166readback_h

/*
 * Si2166D on HiSilicon receivers (hi-dvb.ko): what the demodulator locked (TNAP).
 *
 * The vendor driver answers FE_GET_PROPERTY with the values of the tune request:
 * FEC_AUTO and ROLLOFF_AUTO for a carrier tuned with automatic values. The chip
 * knows the modulation, code rate, roll-off and pilots of the carrier it locked
 * and gives them in its DD_STATUS and DVBS2_STATUS answers. They are read here,
 * past the driver, once per lock, and only on receivers whose wiring was measured:
 *
 *   Octagon SF8008, frontend 0: /dev/i2c-2 address 0x64, frontend 1: /dev/i2c-1 address 0x65
 *   Uclan Ustym 4K Pro: the same module with the same load parameters; taken from
 *   the SF8008 and not measured on a Ustym 4K Pro.
 *
 * The driver talks to the chip on the same bus. A read that falls into one of its
 * own exchanges gives a broken answer, so two reads must agree before the values
 * are used, and no more than a few reads are made per lock.
 *
 * Seen on the SF8008, 97.1W 4119 H 34285: 16APSK (20), code rate 25/36 (24),
 * roll-off 0.05 (6), while the driver reported APSK_16, FEC_AUTO, ROLLOFF_AUTO.
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <initializer_list>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

namespace si2166readback
{

/* The values are those of linux/dvb/frontend.h; the newer ones are given as numbers
 * because the kernel headers of these receivers do not have them. */
struct Reading
{
	bool valid = false;
	unsigned int modulation = 0, fec = 0, rolloff = 0, pilot = 0;
	bool haveFec = false, haveRolloff = false;

	bool operator==(const Reading &other) const
	{
		return valid == other.valid && modulation == other.modulation && fec == other.fec && rolloff == other.rolloff &&
			pilot == other.pilot && haveFec == other.haveFec && haveRolloff == other.haveRolloff;
	}
};

/* The answers to DD_STATUS (8 bytes) and DVBS2_STATUS (13 bytes) of a DVB-S2 carrier with data lock. */
static inline bool decode(const uint8_t *dd, const uint8_t *s2, Reading &out)
{
	out = Reading();
	for (const uint8_t *answer : {dd, s2})
		if (!(answer[0] & 0x80) || (answer[0] & 0x40)) // not ready, or an error
			return false;
	if ((dd[3] & 15) != 9 || !(dd[2] & 4) || !(s2[2] & 4)) // DVB-S2 with data lock
		return false;

	switch (s2[8] & 63) // constellation
	{
	case 3: out.modulation = 0; break;   // QPSK
	case 14: out.modulation = 9; break;  // PSK_8
	case 20: out.modulation = 10; break; // APSK_16
	case 21:
	case 26: out.modulation = 11; break; // APSK_32
	case 23: out.modulation = 16; break; // APSK_8_L
	case 24: out.modulation = 17; break; // APSK_16_L
	case 25: out.modulation = 18; break; // APSK_32_L
	default: return false;
	}

	static const signed char fec[30] = {
		-1, 1, 2, 3, 4, 5, 6, 7, 8, 11, // -, 1/2, 2/3, 3/4, 4/5, 5/6, 6/7, 7/8, 8/9, 9/10
		-1, -1, -1, 10, -1, -1,         // 1/3, 1/4 and 2/5 are left to the driver; 3/5
		24, 20, 17, 21, 15, 25, 26,     // 13/45, 9/20, 8/15, 11/20, 5/9, 26/45, 28/45
		22, 23, 27, 19, 18, 16, 28};    // 23/36, 25/36, 32/45, 13/18, 11/15, 7/9, 77/90
	unsigned int rate = s2[9] & 31;
	if (rate < sizeof(fec) && fec[rate] >= 0)
	{
		out.fec = fec[rate];
		out.haveFec = true;
	}

	static const signed char rolloff[7] = {0, 2, 1, -1, 4, 5, 6}; // 0.35, 0.25, 0.20, -, 0.15, 0.10, 0.05
	unsigned int alpha = s2[10] & 7;
	if (alpha < sizeof(rolloff) && rolloff[alpha] >= 0)
	{
		out.rolloff = rolloff[alpha];
		out.haveRolloff = true;
	}

	out.pilot = (s2[8] & 0x80) ? 0 : 1; // PILOT_ON : PILOT_OFF
	out.valid = true;
	return true;
}

/* Bus and address of the demodulator behind a frontend, false when it was not measured. */
static inline bool wiring(const char *boxtype, const char *description, int frontend, int &bus, int &address)
{
	if (strcmp(description, "Si2166D") || (strcmp(boxtype, "sf8008") && strcmp(boxtype, "ustym4kpro")))
		return false;
	if (access("/lib/modules/4.4.35/extra/hi-dvb.ko", F_OK))
		return false;
	switch (frontend)
	{
	case 0: bus = 2; address = 0x64; return true;
	case 1: bus = 1; address = 0x65; return true;
	}
	return false;
}

static inline bool command(int fd, uint8_t code, uint8_t *answer, size_t length)
{
	const uint8_t request[2] = {code, 0};
	if (write(fd, request, sizeof(request)) != (ssize_t)sizeof(request))
		return false;
	for (int tries = 0; tries < 20; ++tries)
	{
		if (read(fd, answer, length) == (ssize_t)length && answer[0] != 0xff && (answer[0] & 0x80))
			return true;
		struct timespec pause = {0, 1000000};
		nanosleep(&pause, NULL);
	}
	return false;
}

static inline bool readOnce(int fd, Reading &out)
{
	uint8_t dd[8] = {}, s2[13] = {};
	return command(fd, 0x87, dd, sizeof(dd)) && command(fd, 0x70, s2, sizeof(s2)) && decode(dd, s2, out);
}

/* Two reads that agree, or nothing. */
static inline bool read(int bus, int address, Reading &out)
{
	char device[32];
	snprintf(device, sizeof(device), "/dev/i2c-%d", bus);
	int fd = open(device, O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return false;
	Reading first, second;
	bool ok = ioctl(fd, 0x0706, address) >= 0 // I2C_SLAVE_FORCE: the driver holds the address
		&& readOnce(fd, first) && readOnce(fd, second) && first == second;
	close(fd);
	if (ok)
		out = first;
	else
		out = Reading();
	return ok;
}

}

#endif
