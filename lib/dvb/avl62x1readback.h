#ifndef __lib_dvb_avl62x1readback_h
#define __lib_dvb_avl62x1readback_h

/*
 * Availink AVL6261 on Edision receivers: what the demodulator locked (TNAP).
 *
 * The receiver can run one of several AVL6261 drivers. They answer
 * FE_GET_PROPERTY with FEC_AUTO for every DVB-S2X code rate and with ROLLOFF_AUTO
 * for a roll-off below 0.20, so a DVB-S2X carrier cannot be told from the driver.
 * The chip keeps what it locked in its status registers (0x400 and up), and they
 * are read here, whichever driver is loaded.
 *
 * One transfer reads the whole block: the register address and the data go out
 * as one I2C message pair, so the values belong together. Two reads must agree.
 *
 *   Edision OS mio 4K, frontend 0: /dev/i2c-2 address 0x14 (measured)
 *
 * Seen there, 97.1W 4119 V 34287: 16APSK (4), code rate 25/36 (26), roll-off
 * 0.05 (5), while the driver reported APSK_16, FEC_AUTO, ROLLOFF_AUTO.
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <lib/dvb/si2166readback.h>

namespace avl62x1readback
{

typedef si2166readback::Reading Reading;

static const unsigned int statusBase = 0x400, statusLength = 0x50;

/* The status block of a DVB-S2 carrier with FEC lock. Values as in linux/dvb/frontend.h. */
static inline bool decode(const uint8_t *status, Reading &out)
{
	out = Reading();
	if (status[0x0a] != 1 || status[0x0f] != 1) // FEC lock, DVB-S2
		return false;

	switch (status[0x4a]) // modulation
	{
	case 2: out.modulation = 0; break;  // QPSK
	case 3: out.modulation = 9; break;  // PSK_8
	case 4: out.modulation = 10; break; // APSK_16
	case 5: out.modulation = 11; break; // APSK_32
	default: return false;
	}

	/* avl62x1_dvbs2_code_rate. The x/180 and x/30 rates belong to the linear
	 * constellations and are given by the fraction they equal. */
	static const signed char fec[41] = {
		-1, -1, -1, 1, 10, 2, 3, 4, 5, 8, 11, // 1/4, 1/3 and 2/5 left to the driver; 1/2, 3/5, 2/3, 3/4, 4/5, 5/6, 8/9, 9/10
		-1, 24, 20, 1, 17, 21, 15, 25, 25,    // 2/9; 13/45, 9/20, 90/180, 96/180, 11/20, 100/180, 104/180, 26/45
		10, 26, 22, -1, 2, -1, 23, 27, 19,    // 18/30, 28/45, 23/36, 116/180, 20/30, 124/180, 25/36, 128/180, 13/18
		18, 18, 3, 16, 16, 28,                // 132/180, 22/30, 135/180, 140/180, 7/9, 154/180
		-1, -1, -1, -1, 17, 27};              // 11/45, 4/15, 14/45, 7/15; 8/15, 32/45
	unsigned int rate = status[0x4b];
	if (rate < sizeof(fec) && fec[rate] >= 0)
	{
		out.fec = fec[rate];
		out.haveFec = true;
	}

	static const signed char rolloff[6] = {0, 2, 1, 4, 5, 6}; // 0.35, 0.25, 0.20, 0.15, 0.10, 0.05
	unsigned int alpha = status[0x38];
	if (alpha < sizeof(rolloff))
	{
		out.rolloff = rolloff[alpha];
		out.haveRolloff = true;
	}

	out.pilot = status[0x48] == 1 ? 0 : 1; // PILOT_ON : PILOT_OFF
	out.valid = true;
	return true;
}

/* Bus and address of the demodulator behind a frontend, false when it was not measured. */
static inline bool wiring(const char *boxtype, const char *description, int frontend, int &bus, int &address)
{
	if (strncmp(description, "Availink AVL6261", 16) || strcmp(boxtype, "osmio4k") || frontend != 0)
		return false;
	bus = 2;
	address = 0x14;
	return true;
}

static inline bool readOnce(int fd, int address, Reading &out)
{
	uint8_t reg[3] = {(uint8_t)(statusBase >> 16), (uint8_t)(statusBase >> 8), (uint8_t)statusBase};
	uint8_t status[statusLength] = {};
	struct i2c_msg messages[2] = {};
	messages[0].addr = address;
	messages[0].len = sizeof(reg);
	messages[0].buf = reg;
	messages[1].addr = address;
	messages[1].flags = I2C_M_RD;
	messages[1].len = sizeof(status);
	messages[1].buf = status;
	struct i2c_rdwr_ioctl_data transfer = {messages, 2};
	return ioctl(fd, I2C_RDWR, &transfer) == 2 && decode(status, out);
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
	bool ok = readOnce(fd, address, first) && readOnce(fd, address, second) && first == second;
	close(fd);
	out = ok ? first : Reading();
	return ok;
}

}

#endif
