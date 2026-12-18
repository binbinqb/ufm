#! /usr/bin/python
# -*- coding: utf-8 -*-

import os, sys
script = os.path.abspath(__file__)
#print("script_path = %s" % script)
script_dir = os.path.dirname(script)
hpsub_dir = os.path.abspath(os.path.join(script_dir, ".."))
#print("hpsub_dir = %s" % hpsub_dir)
sys.path.append(hpsub_dir)

import sensor
sensors_list = sensor.sensors_list
#print("sensors_list = %s" % str(sensors_list))

sensor_report_T = 60.0 #unit: S
is_rasp = sys.platform.startswith('linux')
if is_rasp:
	client_saddr = ("", 5000)
	server_saddr_list = [
		("10.20.46.2", 9000), #for main server
		("10.20.46.2", 9999),
		("10.20.46.3", 9000), #for maintain system
		("10.20.46.3", 9999),
	]
else:
	client_saddr = ("192.168.31.198", 5000)
	server_saddr_list = [
		("192.168.31.153", 9000)
	]

config_use_rtp = 1
network_caching = 500 #unit: mS
warn_card_s = 10
card_drop_s = 2.5

base_tick_s = 1.0 #base_update period
base_drop_s = 1.0 #firmware has removed this base???
base_work_s = 10.0 #define HPSUB_BASE_LOST 5000
key = 0x0EABD3C4

sw_debug = True
debug_bids = []
debug_cids = []
debug_sensor = False
tick_report = True

end_of_trial = False
