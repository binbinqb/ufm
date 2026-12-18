import io
import os
import time
import sys, signal
import threading
import traceback
from datetime import datetime

line_max_chars_def = 64

class Logger:
	_file = None
	_mute = False
	_time = True
	_mode = "a+"
	line_max_chars = line_max_chars_def

	def __init__(self, **args):
		self.lock = threading.Lock()
		self.path = None
		if "log_type" in args:
			type = args["log_type"]
			if type in ["report"]:
				self._mute = True
				self._time = False
				self._mode = "w"
		if "log_mute" in args:
			self._mute = args["log_mute"]
		if "log_time" in args:
			self._time = args["log_time"]
		if "log_mode" in args:
			self._mode = args["log_mode"]
		if "log_path" in args:
			log_path = args["log_path"]
			self.path = log_path
			self._file = open(self.path, self._mode)
		if "log_width" in args:
			self.line_max_chars = args["log_width"]

	def close(self):
		with self.lock:
			if self._file:
				self._file.close()
				self._file = None

	def __log(self, line = ""):
		line = line.rstrip()
		if not self._mute: print(line)
		if self._file:
			self._file.write(line + "\n")
			self._file.flush()

	def _log(self, info, passed = None):
		info_fmt = "%-{$width}s"
		info_fmt = info_fmt.replace("{$width}", str(self.line_max_chars))
		info = info_fmt % info
		if passed is not None:
			info += "[PASS]" if passed else "[FAIL]"

		#prefix?
		if self._time:
			now = datetime.now()
			prefix = "%s.%03d" % (now.strftime('%X'), now.microsecond / 1000)
			line = "%16s; %s" % (prefix, info)
		else:
			line = info

		self.__log(line)

	def log_with_prefix(self, info, passed = None, prefix = ""):
		if prefix:
			info = "%8s; %s" % (prefix, info)
		self._log(info, passed)

	def log_pretty(self, info, shift = 4, prefix = ""):
		str_shift = "".join(map(lambda x: " ", range(shift)))
		if isinstance(info, dict):
			max_key_len = 0
			for key in info:
				if len(str(key)) > max_key_len:
					max_key_len = len(str(key))

			dict_fmt = "{$shift}%-{$width}s: %s"
			dict_fmt = dict_fmt.replace("{$width}", str(max_key_len))
			dict_fmt = dict_fmt.replace("{$shift}", str_shift)

			for key in info:
				if(len(str(info[key])) > self.line_max_chars): #too long?
					if isinstance(info[key], dict):
						self.log_with_prefix(dict_fmt % (key, "{"), prefix = prefix)
						self.log_pretty(info[key], shift = shift + shift, prefix = prefix)
						self.log_with_prefix("%s}" % str_shift, prefix = prefix)
						continue

					if isinstance(info[key], list):
						self.log_with_prefix(dict_fmt % (key, "["), prefix = prefix)
						self.log_pretty(info[key], shift = shift + shift, prefix = prefix)
						self.log_with_prefix("%s]" % str_shift, prefix = prefix)
						continue

				val = info[key]
				if isinstance(val, str): val = '"%s"' % val
				self.log_with_prefix(dict_fmt % (key, val), prefix = prefix)

		if isinstance(info, list):
			list_fmt = "{$shift} %s"
			list_fmt = list_fmt.replace("{$shift}", str_shift)
			for val in info:
				if(len(str(val)) > self.line_max_chars): #too long?
					if isinstance(val, dict):
						self.log_with_prefix(list_fmt % "{", prefix = prefix)
						self.log_pretty(val, shift = shift + shift, prefix = prefix)
						self.log_with_prefix(list_fmt % "}", prefix = prefix)
						continue
					if isinstance(val, list):
						pass

				if isinstance(val, str): val = '"%s"' % val
				self.log_with_prefix(list_fmt % val, prefix = prefix)

	def log(self, info, passed = None, **args):
		with self.lock:
			prefix = ""
			if "prefix" in args: prefix = args["prefix"]
			if "width" in args: self.line_max_chars = args["width"]
			else: self.line_max_chars = line_max_chars_def

			str_info = str(info)
			if len(str_info) > self.line_max_chars:
				if isinstance(info, dict):
					self.log_with_prefix("{", prefix = prefix)
					self.log_pretty(info, prefix = prefix)
					self.log_with_prefix("}", passed, prefix = prefix)
					return
				if isinstance(info, list):
					self.log_with_prefix("[", prefix = prefix)
					self.log_pretty(info, prefix = prefix)
					self.log_with_prefix("]", passed, prefix = prefix)
					return

			self.log_with_prefix(str_info, passed, prefix = prefix)

if __name__ == '__main__':
	logger = Logger()
	logger.log("hello")
	logger.log("hello", passed = True)
	info = {
		"name"  : "nifeng",
		"age"   : 30,
		"score" : {
			"english" : 80.5,
			"math"    : 50,
		}
	}
	logger.log(info, passed = True)
	x = [
		list(range(20)),
		list(range(20)),
		list(range(20)),
	]
	logger.log(x, prefix = "TEST")
