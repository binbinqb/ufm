#!/usr/bin/env python
#

import json
import time, sys
from copy import copy, deepcopy
import threading
import settings
from hpsub import HPSUB
from hpbase import HPBASE

class HPSERV(HPSUB):
	base_list = {}
	boot_timer = None

	#always be used by udp thread
	warn_cards = None

	def __init__(self, **args):
		HPSUB.__init__(self, **args)
		self.base_list = {}
		self.warn_cards = {}
		self.boot_timer = time.time()

	def update(self):
		time.sleep(0.001) #to avoid deadloop

		#1, handle base reports
		base_rpts = self.cmd_show()
		for base_rpt in base_rpts:
			bid = base_rpt["bid"]
			if bid not in self.base_list:
				base_version = self.cmd_soft(bid)
				if base_version:
					hpbase = HPBASE(base_rpt, logger = self.logger)
					hpbase.base_version = base_version
					self.base_list[bid] = hpbase
			else:
				hpbase = self.base_list[bid]
				hpbase.on_base_report(base_rpt)

		#2, handle card reports
		while True:
			card_rpts = self.cmd_read()
			if card_rpts:
				for card_rpt in card_rpts:
					bid = card_rpt["bid"]
					if bid in self.base_list:
						base = self.base_list[bid]
						base.on_card_report(card_rpt)
			else: break

		#3, base/card status maintainence
		for base in self.base_list.values():
			base.update()
			if base.is_lost():
				del self.base_list[base.bid]

	def xid_match(self, xid_or_list, my_xid):
		xid_matched = False
		if isinstance(xid_or_list, list):
			if my_xid in xid_or_list:
				xid_matched = True
		else:
			if xid_or_list in [0, my_xid]:
				xid_matched = True
		return xid_matched

	def warn_base(self, bid_or_list):
		bid_to_warn = []
		for bid in self.base_list.keys():
			if self.xid_match(bid_or_list, bid):
				bid_to_warn.append(bid)
		if bid_to_warn:
			self.cmd_warn_base(bid_to_warn)

	def warn_card(self, cid_or_list):
		if not isinstance(cid_or_list, list):
			cid_or_list = [cid_or_list]

		changed = False
		for cid in cid_or_list:
			if cid not in self.warn_cards: changed = True
			self.warn_cards[cid] = time.time() + settings.warn_card_s
		if changed:
			self.cmd_warn_card(self.warn_cards.keys())

	def warn_card_update(self):
		changed = False
		for cid in self.warn_cards:
			if time.time() > self.warn_cards[cid]:
				del self.warn_cards[cid]
				changed = True
		if changed:
			self.cmd_warn_card(self.warn_cards.keys())

	def on_cmd_bell(self, ssid_or_list):
		if self.xid_match(ssid_or_list, self.ssid):
			self.cmd_warn_sub()

	def on_cmd_tick(self, **args):
		self.cmd_tick(**args)
		self.warn_card_update()

	def on_rpt_tick(self):
		"""tick report for udp communication"""
		rpt = {
			"ecode"     : 0,
			"ver"       : self.soft,
			"erp"		: self.board,
		}

		bids = []
		for base in self.base_list.values():
			if base.is_alive(): bids.append(base.bid)
		rpt["base_list"] = bids
		rpt["sensor_list"] = settings.sensors_list
		rpt["work"] = int(time.time() - self.boot_timer)
		rpt["volume"] = self.volume

		#self.log(rpt)
		return rpt

if __name__ == '__main__':
	server = HPSERV(debug = False);
	while True: server.update()
