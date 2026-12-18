#!/usr/bin/env python
#

import time, sys
import json
from copy import copy, deepcopy
import settings
from logger import Logger
import threading

history_size = 8

class HPCARD:
	name = "HPCARD"
	status = None
	cid = None
	debug = 0

	history = None
	history_last = None

	def log(self, info, passed = None, **args):
		prefix = self.name.upper()
		if "prefix" in args: prefix = args["prefix"]
		self.logger.log(info, passed, prefix = prefix)

	def __init__(self, card_rpt, **args):
		self.lock = threading.Lock()
		self.cid = card_rpt["cid"]
		self.name = "HPCARD#%04X" % self.cid
		if "logger" in args: self.logger = args["logger"]
		else: self.logger = Logger(**args)
		if "debug" in args: self.debug = args["debug"]
		self.on_card_report(card_rpt)

	def on_card_report(self, rpt):
		"""
		card_rpt := {
			tick  : 1632343844.22
			word  : only with lsb 24bits(without warn info)
			code  : only with msb 08bits(with warn info only)

			----parsed info----
			cid   : 85
			qos   : xx
			vbat  : 4.0
			warn  : "Q"
			lost  : 0
		}
		"""
		self.status = copy(rpt)
		self.drop_timer = time.time() + settings.card_drop_s
		if self.debug: self.log(rpt)

	def update(self):
		pass

	def is_lost(self):
		return time.time() > self.drop_timer
		
	def is_alive(self):
		return 1

	def history_update(self, qos_new):
		"""
		-8s -7s -6s -5s -4s -3s -2s -1s .. 0s
		"""
		if self.history_last is None:
			self.history_last = time.time()
			self.history = [0 for i in range(history_size)]

		#0.0s -> 0 ...
		#0.8s -> 0
		#0.9s -> 1
		#1.0s -> 1 ...
		#1.9s -> 2
		now = time.time()
		delta = int(now - self.history_last + 0.1)
		self.history_last = now

		delta = 8 if delta > 8 else delta
		self.history = self.history[delta:]
		self.history.extend([0 for i in range(delta)])
		self.history[-1] = qos_new

		if self.debug: self.log(self.history)

	def on_rpt_tick(self):
		"""tick report for udp communication"""
		word = self.status["word"]
		code = self.status["code"]
		return "%08X%08X" % (0, word | code)

if __name__ == '__main__':
	test_pattern = [1, 1, 3, 1, 2]
	if len(sys.argv) > 1:
		test_pattern = [float(sys.argv[1 + i]) for i in range(len(sys.argv))]

	hpcard = HPCARD(debug = True, cid = 5)
	hpcard.log("test_pattern = %s" % str(test_pattern))
	#hpcard.history_update(0)
	for i in range(len(test_pattern)):
		s = float(test_pattern[i])
		time.sleep(s)
		hpcard.history_update(int(s))
