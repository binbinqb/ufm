#!/usr/bin/env python
#

import threading
from pymodbus.client.sync import ModbusSerialClient
import sys, time
import traceback

"""
slave  sensor  value  addr   baud   desc
0x02   smog    000B   002F   002E   2580->9600bps
0x03   o2      0002   07D0   07D1   2@9600,1@4800
0x04   co2     0002   07D0   07D1   2@9600,1@4800
0x05   lel     0006   0100   0101   2@9600,1@4800
0x06   h2o     0002   07D0   07D1   2@9600,1@4800
"""

sensors_config = {
	"smog" : {"cmd": 0xD1, "slave": 6, "value": 0x000b, "T": 0xFFFF, "%RH": 0XFFFF, "addr": 0x002F, "baud": 0x002E, "9600": 0x2580, "4800": 0x2580},
	"o2"   : {"cmd": 0xD2, "slave": 3, "value": 0x0002, "T": 0x0001, "%RH": 0X0000, "addr": 0x07D0, "baud": 0x07D1, "9600": 0x0002, "4800": 0x0001},
	"co2"  : {"cmd": 0xD3, "slave": 4, "value": 0x0002, "T": 0xFFFF, "%RH": 0XFFFF, "addr": 0x07D0, "baud": 0x07D1, "9600": 0x0002, "4800": 0x0001},
	"ch4"  : {"cmd": 0xD4, "slave": 5, "value": 0x0002, "T": 0xFFFF, "%RH": 0XFFFF, "addr": 0x0100, "baud": 0x0101, "9600": 0x0002, "4800": 0x0001},
	"h2o"  : {"cmd": 0xD5, "slave": 2, "value": 0x0002, "T": 0xFFFF, "%RH": 0XFFFF, "addr": 0x07D0, "baud": 0x07D1, "9600": 0x0002, "4800": 0x0001},
	"co"   : {"cmd": 0xD6, "slave": 7, "value": 0x0002, "T": 0x0001, "%RH": 0X0000, "addr": 0x07D0, "baud": 0x07D1, "9600": 0x0002, "4800": 0x0001},
}

class HP485:
	name = "HP485"
	timeout = 0.5
	modbus = None

	def log(self, info, passed = None, **args):
		#if self.name: info = "%12s: %s" % (self.name.upper(), info)
		prefix = self.name.upper()
		if "prefix" in args: prefix = args["prefix"]
		self.logger.log(info, passed, prefix = prefix)

	def __init__(self, port = "/dev/ttyUSB1", **args):
		self.lock = threading.Lock()
		if "logger" in args: self.logger = args["logger"]
		else: self.logger = Logger(**args)
		baud  = 9600 if "baud" not in args else args["baud"]
		debug = 0 if "debug" not in args else args["debug"]

		self.debug = debug
		self.open(port, baud)

	def open(self, port, baud):
		with self.lock:
			if self.modbus: self.modbus.close()
			self.modbus = None
			self.modbus = ModbusSerialClient(method='rtu', port=port, baudrate=baud, timeout=self.timeout)
			self.port = port
			self.baud = baud

	def get(self, reg, unit = 0x01, nregs = 1):
		with self.lock: resp = self.modbus.read_holding_registers(reg, nregs, unit = unit)
		vals = resp.registers[0] if nregs == 1 else resp.registers
		if self.debug: print "[0x%04X] -> 0x%02X(%d)" % (reg, vals, vals)
		time.sleep(0.1)
		return vals

	def set(self, reg, val, unit = 0x01):
		if self.debug: print "[0x%04X] <- 0x%02X(%d)" % (reg, val, val)
		with self.lock: self.modbus.write_register(reg, val, unit = unit)

	def sensor_read(self, sensor_type):
		self.log("reading sensor '%s' ..." % sensor_type)
		sensor = sensors_config[sensor_type]
		report = {
			"cmd"	: sensor["cmd"],
			"ecode"	: -1,
			"VAL"	: 0,
			"T"		: 0,
			"%RH"	: 0
		}
		for tries in range(3):
			try:
				report["VAL"] = self.get(sensor["value"], unit = sensor["slave"])
				if sensor[  "T"] != 0xFFFF: report[  "T"] = self.get(sensor[  "T"], unit = sensor["slave"])
				if sensor["%RH"] != 0xFFFF: report["%RH"] = self.get(sensor["%RH"], unit = sensor["slave"])
				report["ecode"] = 0
				break
			except Exception, e:
				self.log("sensor '%s' read error, retry %d ..." % (sensor_type, tries + 1))
				if self.debug:
					self.log(str(e))
					self.log(''.join(traceback.format_exception(*sys.exc_info())))
		return report

	def sensor_init(self, sensor_type):
		assert sensor_type in sensors_config
		sensor = sensors_config[sensor_type]
		if 1:
			self.open(self.port, baud = 4800)
			#step 1, change addr
			self.set(sensor["addr"], sensor["slave"], unit = 0x01)
			time.sleep(1.0)
			#step 2, change baud
			self.set(sensor["baud"], sensor["9600"], unit = sensor["slave"])
			time.sleep(1.0)
			self.open(self.port, baud = 9600)
			#read val
			self.get(sensor["value"], unit = sensor["slave"])

		if 0:
			#reset baud & addr to default
			self.set(sensor["baud"], sensor["4800"], unit = sensor["slave"])
			time.sleep(1.0)
			self.open(self.port, baud = 4800)
			self.set(sensor["addr"], 0x01, unit = sensor["slave"])
			time.sleep(1.0)

if __name__ == '__main__':
	argc = len(sys.argv)
	#print "argv = %s" % str(sys.argv)
	hp485 = HP485(debug = True)
	if argc > 1:
		sensor_type = sys.argv[1]
		if argc > 2 and sys.argv[2] == "init":
			hp485.sensor_init(sensor_type)
		else:
			while True:
				report = hp485.sensor_read(sensor_type)
				print "report = %s" % str(report)
				if sensor_type == "o2": print "o2= %.1f%%" % (report["VAL"] / 10.0)
				time.sleep(0.5)

	else:
		print "sensor_type := %s" % "/".join(sensors_config.keys())
		print "python hp485.py o2		read value"
		print "python hp485.py o2 init		sensor init"
