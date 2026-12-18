#!/usr/bin/env python
#

import json
import time, sys
from copy import copy, deepcopy
import threading
import settings
from hpcard import HPCARD

class HPBASE:
	lock = None
	status = None
	card_list = None

	#state variables
	tick_delta = 0
	tick_timer = None
	drop_timer = None
	boot_timer = None

	def log(self, info, passed = None, **args):
		#if self.name: info = "%12s: %s" % (self.name.upper(), info)
		prefix = self.name.upper()
		if "prefix" in args: prefix = args["prefix"]
		self.logger.log(info, passed, prefix = prefix)

	def __init__(self, base_rpt, **args):
		self.lock = threading.Lock()
		self.bid = base_rpt["bid"]
		self.name = "HPBASE#%04X" % self.bid
		if "logger" in args: self.logger = args["logger"]
		else: self.logger = Logger(**args)
		if "debug" in args: self.debug = args["debug"]
		self.card_list = {}
		self.boot_timer = time.time()
		self.on_base_report(base_rpt)

	def on_base_report(self, rpt):
		"""
		rpt := {
			ncids: 0
			bid  : 283
			ecode: 0
			vbat : 0.1
			sid  : 34
			tick : 1632343492.66
		}
		"""
		self.status = copy(rpt)
		self.drop_timer = time.time() + settings.base_drop_s

	def is_lost(self):
		return (time.time() > self.drop_timer)

	def is_alive(self):
		return (time.time() - self.boot_timer) > settings.base_work_s

	def on_card_report(self, rpt):
		cid = rpt["cid"]
		if cid not in self.card_list:
			hpcard = HPCARD(rpt, logger = self.logger)
			self.card_list[cid] = hpcard
		else:
			hpcard = self.card_list[cid]
			hpcard.on_card_report(rpt)

	def update(self):
		if self.tick_timer is None:
			self.tick_timer = time.time() + settings.base_tick_s

		if time.time() > self.tick_timer:
			self.tick_timer = time.time() + settings.base_tick_s
			for cid, card in self.card_list.items():
				time.sleep(0.001)
				card.update()
				if card.is_lost():
					del self.card_list[cid]

	def on_cmd_tick(self, tick_delta):
		with self.lock:
			self.tick_delta = tick_delta

	def on_rpt_tick(self):
		"""tick report for udp communication"""
		rpt = copy(self.status)
		rpt["ncids"] = len(self.card_list)
		rpt["work"] = int(time.time() - self.boot_timer)
		rpt["ver"] = self.base_version
		return rpt

if __name__ == '__main__':
	pass
