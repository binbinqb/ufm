#!/usr/bin/env python
#coding: utf8

import threading
import socket
import json
import time, sys, os
from hpsub import HPSUB
from hp485 import HP485, sensors_config
from server import HPSERV
import traceback
import settings
from copy import copy, deepcopy

CMD_TICK		= 0x10
CMD_WARN_SUB	= 0x20
CMD_WARN		= 0x21
CMD_VOL			= 0x40
CMD_PLAY		= 0x41 #{"cmd": 65, "path": "zz/xx.mp3"}

RPT_TICK_SUB	= 0x90
RPT_TICK_BASE	= 0x91
RPT_CARD_COME	= 0xB0
RPT_CARD_LOST	= 0xB1
RPT_CARD_HEX    = 0xB2
RPT_VOL			= 0xC0
RPT_PLAY		= 0xC1 #{"cmd":193, "error": "", "port": 600x, "idle": 0, path: "..."}

class HPMAIN(HPSERV):
	hp485 = None
	tick_delta = 0 #for time sync with server

	#to be used only by main thread
	rxsock = None
	txsock = None
	txsock_hpsub = None #to be used only by hpsub thread
	txsock_hp485 = None #to be used only by hp485 thread

	def thread_hp485(self):
		self.log("sensors = %s" % str(settings.sensors_list))
		self.log("thread hp485 is started!")
		while True:
			time.sleep(settings.sensor_report_T)
			for sensor in settings.sensors_list:
				report = self.hp485.sensor_read(sensor)
				report["sid"] = self.ssid
				jrpt = json.dumps(report)
				for server_saddr in settings.server_saddr_list:
					self.txsock_hp485.sendto(jrpt, server_saddr)

	def thread_hpsub(self):
		self.log("thread hpsub is started!")
		tick_timer = time.time() + 1.0
		while True:
			try:
				self.update()
				if time.time() > tick_timer:
					tick_timer = time.time() + 1.0
					rpt = self.on_rpt_tick()
					self.thread_hpsub_send(RPT_TICK_SUB, rpt)

					for base in self.base_list.values():
						if base.is_alive():
							rpt = base.on_rpt_tick()
							self.thread_hpsub_send(RPT_TICK_BASE, rpt)
							self.thread_hpsub_send_cards(base)

			except Exception as e:
				print(str(e))
				print(''.join(traceback.format_exception(*sys.exc_info())))
				os._exit(-1)

	def thread_hpsub_send_cards(self, base):
		def send_rpts(rpts):
			rpt = {
				"ver" : "220610A",
				"bid" : base.bid,
				"rpts": ",".join(rpts)
			}
			self.thread_hpsub_send(RPT_CARD_HEX, rpt)

		rpts = []
		for card in base.card_list.values():
			if card.is_alive():
				rpt = card.on_rpt_tick() #note: rpt is an hex string
				if rpt:
					if rpts is None: rpts = []
					rpts.append(rpt)
					if len(rpts) > 50: #to avoid udp packet too long
						send_rpts(rpts)
						rpts = None #indicates RPT_CARD_HEX already been sent

		if rpts is not None:
			send_rpts(rpts)

	def thread_hpsub_send(self, RPT_XXX, rpt):
		rpt["tick"] = int(time.time() + self.tick_delta)
		rpt["sid"] = self.ssid
		rpt["cmd"] = RPT_XXX
		jrpt = json.dumps(rpt)
		for server_saddr in settings.server_saddr_list:
			self.txsock_hpsub.sendto(jrpt, server_saddr)

	def __init__(self, **args):
		HPSERV.__init__(self, **args)
		self.log("port_sub = '%s'" % self.port)
		self.log("port_485 = '%s'" % self.port_485)
		self.log("ssid = #%d" % self.ssid)

		self.log("ipaddr = %s" % str(settings.client_saddr))
		self.rxsock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
		self.rxsock.bind(settings.client_saddr)

		self.log("remote = %s" % str(settings.server_saddr_list))
		self.txsock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
		self.txsock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR | socket.SO_BROADCAST, 1)
		self.txsock_hpsub = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
		self.txsock_hpsub.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR | socket.SO_BROADCAST, 1)
		self.txsock_hp485 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
		self.txsock_hp485.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR | socket.SO_BROADCAST, 1)

		if settings.is_rasp:
			self.modbus(True)
			self.hp485 = HP485(port = self.port_485, logger = self.logger)
			self.t_hp485 = threading.Thread(target = self.thread_hp485)
			self.t_hp485.daemon = True
			self.t_hp485.name = "hp485"
			self.t_hp485.start()

		self.t_hpsub = threading.Thread(target = self.thread_hpsub)
		self.t_hpsub.daemon = True # thread dies with the program
		self.t_hpsub.name = "hpsub"
		self.t_hpsub.start()

	def recv_cmds_and_process(self):
		cmd_executors = {
			CMD_TICK      : self.on_udp_tick,
			CMD_WARN_SUB  : self.on_udp_bell,
			CMD_WARN      : self.on_udp_warn,
			CMD_VOL       : self.on_udp_volume,
		}

		jreq, (ip, port) = self.jcmd = self.rxsock.recvfrom(1024)
		req = json.loads(jreq)
		if "cmd" in req:
			cmd = req["cmd"]
			if cmd not in [RPT_PLAY]:
				self.log("\n%s >> %s" % (ip, jreq.strip()))

			if cmd in cmd_executors:
				executor = cmd_executors[cmd]
				rpt = executor(req)
				if rpt:
					jrpt = json.dumps(rpt)
					self.log("%s << %s" % (ip, jrpt))
					self.txsock.sendto(jrpt, (ip, 9000))

	def on_udp_tick(self, req):
		self.on_cmd_tick(**req)
		if "tick" in req:
			self.tick_delta = req["tick"] - time.time()
			for base in self.base_list.values():
				base.on_cmd_tick(self.tick_delta)

	def on_udp_bell(self, req):
		"""sid := 0 or ssid or [x, y, z]"""
		ssid_or_list = req["sid"]
		self.on_cmd_bell(ssid_or_list)

	def on_udp_warn(self, req):
		"""
		warn base => bid := 0 or bid or [x, y, z], cid := 0 or [] or not exist,
		warn card => cid := cid or [x, y, z]
		"""
		cid_or_list = req["cid"] if "cid" in req else []
		bid_or_list = req["bid"] if "bid" in req else []
		if cid_or_list: self.warn_card(cid_or_list)
		else: self.warn_base(bid_or_list)

	def on_udp_volume(self, req):
		dst = req["dst"]
		if isinstance(dst, list):
			if self.ssid in dst: self.cmd_volume(req["vol"])
			else: self.cmd_volume(0)

		if dst in [0, self.ssid]:
			hpsub.cmd_volume(req["vol"])
			if dst == self.ssid:
				rpt = {"cmd": RPT_VOL, "sid": self.ssid, "ch": 0, "yes": 1}
				rpt["vol"] = req["vol"]
				return rpt

	def on_udp_play(req):
		#{"cmd":193, "error": "", "port": 600x, "idle": 0, path: "..."}
		with lock:
			if "error" in req and "END_OF_TRIAL" in req["error"]: end_of_trial = True
			else: end_of_trial = False
			if "trial" in req: end_of_trial = req["trial"]

if __name__ == '__main__':
	main = HPMAIN()
	time.sleep(0.1)
	main.log("system is running ...")
	while True:
		time.sleep(0.1)
		try: main.recv_cmds_and_process()
		except KeyboardInterrupt:
			print "key 'ctrl-c' is detected, exit ..."
			sys.exit(0)
		except Exception, e:
			main.log(main.jcmd)
			print str(e)
			print ''.join(traceback.format_exception(*sys.exc_info()))
			#sys.exit(-1)
