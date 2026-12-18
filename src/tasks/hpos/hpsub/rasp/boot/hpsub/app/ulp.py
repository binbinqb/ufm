#!/usr/bin/env python
#

import threading
import traceback
import serial
from serial.tools import list_ports
import sys, re
from datetime import datetime
import time
from logger import Logger
import json

class ULP:
	debug = False
	name = "ULP"
	reset_timer = None
	epat = re.compile(r"[\r\n]*<(?P<ecode>[+-](\d*\.)?\d+)(,\s*(?P<emesg>[\S ]+)|)")
	timeout = 1.0
	uart = None

	def log(self, info, passed = None, **args):
		#if self.name: info = "%12s: %s" % (self.name.upper(), info)
		prefix = self.name.upper()
		if "prefix" in args: prefix = args["prefix"]
		self.logger.log(info, passed, prefix = prefix)

	def release(self):
		if self.uart: self.uart.close()

	def reset(self):
		self.query("*RST", echo_y = 0)
		#time.sleep(0.5)

	def reset_timer_check_and_wait(self):
		if self.reset_timer:
			deadline = self.reset_timer
			t_left = deadline - time.time()
			if t_left > 0:
				time.sleep(t_left)
				self.reset_timer = None

	def open(self, port = None, baud = None):
		try:
			self.uart = serial.Serial(port, baud,
				timeout = self.timeout,
				writeTimeout = self.timeout,
				rtscts=0,
			)
			self.query("shell -a")
			self.query("shell -a")
			self.idn = idn = self.query("*IDN?")
			assert self.name.upper() in idn.upper()

			self.port = port
			self.baud = baud
		except serial.serialutil.SerialException:
			if self.debug: print("%s:%d ... open fail!" % (port, baud))
			self.uart = None
		except AssertionError:
			if self.debug: print("%s:%d ... name mismatch('%s' ?= '%s')!" % (port, baud, self.name, self.idn))
			self.release()
			self.uart = None

	def __init__(self, name="ULP", **args):
		self.lock = threading.Lock()
		self.name = name
		if "logger" in args: self.logger = args["logger"]
		else: self.logger = Logger(**args)
		if "debug" in args: self.debug = args["debug"]

		#baud
		baud = 115200
		if "baud" in args: baud = args["baud"]

		#port & port_list
		port_list = []
		if "port" in args:
			port = args["port"]
			port_list = [port]
		if "port_list" in args:
			port_list = args["port_list"]

		#try open the ports
		for port in port_list:
			self.open(port, baud)
			if self.uart: break
		assert self.uart != None #port is opened?

		if "reset" in args:
			self.reset()
			self.reset_timer = time.time() + args["reset"]

	def query(self, cmdline, echo_y = 1, debug = None):
		cmdline = str(cmdline)
		echo = ""
		ecode = -1
		emesg = ""
		if debug is None: debug = self.debug
		with self.lock:
			self.reset_timer_check_and_wait()
			try:
				self.uart.flushInput()
				if debug: self.log("# %s" % cmdline)
				self.uart.write(cmdline + "\n\r")

				echos = []
				echo_y = int(echo_y)
				for i in range(echo_y):
					echo = self.uart.readline()
					if echo == "": break
					if debug: self.log("%s" % echo)
					echo = echo.strip()
					echos.append(echo)

				if echo_y > 1: echo = echos
			except (serial.SerialTimeoutException, serial.SerialException) as e:
				raise e
			except Exception as e:
				raise e

		return echo

	def parse(self, echo):
		pattern = re.compile(r"[\r\n]*<(?P<val>[+-](\d*\.)?\d+)(,\s*(?P<msg>[\S ]+)|)")
		match_results = re.search(pattern, echo)
		if match_results:
			val = match_results.group("val")
			msg = match_results.group("msg")
			if "." in val: val = float(val)
			else: val = int(val)
			return val, msg

	def query_and_parse(self, cmdline, debug = False):
		echo = self.query(cmdline, debug = debug)
		return self.parse(echo)

	def verify(self, echo):
		ecode, emsg = self.parse(echo)
		assert(ecode == 0)
		return emsg

	def query_and_verify(self, cmdline, **args):
		echo = self.query(cmdline, **args)
		return self.verify(echo)

	def query_json(self, cmdline, **args):
		jack = self.query_and_verify(cmdline, **args)
		jack = jack.replace(",]", "]")
		jack = jack.replace("'", '"')
		return json.loads(jack)

	def nvm_save(self):
		self.query_and_verify("nvm save")

	def gpio_get(self, gpio_name):
		cmdline = "GPIO %s" % gpio_name
		echo = self.query(cmdline)
		lvl, desc = self.parse(echo)
		return lvl

	def gpio_set(self, gpio_name_or_list, lvl = 1):
		gpio_list = gpio_name_or_list
		if isinstance(gpio_name_or_list, str): gpio_list = [gpio_name_or_list]
		if isinstance(gpio_name_or_list, unicode): gpio_list = [gpio_name_or_list]

		gpio_list = map(lambda gpio: "%s=%d" % (gpio, lvl), gpio_list)
		gpio_list = " ".join(gpio_list)
		cmdline = "GPIO %s" % gpio_list
		self.query_and_verify(cmdline)

	def gpio_inv(self, gpio_name):
		lvl = self.gpio_get(gpio_name)
		lvl_new = 0 if lvl else 1
		self.gpio_set(gpio_name, lvl_new)
		return lvl

if __name__ == '__main__':
	hpsub = ULP("HPSUB", port="/dev/ttyUSB0", baud=921600, reset=1.0)
	hpsub.query("hpsub tick")
