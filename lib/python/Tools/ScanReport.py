import re

# One stream of events from Components/ServiceScan.py, two outputs: a text report
# that is appended while the scan runs, so whatever was scanned is on disk even if
# the box goes down, and an HTML version written once at the end.
# The calls come from C++ signal callbacks, where an exception takes enigma2 down:
# every public method is guarded, and a failing report never disturbs the scan.

SERVICE_TYPES = {0x01: "TV", 0x02: "Radio", 0x0A: "Radio", 0x0C: "Data", 0x11: "TV HD", 0x16: "TV", 0x19: "TV HD", 0x1F: "TV HEVC", 0x20: "TV HEVC", 0x64: "Data"}
SATELLITE_TRANSPONDER = re.compile(r"(DVB-S\S*(?: \S+)?) +(\d+(?:\.\d+)?)([HVLR ]) / (\d+) / (\S+) ?(.*)")


def guarded(method):
	def call(self, *args, **kwargs):
		try:
			return method(self, *args, **kwargs)
		except Exception as err:
			print("[ScanReport] %s: %s" % (method.__name__, err))
	return call


class ScanReport:
	WIDTH = 140
	COLUMNS = "  %4s  %-3s  %-9s %-36s %-16s %-7s %-16s %-4s %s"

	def __init__(self):
		self.path = None
		self.title = ""
		self.fields = []
		self.tps = []
		self.summary = []
		self.known = None  # transponders of the channel list before this scan
		self.position = None  # orbital position of the satellite being scanned
		self.satellite = ""

	@staticmethod
	def _label(label, col=24):
		return "  " + (str(label) + " ").ljust(col, ".") + " "

	@staticmethod
	def _clean(value):
		# Names come off the air: no control characters, no padding.
		return " ".join("".join(c if c.isprintable() else " " for c in str(value)).split())

	def _append(self, *lines):
		if self.path:
			with open(self.path, "a", encoding="utf-8", errors="replace") as f:
				f.write("\n".join(lines) + "\n")

	@staticmethod
	def _serviceType(ref):
		value = int(ref.split(":")[2], 16)
		return SERVICE_TYPES.get(value, "Type 0x%02X" % value)

	@staticmethod
	def _names(names, limit=8):
		rest = len(names) - limit
		return ", ".join(names[:limit]) + (" and %d more" % rest if rest > 0 else "")

	@staticmethod
	def _audioText(service):
		streams, languages = service["audio"], service["languages"]
		if not streams or streams == "0":
			return ""
		if not languages:
			return streams
		return languages if streams == "1" else "%s: %s" % (streams, languages)

	@staticmethod
	def _transponderLine(tp):
		if tp["frequency"]:
			return "%-12s %6s kS/s   %-16s FEC %s%s" % (tp["frequency"], tp["rate"], tp["system"], tp["fec"], ("   " + tp["stream"]) if tp["stream"] else "")
		return tp["text"]

	@staticmethod
	def _systemText(tp):
		return " ".join(x for x in (tp["system"], tp["stream"]) if x)

	@staticmethod
	def _networkText(tp):
		name, position, verified = tp["network"]
		# Feeds often carry a made-up position, so only a confirmed one is shown.
		return ", ".join(x for x in (name, position) if x) if verified else "%s  (unconfirmed)" % name

	@guarded
	def loadKnown(self, path):
		# The channel list as it was saved before this scan (lamedb, format 4).
		self.known = None
		with open(path, encoding="utf-8", errors="replace") as f:
			lines = iter(f.read().splitlines())
		if next(lines, "") != "eDVB services /4/":
			return
		known = {}
		for line in lines:
			if line == "transponders":
				break
		for line in lines:
			if line == "end":
				break
			key, data = line.strip(), next(lines, "").split()
			next(lines, "")  # the closing slash
			if len(data) == 2 and data[0] == "s":
				frequency, rate, polarisation, fec, position = [int(x) for x in data[1].split(":")[:5]]
				known[key] = {"frequency": frequency, "polarisation": polarisation % 2, "position": position % 3600, "services": {}}
		for line in lines:
			if line == "services":
				break
		for line in lines:
			if line == "end":
				break
			sid, namespace, tsid, onid, kind = line.split(":")[:5]
			name = self._clean(next(lines, ""))
			next(lines, "")  # provider and flags
			tp = known.get("%s:%s:%s" % (namespace, tsid, onid))
			if tp:
				tp["services"][(int(sid, 16), int(tsid, 16))] = (name, int(kind))
		self.known = known

	def _compare(self, tp):
		# What this scan changes on the transponder. None: nothing to compare with.
		if self.known is None or not tp["frequency"] or self.position is None:
			return
		frequency, polarisation = tp["frequency"].split()
		tolerance = min(max(int(tp["rate"]) / 4, 300), 2000)  # LNB drift, yet narrow carriers stay apart
		before = [known for known in self.known.values() if known["position"] == self.position and known["polarisation"] == "HVLR".index(polarisation) % 2
			and abs(known["frequency"] - float(frequency) * 1000) <= tolerance]
		services = {}
		for known in before:
			services.update(known["services"])
		tp["isNew"] = not services
		# A channel that got another ID on the same transponder is neither new nor missing.
		names = set(name for name, kind in services.values() if name)
		found, foundNames = set(), set(service["name"] for service in tp["services"])
		for service in tp["services"]:
			ref = service["ref"].split(":")
			key = (int(ref[3], 16), int(ref[4], 16))
			found.add(key)
			service["new"] = key not in services and service["name"] not in names
		# Data services are left out, nobody misses them.
		tp["missing"] = [name or "SID %d" % key[0] for key, (name, kind) in sorted(services.items()) if key not in found and name not in foundNames and kind not in (12, 100)]

	@guarded
	def begin(self, path, title, fields):
		self.path = path
		self.title = self._clean(title)
		self.fields = [(label, self._clean(value)) for label, value in fields if value not in ("", None)]
		self.tps = []
		self.summary = []
		bar = "=" * self.WIDTH
		try:
			with open(path, "w", encoding="utf-8", errors="replace") as f:
				f.write("\n".join([bar, "  " + self.title, bar] + [self._label(label) + value for label, value in self.fields]) + "\n")
		except OSError:
			self.path = None
			raise

	@guarded
	def tpStart(self, number, text):
		tp = {"num": number, "text": self._clean(text), "frequency": "", "rate": "", "system": "", "fec": "", "stream": "",
			"services": [], "isNew": False, "missing": [], "network": None, "heard": None, "notes": [], "snr": "", "strength": "", "locked": None, "time": ""}
		match = SATELLITE_TRANSPONDER.fullmatch(tp["text"])
		if match:
			system, frequency, polarisation, rate, fec, stream = match.groups()
			tp.update(frequency=("%s %s" % (frequency, polarisation)).strip(), rate=rate, system=system, fec={"AUTO": "auto", "NONE": "none"}.get(fec, fec), stream=stream)
		self.tps.append(tp)
		bar = "-" * self.WIDTH
		self._append("", bar, "  Tp# %-4s %s" % (number, self._transponderLine(tp)), bar)

	@guarded
	def service(self, index, name, ref, details=""):
		if not self.tps:
			return
		provider, video, audio, languages, encrypted = (details.split("\t") + [""] * 5)[:5]
		if " SID 0x" in name:
			provider = ""  # made up by the scanner, like the name
		self.tps[-1]["services"].append({"index": index, "name": self._clean(name), "type": self._serviceType(ref), "ref": ref, "provider": self._clean(provider),
			"video": video, "audio": audio, "languages": ", ".join(x for x in self._clean(languages).lower().split(",") if x not in ("", "und")), "encrypted": bool(encrypted), "new": False})

	@guarded
	def nit(self, name, position, verified):
		if not self.tps or not (name or position and verified):
			return
		network = (self._clean(name or ""), position or "", verified)
		# The filter is set while the tuner still leaves the previous transponder,
		# so the same unconfirmed name twice in a row is most likely a remnant.
		if not verified and len(self.tps) > 1 and self.tps[-2]["heard"] == network[0]:
			return
		self.tps[-1].update(network=network, heard=network[0])

	@guarded
	def note(self, text):
		if self.tps:
			self.tps[-1]["notes"].append(self._clean(text))

	@guarded
	def tpSignal(self, snr, strength, locked, time):
		# The last event of a transponder: write what belongs below its channels.
		if not self.tps:
			return
		tp = self.tps[-1]
		snr = re.sub(r"\s*db$", " dB", str(snr), flags=re.I)
		if locked and re.fullmatch(r"0(\.0*)? dB", snr):
			snr = "not measured"  # done before the tuner had a value
		tp.update(snr=snr, strength="not measured" if strength is None else "%s %%" % strength, locked=locked, time=time)
		self._compare(tp)
		lines = []
		if tp["services"]:
			lines.append((self.COLUMNS % ("#", "", "Type", "Channel", "Provider", "Video", "Audio", "Enc.", "Service reference")).rstrip())
		for service in tp["services"]:
			lines.append(self.COLUMNS % (service["index"], "new" if service["new"] else "", service["type"], service["name"],
				service["provider"][:16], service["video"], self._audioText(service).replace(", ", ",")[:16], "yes" if service["encrypted"] else "", service["ref"]))
		if not tp["services"]:
			lines.append("  No channels found, it may carry data only" if locked else "  No channels found: the tuner did not lock")
		lines.append(self._label("Signal", 12) + ("SNR %s   Strength %s   Locked   %s" % (tp["snr"], tp["strength"], time) if locked else "Not locked   %s" % time))
		if tp["network"]:
			lines.append(self._label("Network", 12) + self._networkText(tp))
		if tp["isNew"] and tp["services"]:
			lines.append(self._label("New", 12) + "Not in the channel list before this scan")
		if tp["missing"]:
			lines.append(self._label("Missing", 12) + self._missingText(tp))
		lines += [self._label("Note", 12) + note for note in tp["notes"]]
		self._append(*lines)

	def _missingText(self, tp):
		count = len(tp["missing"])
		return "%d known channel%s not found: %s" % (count, "" if count == 1 else "s", self._names(tp["missing"]))

	def _attention(self):
		found = []
		for tp in self.tps:
			where = "Tp# %s, %s" % (tp["num"], " ".join(x for x in (tp["frequency"], tp["stream"]) if x) or tp["text"])
			found += [(tp["num"], "%s: %s" % (where, note)) for note in tp["notes"]]
			if tp["missing"]:
				found.append((tp["num"], "%s: %s" % (where, self._missingText(tp))))
			if not tp["services"]:
				found.append((tp["num"], "%s: %s" % (where, "no channels, may carry data only" if tp["locked"] else "no lock")))
		return found

	@guarded
	def finish(self, channels, tv, radio, scanned, total, time_label, time_text, phases=()):
		services = [service for tp in self.tps for service in tp["services"]]
		kinds = [service["type"] for service in services]
		radio, data = kinds.count("Radio"), len([kind for kind in kinds if kind[:4] in ("Data", "Type")])
		self.summary = [("Channels", "%s  (TV %d, radio %d, data %d)" % (channels, len(kinds) - radio - data, radio, data)),
			("Encrypted", len([service for service in services if service["encrypted"]]))]
		if self.known is not None and self.position is not None:
			self.summary.append(("Against channel list", "%d new, %d missing" % (len([service for service in services if service["new"]]), sum(len(tp["missing"]) for tp in self.tps))))
		self.summary.append(("Transponders", "%s of %s scanned, %d with channels" % (scanned, total, len([tp for tp in self.tps if tp["services"]]))))
		self.summary += list(phases) + [(time_label, time_text)]
		bar, line = "=" * self.WIDTH, "-" * self.WIDTH
		lines = ["", "", bar, "  OVERVIEW", bar]
		if any(tp["frequency"] for tp in self.tps):
			lines += ["  Tp#   Frequency      kS/s   System                    FEC     SNR            Channels", line]
		for tp in self.tps:
			if tp["frequency"]:
				lines.append("  %-5s %-12s %6s   %-24s  %-6s  %-12s %10d" % (tp["num"], tp["frequency"], tp["rate"], self._systemText(tp), tp["fec"], tp["snr"] if tp["locked"] else "no lock", len(tp["services"])))
			else:
				lines.append("  %-5s %-57s  %-12s %10d" % (tp["num"], tp["text"], tp["snr"] if tp["locked"] else "no lock", len(tp["services"])))
		attention = self._attention()
		if attention:
			lines += ["", "  WORTH CHECKING", line] + ["  " + text for number, text in attention]
		lines += ["", "  SUMMARY", line] + [self._label(label) + str(value) for label, value in self.summary] + [bar]
		self._append(*lines)

	CSS = (
		":root{color-scheme:light dark;--bg:#f5f6f8;--card:#fff;--line:#dde1e6;--text:#1c232b;--dim:#5d6873;--head:#1d4f91;--good:#1d7a35;--bad:#b3261e;--warn:#8a5a00;--warnbg:#fff4d9}"
		"@media(prefers-color-scheme:dark){:root{--bg:#101418;--card:#171d23;--line:#2a333c;--text:#d8dde2;--dim:#98a3ae;--head:#ffc64a;--good:#62cc62;--bad:#ff7b72;--warn:#f0c050;--warnbg:#33290f}}"
		"*{box-sizing:border-box}body{margin:0;padding:24px;background:var(--bg);color:var(--text);font:14px/1.45 'Segoe UI',Roboto,Helvetica,Arial,sans-serif}"
		"main{max-width:1080px;margin:auto}h1{font-size:24px;margin:0}h2{font-size:16px;margin:28px 0 8px}h3{font-size:15px;margin:0;padding:10px 14px;border-bottom:1px solid var(--line)}"
		".sub{color:var(--dim);margin:2px 0 18px}.card{background:var(--card);border:1px solid var(--line);border-radius:8px;margin:0 0 14px;overflow-x:auto}"
		"table{border-collapse:collapse;width:100%}th{color:var(--dim);font-weight:600;text-align:left}th,td{padding:5px 14px;border-bottom:1px solid var(--line);white-space:nowrap}"
		"tr:last-child td{border-bottom:0}td.w{white-space:normal}.n{text-align:right;font-variant-numeric:tabular-nums}.k{color:var(--dim);width:1%}"
		".ref{color:var(--dim);font:12px Consolas,'DejaVu Sans Mono',monospace}a{color:var(--head)}.foot{padding:9px 14px;color:var(--dim)}.foot b{color:var(--text)}"
		".tag{display:inline-block;margin-left:8px;padding:0 7px;border:1px solid var(--line);border-radius:9px;font-size:12px;color:var(--dim)}.tag.good{color:var(--good)}.good{color:var(--good)}.bad{color:var(--bad)}.warn{background:var(--warnbg);color:var(--warn);padding:9px 14px}.warn a{color:inherit}"
		"@media print{body{background:#fff;padding:0}.card{break-inside:avoid}}"
	)

	@staticmethod
	def _esc(value):
		return str(value).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace('"', "&quot;")

	def _pairs(self, pairs):
		return "<div class=\"card\"><table>%s</table></div>" % "".join("<tr><td class=\"k\">%s</td><td class=\"w\">%s</td></tr>" % (self._esc(label), self._esc(value)) for label, value in pairs)

	@guarded
	def writeHtml(self, path):
		esc = self._esc
		fields = dict(self.fields)
		satellite = fields.get("Satellite", "")
		out = ["<!DOCTYPE html>", "<html lang=\"en\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">",
			"<title>%s</title><style>%s</style></head><body><main>" % (esc(" - ".join(x for x in (self.title, satellite) if x)), self.CSS),
			"<h1>%s</h1><p class=\"sub\">%s</p>" % (esc(satellite or self.title), esc(" - ".join(x for x in (self.title if satellite else "", fields.get("Date", "")) if x)))]
		attention = self._attention()
		if attention:
			out.append("<div class=\"card warn\"><b>Worth checking</b>%s</div>" % "".join("<br><a href=\"#tp%s\">%s</a>" % (esc(number), esc(text)) for number, text in attention))
		out.append(self._pairs(self.summary))
		out.append("<h2>Overview</h2><div class=\"card\"><table><tr><th>Tp#</th><th>Frequency</th><th class=\"n\">kS/s</th><th>System</th><th>FEC</th><th class=\"n\">SNR</th><th class=\"n\">Channels</th></tr>")
		for tp in self.tps:
			signal = esc(tp["snr"]) if tp["locked"] else "<span class=\"bad\">no lock</span>"
			if tp["frequency"]:
				cells = "<td><a href=\"#tp%s\">%s</a></td><td class=\"n\">%s</td><td>%s</td><td>%s</td>" % tuple(esc(x) for x in (tp["num"], tp["frequency"], tp["rate"], self._systemText(tp), tp["fec"]))
			else:
				cells = "<td colspan=\"4\"><a href=\"#tp%s\">%s</a></td>" % (esc(tp["num"]), esc(tp["text"]))
			out.append("<tr><td>%s</td>%s<td class=\"n\">%s</td><td class=\"n\">%d</td></tr>" % (esc(tp["num"]), cells, signal, len(tp["services"])))
		out.append("</table></div><h2>Transponders</h2>")
		for tp in self.tps:
			out.append("<section class=\"card\" id=\"tp%s\"><h3>Tp# %s &nbsp; %s</h3>" % (esc(tp["num"]), esc(tp["num"]), esc(re.sub(" {2,}", " · ", self._transponderLine(tp)))))
			out += ["<div class=\"warn\">%s</div>" % esc(text) for text in tp["notes"] + ([self._missingText(tp)] if tp["missing"] else [])]
			if tp["services"]:
				out.append("<table><tr><th class=\"n\">#</th><th>Type</th><th>Channel</th><th>Provider</th><th>Video</th><th>Audio</th><th>Service reference</th></tr>")
				for service in tp["services"]:
					tags = ("<span class=\"tag good\">new</span>" if service["new"] else "") + ("<span class=\"tag\">encrypted</span>" if service["encrypted"] else "")
					out.append("<tr><td class=\"n k\">%s</td><td class=\"k\">%s</td><td class=\"w\">%s%s</td><td>%s</td><td>%s</td><td>%s</td><td class=\"ref\">%s</td></tr>" % (
						esc(service["index"]), esc(service["type"]), esc(service["name"]), tags, esc(service["provider"]), esc(service["video"]), esc(self._audioText(service)), esc(service["ref"])))
				out.append("</table>")
			else:
				out.append("<div class=\"foot\">%s</div>" % ("No channels found, it may carry data only" if tp["locked"] else "No channels found: the tuner did not lock"))
			network = " &nbsp; Network <b>%s</b>" % esc(self._networkText(tp)) if tp["network"] else ""
			signal = "SNR <b>%s</b> &nbsp; Strength <b>%s</b> &nbsp; <span class=\"good\">Locked</span>" % (esc(tp["snr"]), esc(tp["strength"])) if tp["locked"] else "<span class=\"bad\">Not locked</span>"
			out.append("<div class=\"foot\">%s &nbsp; %s%s</div></section>" % (signal, esc(tp["time"]), network))
		out.append("<h2>Receiver</h2>" + self._pairs([field for field in self.fields if field[0] not in ("Satellite", "Date")]))
		out.append("</main></body></html>")
		with open(path, "w", encoding="utf-8", errors="replace") as f:
			f.write("\n".join(out))
