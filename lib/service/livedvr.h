#ifndef __lib_service_livedvr_h
#define __lib_service_livedvr_h

#include <cstdint>
#include <istream>
#include <string>
#include <string_view>

namespace LiveDvr
{
constexpr int packetSize = 188;
constexpr int64_t ptsPeriod = int64_t{1} << 33;

inline bool supported(std::string_view brand, std::string_view family, std::string_view model)
{
	return (brand == "edision" && family == "bcm72604") ||
		(brand == "octagon" && family == "bcm7251s" && model == "sf4008");
}

inline bool listed(std::istream &list, std::string reference)
{
	const auto lowerHex = [](std::string &text) {
		for (auto &c : text)
			if (c >= 'A' && c <= 'F')
				c += 'a' - 'A';
	};
	lowerHex(reference);
	for (std::string line; std::getline(list, line);)
	{
		const auto comment = line.find('#');
		if (comment != std::string::npos)
			line.erase(comment);
		const auto begin = line.find_first_not_of(" \t\r");
		if (begin == std::string::npos)
			continue;
		line = line.substr(begin, line.find_last_not_of(" \t\r") - begin + 1);
		lowerHex(line);
		if (line == reference)
			return true;
	}
	return false;
}

inline int64_t difference(int64_t ahead, int64_t behind)
{
	const int64_t wrapped = (ahead - behind) & (ptsPeriod - 1);
	return wrapped >= ptsPeriod / 2 ? wrapped - ptsPeriod : wrapped;
}

inline int packetPid(const uint8_t *packet)
{
	return ((packet[1] & 31) << 8) | packet[2];
}

inline bool payloadStart(const uint8_t *packet)
{
	return (packet[1] & 64) && (packet[3] & 16);
}

inline bool videoAccessPoint(const uint8_t *packet)
{
	return payloadStart(packet) && (packet[3] & 32) &&
		packet[4] >= 1 && packet[4] <= 182 && (packet[5] & 64);
}

inline int64_t audioPts(const uint8_t *packet)
{
	if (packet[0] != 0x47 || (packet[1] & 0x80) || (packet[3] & 0xc0) || !payloadStart(packet))
		return -1;
	const auto offset = 4 + ((packet[3] & 32) ? 1 + packet[4] : 0);
	if (offset + 14 > packetSize)
		return -1;
	const auto *pes = packet + offset;
	if (pes[0] || pes[1] || pes[2] != 1 || !(pes[7] & 128) || pes[8] < 5)
		return -1;
	const auto *pts = pes + 9;
	if (!(pts[0] & pts[2] & pts[4] & 1))
		return -1;
	return (int64_t(pts[0] & 14) << 29) | (int64_t(pts[1]) << 22) |
		(int64_t(pts[2] & 254) << 14) | (int64_t(pts[3]) << 7) | (pts[4] >> 1);
}
}

#endif
