#!/usr/bin/env python
#

import json
from ulp import ULP
import time, sys,json
import settings

is_rasp   = sys.platform.startswith('linux')
if is_rasp: import alsaaudio
spk_name_def = "USB Audio Device"

class HPSUB(ULP):
	debug_cids = []
	debug_bids = []
	cm108_cidx = None
	port_485 = None
	volume = -1

	def __init__(self, **args):
		port_list = [
			"COM16",
		]

		if is_rasp:
			port_list = [
				"/dev/ttyUSB0",
				"/dev/ttyUSB1",
			]

		if "debug_bids" in args: self.debug_bids = args["debug_bids"]
		if "debug_cids" in args: self.debug_cids = args["debug_cids"]
		args["port_list"] = port_list
		args["baud"] = 921600
		ULP.__init__(self, "HPSUB", **args)
		self.query("*RST")
		time.sleep(0.1)
		#self.query("*IDN?", debug=1)
		self.ssid = self.cmd_ssid()
		self.board  = self.cmd_idn("board")
		self.soft = self.cmd_idn("soft")
		self.rasp = self.cmd_rasp()
		#if self.rasp == 0:
		rasp = int(self.soft, 16)
		self.rasp = self.cmd_rasp(rasp)

		if is_rasp:
			self.log("Detected audio cards:")
			for i in alsaaudio.card_indexes():
				name, longname = alsaaudio.card_name(i)
				self.log("#%d: %s(%s)" % (i, name, longname))
				if spk_name_def in name: self.cm108_cidx = i
			self.cmd_volume(0.1)

			port_list.remove(self.port)
			self.port_485 = port_list[0]

		self.log("port_hpsub = '%s'" % self.port)
		self.log("port_hp485 = '%s'" % self.port_485)
		self.log("ssid = '0x%04x(%d)'" % (self.ssid, self.ssid))
		self.log("rasp = 0x%08X" % self.rasp)
		self.log("hw  = %d" % self.board)
		self.log("sw  = '%s'" % self.soft)

	def cmd_volume(self, vol):
		"""
		vol := 0.000 - 1.000
		"""
		if self.volume != vol:
			assert self.cm108_cidx is not None
			mixer = alsaaudio.Mixer(cardindex = self.cm108_cidx, control = u'PCM')
			mixer.setvolume(int(vol * 100))
			mixer.setmute(0)
			mixer.close()
			self.volume = vol

	def cmd_idn(self, type = ""):
		"""
		HPSUB# *IDN?
		<+0, {'board':3593, 'name':'HPSUB', 'soft':'2fac7cb(2022-01-26 17:25:51)', 'app':''}
		"""
		return self.query_json("*IDN? %s" % type)

	def cmd_ssid(self, ssid = None):
		"""
		HPSUB# hpsub ssid
		<+0, {'ssid':34, 'hwid':20, 'dbm':20, 'kbps':100, 'freq':433.125, 'wait':50}
		"""
		if ssid:
			cmdline = "hpsub ssid %d" % ssid
			self.query_and_verify(cmdline)
		else:
			cmdline = "hpsub ssid"
			echo = self.query_json(cmdline)
			return echo["ssid"]

	def cmd_rasp(self, rasp = None):
		cmdline = "hpsub rasp"
		if rasp is not None:
			cmdline = "hpsub rasp %d" % rasp
		rasp = self.query_and_verify(cmdline)
		return int(rasp, 16)

	def modbus(self, yes = True):
		if yes: self.gpio_set("485_SEL", 0)
		else: self.gpio_set("485_SEL", 1)

	def cmd_tick(self, tick = 0, ncids = None, **args):
		stop_req = 1 if ncids == 0 else 0
		if 0:
			if "key" in args: key = args["key"]
			else:
				key = (settings.key >> 1) ^ 0x755e61d
				key = (key ^ self.rasp) << 1

			stop_req = key | stop_req
		else:
			key = settings.key
			if "key" in args: key = args["key"]
			key = (settings.key >> 1) ^ 0x755e61d
			key = key ^ self.rasp
			stop_req = (key << 1) | stop_req

		cmdline = "hpsub tick %d %d" % (stop_req, tick)
		ecode, emsg = self.query_and_parse(cmdline, debug = 0)
		if ecode: self.log(emsg)

	def cmd_warn_sub(self, sid = 0):
		"""
		19:52:43.796;    HPSUB; # warn sub 0
		19:52:43.806;    HPSUB; <+0, OK!
		"""
		cmdline = "warn sub %d" % sid
		self.query_and_verify(cmdline, debug = True)

	def cmd_warn_base(self, bid_list):
		bid_list = " ".join(list(map(lambda x: str(x), bid_list)))
		cmdline = "warn base %s" % bid_list
		self.query(cmdline, debug = True) #do not verify because base may lost

	def cmd_warn_card(self, cid_list):
		cid_list = " ".join(list(map(lambda x: str(x), cid_list)))
		cmdline = "warn card %s" % cid_list

		#hpsub warn fifo full??? it could accept 16 warn cards
		self.query_and_verify(cmdline, debug = True)

	def cmd_show(self):
		def parse_base_info(word):
			"""
			typedef union {
				struct {
					uint16_t bid  : 10;
					uint16_t vbat : 6; //0..63, unit: *100mV, base voltage

					uint16_t used : 8; //nr of cards inside base
					uint16_t ncid : 4; //range: 0-15, nr of cards following
					uint16_t warn : 1;
					uint16_t stop : 1;
				};
				uint32_t word;
			} hp433_rpt_t;
			"""
			bid  = ((word >>  0) & 0x3FF)
			vbat = ((word >> 10) & 0x3F) / 10.0
			used = ((word >> 16) & 0xFF)
			warn = ((word >> 28) & 0x01)
			stop = ((word >> 29) & 0x01)

			ecode = 0
			return {"bid": bid, "vbat": vbat, "used": used, "warn": warn, "stop": stop, "ecode": ecode}

		"""
		HPSUB: TX hpsub show
		HPSUB: RX <+0, [131101,0,0,0,0]
		"""
		tick = time.time()
		base_word_list = self.query_json("hpsub show")

		report_list = []
		for word in base_word_list:
			if word:
				report = parse_base_info(word)
				report["sid"] = self.ssid
				report["tick"] = tick
				if self.debug and report["bid"] in self.debug_bids:
					print("%s" % str(report))
				report_list.append(report)
		return report_list

	def parse_card_info(self, word):
		"""
		typedef union {
			struct {
				uint16_t cid  : 13; //range: 1..8191
				uint16_t qosl : 3;

				uint16_t vbat : 6; //0..63, unit: *100mV
				uint16_t qosh : 2;

				bit0: _alarm: 1; //<lsb> =!alarm
				bit1: motionless : 1; //alarm - motionless
				bit2: alarm : 1; //alarm - user
				bit3: : 1;
				bit4: freefall : 1; //alarm - free fall
				bit5: active : 1;
				bit6: : 1;
				bit7: _freefall: 1; //<msb> =!freefall
			};
			uint32_t word;
		} hp433_rpt_card_t;

		hex(573046789) -> '0x22280005'
		"""
		cid  = ((word >>  0) & 0x1FFF)
		vbat = ((word >> 16) & 0x3F) / 10.0

		qosl = ((word >> 13) & 0x07)
		qosh = ((word >> 22) & 0x03)
		qos  = qosl + (qosh << 3)

		status_byte = (word >> 24) & 0xFF
		_alarm    = (status_byte >> 0) & 0x01
		alarm     = (status_byte >> 2) & 0x01
		_freefall = (status_byte >> 7) & 0x01
		freefall  = (status_byte >> 4) & 0x01

		warn_status = []
		if status_byte & (1 << 1): warn_status.append("Q")
		if status_byte & (1 << 4): warn_status.append("D")
		if status_byte & (1 << 2): warn_status.append("A")

		warn_type = "-"
		if len(warn_status) > 0: warn_type = warn_status[0]
		active = 1 if (status_byte & (1 << 5)) else 0

		mask_warn = (1 << 1) | (1 << 2) | (1 << 4)
		mask_rssi = (1 << 5)
		raw = "0x%08X" % word
		code = word & (0x00000000 | (mask_warn << 24)) #with warn info only
		word = word & (0x00FFFFFF | (mask_rssi << 24)) #without warn info

		passed = True
		if (vbat > 4.5) or (vbat < 2.00):
			self.log("vbat(=%.1fV) exception!!!" % vbat)
			passed = False
		if _alarm != int(not(alarm)):
			self.log("'A' bit mismatch!!!")
			passed = False
		if _freefall != int(not(freefall)):
			self.log("'D' bit mismatch!!!")
			passed = False
		if len(warn_status) > 1:
			if not (("Q" in warn_status) and ("D" in warn_status)):
				# Q + D  ok
				# Q + A  not ok
				# A + D  not ok
				self.log("too many alarm status(%s)!!!" % str(warn_status))
				passed = False
		if cid > 6000:
			self.log("cid(=0x%04X/%d) is too big!!!" % (cid, cid))
			passed = False

		rpt = {"cid": cid, "vbat": vbat, "warn": warn_type, "active": active, "word":word, "code":code, "qos": qos, "raw": raw}
		return passed, rpt

	def cmd_read(self):
		"""
		hpsub read 10
		<+0, {'bid': 1, 'rpts':[573046869,]}
		"""
		tick = int(time.time())
		result = self.query_json("hpsub read 3", debug=0)
		report_list = []
		if result:
			bid = result["bid"]
			card_word_list = result["rpts"]
			for word in card_word_list:
				if word:
					passed, report = self.parse_card_info(word)
					report["bid"] = bid
					report["tick"] = tick
					if not passed:
						self.log("======illegal card report======")
						self.log(report)
					else:
						report_list.append(report)
						if self.debug and report["cid"] in self.debug_cids:
							self.log(str(report))
		return report_list

	def cmd_soft(self, bid):
		"""
		HPSUB# hpsub soft 1
		<-101, cmd para error
		HPSUB# hpsub soft 4
		<+0, 01179b42
		"""
		cmdline = "hpsub soft %d" % bid
		ecode, base_version = self.query_and_parse(cmdline)
		if ecode == 0:
			return base_version

if __name__ == '__main__':
	"""
	hpsub ssid        query ssid of hpsub
	hpsub ssid 27     change ssid of hpsub to 27
	hpsub parse 614DF60102270804
	"""
	hpsub = HPSUB(debug = 0)
	hpsub.modbus(True)

	def cmd_ssid(argv):
		ssid_to_set = None
		if len(argv) > 2:
			ssid_to_set = sys.argv[2].upper()
			if "0X" in ssid_to_set: ssid_to_set = int(ssid_to_set, 16)
			else: ssid_to_set = int(sys.argv[2])
			if ssid_to_set != hpsub.ssid:
				hpsub.cmd_ssid(ssid_to_set)
				hpsub.nvm_save()
				hpsub.reset()
				time.sleep(0.1)
		ssid = hpsub.cmd_ssid()
		setk = (((1 << ssid) - 1) ^ 0x755e61d) << 1
		code = (((1 << ssid) - 1) ^ hpsub.rasp) << 1
		if ssid <= 32: hpsub.log("0x%08X(0x%08X)" % (code, setk))
		print("ssid=%d" % ssid)
		hpsub.query("*RST")

	def cmd_warn(argv):
		"""
		hpsub warn sub  xxx
		hpsub warn base xxx
		hpsub warn card xxx
		"""
		if argv[2] not in ["sub", "base", "card"]:
			return "subcmd error(warn %s???)" % argv[2]

		cmdline = " ".join(argv[1:])
		hpsub = HPSUB(debug = True)
		hpsub.query(cmdline)

	def cmd_parse(argv):
		word = argv[2]
		if len(word) == 16: word = word[8:]
		if len(word) != 8:
			hpsub.log("illegal word length! try:")
			hpsub.log("./hpsub.py parse 000000002261A200 or 2261A200")
			sys.exit(-1)

		passed, report = hpsub.parse_card_info(int(word, 16))
		if passed: hpsub.log(report)

	def cmd_list(argv):
		"""
		hpsub list [cid]
		"""
		cid = argv[2]
		if "0X" in cid.upper(): cid = int(cid, 16)
		else: cid = int(cid)
		hpsub.cmd_rasp(0)
		hpsub.debug_cids = [cid]

	excutor_list = {
		"sid"   : cmd_ssid,
		"ssid"  : cmd_ssid,
		"warn"  : cmd_warn,
		"parse" : cmd_parse,
		"list"  : cmd_list,
	}

	if len(sys.argv) > 1:
		subcmd = sys.argv[1]
		if subcmd not in excutor_list:
			print("Error: cmd '%s' is not supported!" % sys.argv[1]);
			sys.exit(-1)

		executor = excutor_list[subcmd]
		emsg = executor(sys.argv)
		if emsg: print(emsg)
		if subcmd not in ["list"]: sys.exit(0)

	#hpsub.cmd_warn_base(0)
	hpsub.log(hpsub.cmd_show())
	while True:
		time.sleep(0.1)
		report_list = hpsub.cmd_read()
		for card_report in report_list:
			allow = True
			if hpsub.debug_cids: allow = card_report["cid"] in hpsub.debug_cids
			if allow: hpsub.log(str(card_report))
